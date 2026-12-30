/*
 * The built-in transport, on libcurl's multi interface (optional: the library builds without this file). It reads
 * the body only when the caller asks (pull-based: a write callback pauses the transfer while a chunk waits), enforces
 * the attempt's deadline (JSON calls) or idle timeout (transfers) itself, never follows redirects, sends every
 * non-GET request on a fresh connection that is never reused (libcurl would otherwise resend a request whose reused
 * connection died), and drops a connection whose answer was not read to the end.
 */
#include "curl_floor.h" /* stops the build on a libcurl with known vulnerabilities */
#include "internal.h"

#include <curl/curl.h>
#include <math.h>
#include <pthread.h>
#include <string.h>
#include <unistd.h>

#define POOL_SIZE 4
#define MAX_HEADER_BYTES ((size_t)64 * 1024)
#define POLL_SLICE_MS 20 /* how soon a cancellation is seen while waiting */

/* curl_global_init is not thread-safe before libcurl 7.84: run it once per process, whatever the version. */
static pthread_once_t global_once = PTHREAD_ONCE_INIT;
static CURLcode global_result = CURLE_OK;
#ifdef EMAILVAL_TESTING
static bool global_ran = false; /* tests only: the version check must come after curl_global_init */
#endif

static void global_init(void) {
  global_result = curl_global_init(CURL_GLOBAL_DEFAULT);
#ifdef EMAILVAL_TESTING
  global_ran = true;
#endif
}

typedef struct conn {
  CURLM *multi;
  CURL *easy;
  pid_t pid; /* the process that opened it */
} conn;

typedef struct curl_tx {
  const emailval_allocator *a;
  pthread_mutex_t mu;
  conn idle[POOL_SIZE];
  size_t idle_count;
} curl_tx;

typedef struct body {
  curl_tx *tx;
  conn c;
  struct curl_slist *headers;
  emailval_response *res; /* only while send runs */
  /* the response head, collected line by line, handed over when the final head is complete */
  ev_buf head;
  bool head_done;
  int status;
  /* one chunk waiting for the caller */
  unsigned char *chunk;
  size_t chunk_cap, chunk_len, chunk_off;
  bool paused;
  /* the transfer */
  bool done;
  CURLcode result;
  bool reusable;
  bool oom;
  /* bounds */
  bool transfer;
  double timeout, drain, deadline;
  double last_progress;
  bool uploading;
  curl_off_t last_ul, last_dl;
  const emailval_cancel *cancel;
  bool cancelled;
} body;

static void conn_free(conn *c) {
  if (c->pid != getpid()) {
    c->easy = NULL;
    c->multi = NULL;
    return;
  }
  if (c->multi != NULL && c->easy != NULL) {
    curl_multi_remove_handle(c->multi, c->easy);
  }
  if (c->easy != NULL) {
    curl_easy_cleanup(c->easy);
  }
  if (c->multi != NULL) {
    curl_multi_cleanup(c->multi);
  }
  c->easy = NULL;
  c->multi = NULL;
}

static bool conn_take(curl_tx *tx, conn *out) {
  bool found = false;
  pthread_mutex_lock(&tx->mu);
  while (!found && tx->idle_count > 0) {
    *out = tx->idle[--tx->idle_count];
    found = out->pid == getpid();
  }
  pthread_mutex_unlock(&tx->mu);
  if (found) {
    curl_easy_reset(out->easy);
    return true;
  }
  out->pid = getpid();
  out->multi = curl_multi_init();
  out->easy = curl_easy_init();
  if (out->multi == NULL || out->easy == NULL) {
    conn_free(out);
    return false;
  }
  return true;
}

/* Returns a connection whose transfer ended cleanly to the pool (its kept-alive connection can serve a later GET). */
static void conn_give(curl_tx *tx, conn *c) {
  curl_multi_remove_handle(c->multi, c->easy);
  pthread_mutex_lock(&tx->mu);
  if (tx->idle_count < POOL_SIZE) {
    tx->idle[tx->idle_count++] = *c;
    c->multi = NULL;
    c->easy = NULL;
  }
  pthread_mutex_unlock(&tx->mu);
  conn_free(c);
}

/* ---- callbacks ---- */

static size_t on_header(char *data, size_t size, size_t nitems, void *ud) {
  body *b = ud;
  size_t n = size * nitems;
  if (b->head_done) {
    return n; /* trailers */
  }
  if (b->head.len + n > MAX_HEADER_BYTES) {
    return 0; /* aborts the transfer */
  }
  bool blank = (n == 2 && data[0] == '\r' && data[1] == '\n') || (n == 1 && data[0] == '\n');
  if (!blank) {
    ev_buf_append(&b->head, data, n);
    if (b->head.failed) {
      b->oom = true;
      return 0;
    }
    return n;
  }
  long code = 0;
  curl_easy_getinfo(b->c.easy, CURLINFO_RESPONSE_CODE, &code);
  if (code >= 100 && code < 200) {
    b->head.len = 0; /* an interim answer: the final head follows */
    return n;
  }
  b->status = (int)code;
  /* hand the header lines over: skip the status line, split "Name: value" */
  const char *p = (const char *)b->head.data;
  const char *end = p + b->head.len;
  bool first = true;
  while (p < end) {
    const char *nl = memchr(p, '\n', (size_t)(end - p));
    const char *line_end = nl != NULL ? nl : end;
    const char *e = line_end;
    if (e > p && e[-1] == '\r') {
      e--;
    }
    if (!first && e > p) {
      const char *colon = memchr(p, ':', (size_t)(e - p));
      if (colon != NULL) {
        const char *v = colon + 1;
        while (v < e && (*v == ' ' || *v == '\t')) {
          v++;
        }
        const char *ve = e;
        while (ve > v && (ve[-1] == ' ' || ve[-1] == '\t')) {
          ve--;
        }
        if (emailval_response_add_header(b->res, p, (size_t)(colon - p), v, (size_t)(ve - v)) != 0) {
          b->oom = true;
          return 0;
        }
      }
    }
    first = false;
    p = nl != NULL ? nl + 1 : end;
  }
  b->head_done = true;
  return n;
}

static size_t on_write(char *data, size_t size, size_t nmemb, void *ud) {
  body *b = ud;
  size_t n = size * nmemb;
  if (n == 0) {
    return 0;
  }
  if (b->chunk_off < b->chunk_len) {
    b->paused = true; /* the caller has not taken the last chunk: libcurl keeps this one until unpaused */
    return CURL_WRITEFUNC_PAUSE;
  }
  if (n > b->chunk_cap) {
    unsigned char *p = ev_alloc(b->tx->a, n);
    if (p == NULL) {
      b->oom = true;
      return 0;
    }
    emailval_free(b->chunk);
    b->chunk = p;
    b->chunk_cap = n;
  }
  memcpy(b->chunk, data, n);
  b->chunk_len = n;
  b->chunk_off = 0;
  b->last_progress = ev_monotonic();
  return n;
}

static int on_progress(void *ud, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal, curl_off_t ulnow) {
  body *b = ud;
  (void)dltotal;
  (void)ultotal;
  if (emailval_cancel_requested(b->cancel)) {
    b->cancelled = true;
    return 1; /* aborts the transfer */
  }
  if (ulnow != b->last_ul || dlnow != b->last_dl) {
    if (ulnow != b->last_ul) {
      b->uploading = true;
    }
    b->last_ul = ulnow;
    b->last_dl = dlnow;
    b->last_progress = ev_monotonic();
  }
  return 0;
}

/* ---- driving the transfer ---- */

static int map_result(const body *b) {
  if (b->oom || b->result == CURLE_OUT_OF_MEMORY) {
    return EMAILVAL_TRANSPORT_NO_MEMORY;
  }
  if (b->cancelled || emailval_cancel_requested(b->cancel)) {
    return EMAILVAL_TRANSPORT_ABORTED;
  }
  if (b->result == CURLE_OPERATION_TIMEDOUT) {
    return EMAILVAL_TRANSPORT_TIMEOUT;
  }
  return EMAILVAL_TRANSPORT_CONNECTION;
}

/* The moment the current wait fails: the attempt's deadline, or the idle bound. */
static double bound(const body *b, double read_start) {
  if (!b->transfer) {
    return b->deadline;
  }
  double since = b->last_progress > read_start ? b->last_progress : read_start;
  /* while uploading and until the answer's head, the kernel's send buffer drains: idle + drain */
  double idle = (!b->head_done && b->uploading) ? b->timeout + b->drain : b->timeout;
  return since + idle;
}

/* Runs the transfer until want() holds, it ends, or a bound passes. Returns a transport result. */
static int pump(body *b, bool (*want)(const body *), double read_start) {
  for (;;) {
    int running = 0;
    CURLMcode mc = curl_multi_perform(b->c.multi, &running);
    if (mc != CURLM_OK) {
      return mc == CURLM_OUT_OF_MEMORY ? EMAILVAL_TRANSPORT_NO_MEMORY : EMAILVAL_TRANSPORT_CONNECTION;
    }
    CURLMsg *msg;
    int left;
    while ((msg = curl_multi_info_read(b->c.multi, &left)) != NULL) {
      if (msg->msg == CURLMSG_DONE && msg->easy_handle == b->c.easy) {
        b->done = true;
        b->result = msg->data.result;
      }
    }
    if (b->oom) {
      return EMAILVAL_TRANSPORT_NO_MEMORY;
    }
    if (want(b)) {
      return EMAILVAL_TRANSPORT_OK;
    }
    if (b->done) {
      return b->result == CURLE_OK ? EMAILVAL_TRANSPORT_OK : map_result(b);
    }
    if (emailval_cancel_requested(b->cancel)) {
      b->cancelled = true;
      return EMAILVAL_TRANSPORT_ABORTED;
    }
    double left_s = bound(b, read_start) - ev_monotonic();
    if (left_s <= 0) {
      return EMAILVAL_TRANSPORT_TIMEOUT;
    }
    int wait_ms = left_s * 1000 < POLL_SLICE_MS ? (int)ceil(left_s * 1000) : POLL_SLICE_MS;
    mc = curl_multi_poll(b->c.multi, NULL, 0, wait_ms, NULL);
    if (mc != CURLM_OK) {
      return EMAILVAL_TRANSPORT_CONNECTION;
    }
  }
}

static bool want_head(const body *b) { return b->head_done; }

static bool want_chunk(const body *b) { return b->chunk_off < b->chunk_len; }

static void body_free(body *b) {
  if (b->c.easy != NULL) {
    if (b->done && b->result == CURLE_OK && b->reusable) {
      conn_give(b->tx, &b->c);
    } else {
      conn_free(&b->c); /* an answer not read to the end: its connection is closed, never reused */
    }
  }
  curl_slist_free_all(b->headers);
  ev_buf_free(&b->head);
  emailval_free(b->chunk);
  emailval_free(b);
}

static long ms(double seconds) {
  double v = ceil(seconds * 1000);
  return v > 2147483647.0 ? 2147483647L : (v < 1 ? 1L : (long)v);
}

static int tx_send(void *ctx, const emailval_request *req, emailval_response *res) {
  curl_tx *tx = ctx;
  body *b = ev_calloc(tx->a, 1, sizeof *b);
  if (b == NULL) {
    return EMAILVAL_TRANSPORT_NO_MEMORY;
  }
  b->tx = tx;
  ev_buf_init(&b->head, tx->a);
  b->res = res;
  b->transfer = req->transfer;
  b->timeout = req->timeout;
  b->drain = req->drain;
  b->cancel = req->cancel;
  double start = ev_monotonic();
  b->last_progress = start;
  b->deadline = start + req->timeout + req->drain;
  bool is_get = strcmp(req->method, "GET") == 0;
  b->reusable = is_get;
  if (!conn_take(tx, &b->c)) {
    body_free(b);
    return EMAILVAL_TRANSPORT_NO_MEMORY;
  }
  CURL *e = b->c.easy;
  bool ok = true;
  /* headers: ours, plus removals of what libcurl would add by itself */
  for (size_t i = 0; ok && i < req->header_count; i++) {
    ev_buf line;
    ev_buf_init(&line, tx->a);
    ev_buf_puts(&line, req->headers[i].name);
    ev_buf_puts(&line, ": ");
    ev_buf_puts(&line, req->headers[i].value);
    struct curl_slist *l = line.failed ? NULL : curl_slist_append(b->headers, (const char *)line.data);
    if (line.data != NULL) {
      ev_secure_zero(line.data, line.len); /* the Authorization line */
    }
    ev_buf_free(&line);
    ok = l != NULL;
    if (ok) {
      b->headers = l;
    }
  }
  static const char *const removals[] = {"Expect:", "Transfer-Encoding:"};
  for (size_t i = 0; ok && i < 2; i++) {
    struct curl_slist *l = curl_slist_append(b->headers, removals[i]);
    ok = l != NULL;
    if (ok) {
      b->headers = l;
    }
  }
  if (ok && req->body == NULL) {
    struct curl_slist *l = curl_slist_append(b->headers, "Content-Type:"); /* no body, no Content-Type */
    ok = l != NULL;
    if (ok) {
      b->headers = l;
    }
  }
  if (!ok) {
    body_free(b);
    return EMAILVAL_TRANSPORT_NO_MEMORY;
  }
  CURLcode cc = CURLE_OK;
#define SET(opt, val)                                                                                                  \
  do {                                                                                                                 \
    if (cc == CURLE_OK) {                                                                                              \
      cc = curl_easy_setopt(e, opt, val);                                                                              \
    }                                                                                                                  \
  } while (0)
  SET(CURLOPT_URL, req->url);
#if LIBCURL_VERSION_NUM >= EMAILVAL_CURL_PROTOCOLS_STR_NUM /* the run-time floor follows this choice */
  SET(CURLOPT_PROTOCOLS_STR, "http,https");
#else
  SET(CURLOPT_PROTOCOLS, (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
#endif
  SET(CURLOPT_FOLLOWLOCATION, 0L); /* never follow a redirect: the key stays on the API host */
  SET(CURLOPT_NOSIGNAL, 1L);
  SET(CURLOPT_HTTPHEADER, b->headers);
  SET(CURLOPT_SUPPRESS_CONNECT_HEADERS, 1L);
  SET(CURLOPT_HEADERFUNCTION, on_header);
  SET(CURLOPT_HEADERDATA, b);
  SET(CURLOPT_WRITEFUNCTION, on_write);
  SET(CURLOPT_WRITEDATA, b);
  SET(CURLOPT_XFERINFOFUNCTION, on_progress);
  SET(CURLOPT_XFERINFODATA, b);
  SET(CURLOPT_NOPROGRESS, 0L);
  SET(CURLOPT_CONNECTTIMEOUT_MS, ms(req->timeout));
  if (!req->transfer) {
    SET(CURLOPT_TIMEOUT_MS, ms(req->timeout + req->drain)); /* the whole attempt, also enforced by pump */
  }
  if (!is_get) {
    /* a fresh connection, closed after the answer: libcurl can never resend this request by itself */
    SET(CURLOPT_FRESH_CONNECT, 1L);
    SET(CURLOPT_FORBID_REUSE, 1L);
  }
  if (is_get) {
    SET(CURLOPT_HTTPGET, 1L);
  } else if (strcmp(req->method, "POST") == 0) {
    SET(CURLOPT_POST, 1L);
    SET(CURLOPT_POSTFIELDS, req->body != NULL ? (const char *)req->body : ""); /* not copied */
    SET(CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)(req->body != NULL ? req->body_len : 0));
  } else {
    SET(CURLOPT_CUSTOMREQUEST, req->method);
    if (req->body != NULL) {
      SET(CURLOPT_POSTFIELDS, (const char *)req->body);
      SET(CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)req->body_len);
    }
  }
#undef SET
  if (cc != CURLE_OK) {
    body_free(b);
    return cc == CURLE_OUT_OF_MEMORY ? EMAILVAL_TRANSPORT_NO_MEMORY : EMAILVAL_TRANSPORT_CONNECTION;
  }
  if (curl_multi_add_handle(b->c.multi, e) != CURLM_OK) {
    body_free(b);
    return EMAILVAL_TRANSPORT_CONNECTION;
  }
  int rc = pump(b, want_head, start);
  if (rc == EMAILVAL_TRANSPORT_OK && !b->head_done) {
    rc = EMAILVAL_TRANSPORT_CONNECTION; /* ended without an answer */
  }
  b->res = NULL;
  if (rc != EMAILVAL_TRANSPORT_OK) {
    body_free(b);
    return rc;
  }
  emailval_response_set_status(res, b->status);
  emailval_response_set_body(res, b);
  return EMAILVAL_TRANSPORT_OK;
}

static ptrdiff_t tx_read(void *ctx, void *handle, unsigned char *buf, size_t size) {
  (void)ctx;
  body *b = handle;
  if (size == 0) {
    return 0;
  }
  if (b->chunk_off >= b->chunk_len) {
    double read_start = ev_monotonic(); /* the idle bound runs only while this read waits */
    if (b->paused) {
      b->paused = false;
      if (curl_easy_pause(b->c.easy, CURLPAUSE_CONT) != CURLE_OK) {
        return EMAILVAL_TRANSPORT_CONNECTION;
      }
    }
    if (!b->done || b->chunk_off >= b->chunk_len) {
      int rc = pump(b, want_chunk, read_start);
      if (rc != EMAILVAL_TRANSPORT_OK) {
        b->done = false; /* the transfer is broken: never pooled */
        b->reusable = false;
        return rc;
      }
    }
    if (b->chunk_off >= b->chunk_len) {
      return 0; /* the end of the body */
    }
  }
  size_t n = b->chunk_len - b->chunk_off;
  if (n > size) {
    n = size;
  }
  memcpy(buf, b->chunk + b->chunk_off, n);
  b->chunk_off += n;
  return (ptrdiff_t)n;
}

static void tx_close(void *ctx, void *handle) {
  (void)ctx;
  body *b = handle;
  if (b != NULL && b->chunk_off < b->chunk_len) {
    b->reusable = false; /* unread bytes: the connection is closed */
  }
  if (b != NULL) {
    body_free(b);
  }
}

static void tx_destroy(void *ctx) {
  curl_tx *tx = ctx;
  for (size_t i = 0; i < tx->idle_count; i++) {
    conn_free(&tx->idle[i]);
  }
  pthread_mutex_destroy(&tx->mu);
  emailval_free(tx);
}

bool emailval_has_curl_transport(void) { return true; }

#ifdef EMAILVAL_TESTING
unsigned int (*ev_curl_version_for_tests)(void) = NULL;
bool ev_curl_initialized_for_tests(void) { return global_ran; }
#endif

/* The version number of the libcurl the dynamic loader picked (0 when libcurl does not say). Only after
 * curl_global_init: curl_version_info is not thread-safe before libcurl is initialized. */
static unsigned int loaded_curl_version_num(void) {
#ifdef EMAILVAL_TESTING
  if (ev_curl_version_for_tests != NULL) {
    return ev_curl_version_for_tests();
  }
#endif
  const curl_version_info_data *v = curl_version_info(CURLVERSION_NOW);
  return v != NULL ? v->version_num : 0;
}

/* The run-time floor (src/curl_floor.h): the headers passed the build, but the libcurl loaded now can be older. */
static emailval_kind check_loaded_curl(const emailval_allocator *a, emailval_error **err) {
  unsigned int num = loaded_curl_version_num();
  if (num >= EMAILVAL_CURL_RUNTIME_MIN_NUM) {
    return EMAILVAL_OK;
  }
  unsigned int min = EMAILVAL_CURL_RUNTIME_MIN_NUM;
  char message[512];
#ifndef EMAILVAL_CURL_VENDOR_PATCHED
  ev_snprintf(message, sizeof message,
              "The libcurl loaded at run time (%u.%u.%u) is older than %u.%u.%u, the oldest the built-in transport "
              "accepts: older releases have known vulnerabilities. Install libcurl %u.%u.%u or later and make sure "
              "the program loads it, or, for an operating system's own libcurl whose vendor backports the security "
              "fixes, build the SDK with CURL_VENDOR_PATCHED=1 (src/curl_floor.h).",
              (num >> 16) & 0xffu, (num >> 8) & 0xffu, num & 0xffu, (min >> 16) & 0xffu, (min >> 8) & 0xffu,
              min & 0xffu, (min >> 16) & 0xffu, (min >> 8) & 0xffu, min & 0xffu);
#else
  unsigned int safe = EMAILVAL_CURL_MIN_VERSION_NUM;
  ev_snprintf(message, sizeof message,
              "The libcurl loaded at run time (%u.%u.%u) is older than %u.%u.%u, the oldest the built-in transport "
              "can use as built (CURL_VENDOR_PATCHED=1, for an operating system's libcurl with its vendor's security "
              "fixes). Install libcurl %u.%u.%u or later, or the vendor's patched %u.%u.%u or later, and make sure "
              "the program loads it (src/curl_floor.h).",
              (num >> 16) & 0xffu, (num >> 8) & 0xffu, num & 0xffu, (min >> 16) & 0xffu, (min >> 8) & 0xffu,
              min & 0xffu, (safe >> 16) & 0xffu, (safe >> 8) & 0xffu, safe & 0xffu, (min >> 16) & 0xffu,
              (min >> 8) & 0xffu, min & 0xffu);
#endif
  return ev_fail_arg(err, a, message);
}

emailval_kind emailval_curl_transport_new(const emailval_allocator *allocator, emailval_transport **out,
                                          emailval_error **err) {
  const emailval_allocator *a = ev_alloc_or_default(allocator);
  if (out == NULL) {
    return ev_fail_arg(err, a, "out must not be NULL");
  }
  *out = NULL;
  if (pthread_once(&global_once, global_init) != 0 || global_result != CURLE_OK) {
    return ev_fail_oom(err, a);
  }
  emailval_kind k = check_loaded_curl(a, err); /* after curl_global_init, before any handle exists */
  if (k != EMAILVAL_OK) {
    return k;
  }
  curl_tx *tx = ev_calloc(a, 1, sizeof *tx);
  emailval_transport *t = ev_calloc(a, 1, sizeof *t);
  if (tx == NULL || t == NULL || pthread_mutex_init(&tx->mu, NULL) != 0) {
    emailval_free(tx);
    emailval_free(t);
    return ev_fail_oom(err, a);
  }
  tx->a = a;
  t->ctx = tx;
  t->send = tx_send;
  t->read = tx_read;
  t->close = tx_close;
  t->destroy = tx_destroy;
  *out = t;
  return EMAILVAL_OK;
}
