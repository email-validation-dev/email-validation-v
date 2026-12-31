/* The client: configuration, the retry loop, error building and the account operations. */
#include "internal.h"

#include <math.h>
#include <stdatomic.h>
#include <string.h>
#include <time.h>

/* ---- clocks and sleep ---- */

static double clock_seconds(clockid_t id) {
  struct timespec ts;
  if (clock_gettime(id, &ts) != 0) {
    return 0;
  }
  return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

double ev_monotonic(void) { return clock_seconds(CLOCK_MONOTONIC); }

double ev_now(const emailval_client *c) {
  if (c->has_hooks && c->hooks.now != NULL) {
    return c->hooks.now(c->hooks.ctx);
  }
  return clock_seconds(CLOCK_REALTIME);
}

double ev_wait_clock(const emailval_client *c) {
  if (c->has_hooks && c->hooks.now != NULL) {
    return c->hooks.now(c->hooks.ctx);
  }
  return ev_monotonic();
}

/* Sleeps in slices so that a cancellation is seen within 20 ms. Returns nonzero when cancelled. */
static int default_sleep(double seconds, const emailval_cancel *cancel) {
  double end = ev_monotonic() + seconds;
  for (;;) {
    if (emailval_cancel_requested(cancel)) {
      return 1;
    }
    double left = end - ev_monotonic();
    if (left <= 0) {
      return 0;
    }
    double slice = left < 0.02 ? left : 0.02;
    struct timespec ts;
    ts.tv_sec = (time_t)slice;
    ts.tv_nsec = (long)((slice - (double)ts.tv_sec) * 1e9);
    nanosleep(&ts, NULL);
  }
}

emailval_kind ev_pause(emailval_client *c, double seconds, const emailval_cancel *cancel, emailval_error **err) {
  if (emailval_cancel_requested(cancel)) {
    return ev_fail(err, c->a, EMAILVAL_ERR_CONNECTION, 0, EMAILVAL_CODE_ABORTED, EV_MSG_ABORTED, NULL, false, 0);
  }
  int cancelled;
  if (c->has_hooks && c->hooks.sleep != NULL) {
    cancelled = c->hooks.sleep(c->hooks.ctx, seconds, cancel);
  } else {
    cancelled = seconds > 0 ? default_sleep(seconds, cancel) : 0;
  }
  if (cancelled != 0 || emailval_cancel_requested(cancel)) {
    return ev_fail(err, c->a, EMAILVAL_ERR_CONNECTION, 0, EMAILVAL_CODE_ABORTED, EV_MSG_ABORTED, NULL, false, 0);
  }
  return EMAILVAL_OK;
}

/* ---- cancel tokens ---- */

struct emailval_cancel {
  atomic_bool requested;
};

emailval_cancel *emailval_cancel_new(void) {
  emailval_cancel *c = ev_alloc(NULL, sizeof *c);
  if (c != NULL) {
    atomic_init(&c->requested, false);
  }
  return c;
}

void emailval_cancel_request(emailval_cancel *cancel) {
  if (cancel != NULL) {
    atomic_store(&cancel->requested, true);
  }
}

bool emailval_cancel_requested(const emailval_cancel *cancel) {
  return cancel != NULL && atomic_load(&((emailval_cancel *)(uintptr_t)cancel)->requested);
}

void emailval_cancel_free(emailval_cancel *cancel) { emailval_free(cancel); }

/* ---- responses filled by transports ---- */

int emailval_response_add_header(emailval_response *res, const char *name, size_t name_len, const char *value,
                                 size_t value_len) {
  if (res == NULL || name == NULL || (value == NULL && value_len > 0)) {
    return -1;
  }
  if (res->header_count == res->header_cap) {
    size_t cap = res->header_cap == 0 ? 16 : res->header_cap * 2;
    if (cap > 1024) {
      res->too_many_headers = true; /* more headers than any answer of the API has */
      return -1;
    }
    emailval_header *h = ev_calloc(res->a, cap, sizeof *h);
    if (h == NULL) {
      res->failed = true;
      return -1;
    }
    if (res->header_count > 0) {
      memcpy(h, res->headers, res->header_count * sizeof *h);
    }
    emailval_free(res->headers);
    res->headers = h;
    res->header_cap = cap;
  }
  size_t nlen, vlen;
  char *n = NULL, *v = NULL;
  if (ev_add(name_len, 1, &nlen) && ev_add(value_len, 1, &vlen)) {
    n = ev_alloc(res->a, nlen);
    v = ev_alloc(res->a, vlen);
  }
  if (n == NULL || v == NULL) {
    emailval_free(n);
    emailval_free(v);
    res->failed = true;
    return -1;
  }
  memcpy(n, name, name_len);
  n[name_len] = '\0';
  if (value_len > 0) {
    memcpy(v, value, value_len);
  }
  v[value_len] = '\0';
  res->headers[res->header_count].name = n;
  res->headers[res->header_count].value = v;
  res->header_count++;
  return 0;
}

void emailval_response_set_status(emailval_response *res, int status) {
  if (res != NULL) {
    res->status = status;
  }
}

void emailval_response_set_body(emailval_response *res, void *body) {
  if (res != NULL) {
    res->body = body;
    res->body_set = body != NULL; /* NULL: an answer without a body */
  }
}

const char *ev_response_header(const struct emailval_response *res, const char *name) {
  for (size_t i = 0; i < res->header_count; i++) {
    if (ev_strieq(res->headers[i].name, name)) {
      return res->headers[i].value;
    }
  }
  return NULL;
}

void ev_response_clear(struct emailval_response *res) {
  for (size_t i = 0; i < res->header_count; i++) {
    emailval_free((void *)(uintptr_t)res->headers[i].name);
    emailval_free((void *)(uintptr_t)res->headers[i].value);
  }
  emailval_free(res->headers);
  res->headers = NULL;
  res->header_count = 0;
  res->header_cap = 0;
  res->body = NULL;
  res->body_set = false;
  res->status = 0;
  res->failed = false;
  res->too_many_headers = false;
}

size_t emailval_request_describe(const emailval_request *req, char *buf, size_t size) {
  if (req == NULL) {
    return ev_snprintf(buf, size, "%s", "Request{}");
  }
  return ev_snprintf(buf, size, "Request{%s %s, headers and body hidden}", req->method != NULL ? req->method : "",
                     req->url != NULL ? req->url : "");
}

/* ---- configuration ---- */

void emailval_client_options_init(emailval_client_options *o) {
  if (o == NULL) {
    return;
  }
  memset(o, 0, sizeof *o);
  o->timeout = EMAILVAL_DEFAULT_TIMEOUT;
  o->max_retries = EMAILVAL_DEFAULT_MAX_RETRIES;
  o->max_retry_wait = EMAILVAL_DEFAULT_MAX_RETRY_WAIT;
}

/* Visible ASCII, as every key is. */
static bool valid_key(const char *k) {
  if (k == NULL || k[0] == '\0') {
    return false;
  }
  for (; *k != '\0'; k++) {
    if (*k < '!' || *k > '~') {
      return false;
    }
  }
  return true;
}

static bool starts_with(const char *s, size_t len, const char *prefix) {
  size_t n = strlen(prefix);
  return len >= n && memcmp(s, prefix, n) == 0;
}

/* https://..., or http:// to localhost, 127.0.0.1 or [::1] only, with an optional port, then / or the end. */
static bool valid_base_url(const char *u, size_t len) {
  for (size_t i = 0; i < len; i++) {
    unsigned char c = (unsigned char)u[i];
    if (c <= 0x20 || c == 0x7F) {
      return false;
    }
  }
  if (starts_with(u, len, "https://")) {
    return true;
  }
  if (!starts_with(u, len, "http://")) {
    return false;
  }
  static const char *const hosts[] = {"localhost", "127.0.0.1", "[::1]"};
  for (size_t h = 0; h < 3; h++) {
    size_t at = 7;
    if (!starts_with(u + at, len - at, hosts[h])) {
      continue;
    }
    at += strlen(hosts[h]);
    if (at < len && u[at] == ':') {
      size_t digits = 0;
      at++;
      while (at < len && u[at] >= '0' && u[at] <= '9') {
        at++;
        digits++;
      }
      if (digits == 0) {
        return false;
      }
    }
    return at == len || u[at] == '/';
  }
  return false;
}

static int hex_value(char ch) {
  if (ch >= '0' && ch <= '9') {
    return ch - '0';
  }
  if (ch >= 'a' && ch <= 'f') {
    return ch - 'a' + 10;
  }
  if (ch >= 'A' && ch <= 'F') {
    return ch - 'A' + 10;
  }
  return -1;
}

/*
 * The base URL names a host when its host, percent-decoded, holds a character other than '.' and ':'
 * and no ASCII space or control character. The host is the authority (after "://" up to the first '/', '\', '?' or
 * '#') after its last '@', then the inside of a leading "[...]" (no ']': no host) or the text before its first ':'.
 * Read on the URL as given, before trailing slashes are stripped.
 */
static bool names_host(const char *u, size_t len) {
  const char *sep = NULL;
  for (size_t i = 0; i + 2 < len; i++) {
    if (u[i] == ':' && u[i + 1] == '/' && u[i + 2] == '/') {
      sep = u + i + 3;
      break;
    }
  }
  if (sep == NULL) {
    return false;
  }
  const char *end = u + len;
  const char *auth_end = sep;
  while (auth_end < end && *auth_end != '/' && *auth_end != '\\' && *auth_end != '?' && *auth_end != '#') {
    auth_end++;
  }
  const char *host = sep;
  for (const char *p = sep; p < auth_end; p++) {
    if (*p == '@') {
      host = p + 1;
    }
  }
  const char *host_end = host;
  if (host < auth_end && *host == '[') {
    host++;
    host_end = host;
    while (host_end < auth_end && *host_end != ']') {
      host_end++;
    }
    if (host_end == auth_end) {
      return false; /* no closing ']' */
    }
  } else {
    while (host_end < auth_end && *host_end != ':') {
      host_end++;
    }
  }
  bool other = false;
  for (const char *p = host; p < host_end; p++) {
    unsigned char ch = (unsigned char)*p;
    if (ch == '%') {
      if (host_end - p < 3) {
        return false;
      }
      int hi = hex_value(p[1]);
      int lo = hex_value(p[2]);
      if (hi < 0 || lo < 0) {
        return false;
      }
      ch = (unsigned char)(hi * 16 + lo);
      p += 2;
    }
    if (ch <= 0x20 || ch == 0x7F) {
      return false;
    }
    if (ch != '.' && ch != ':') {
      other = true;
    }
  }
  return other;
}

void emailval_transport_free(emailval_transport *transport) {
  if (transport == NULL) {
    return;
  }
  if (transport->destroy != NULL) {
    transport->destroy(transport->ctx);
  }
  emailval_free(transport);
}

#ifndef EMAILVAL_WITH_CURL
bool emailval_has_curl_transport(void) { return false; }

emailval_kind emailval_curl_transport_new(const emailval_allocator *allocator, emailval_transport **out,
                                          emailval_error **err) {
  if (out != NULL) {
    *out = NULL;
  }
  return ev_fail_arg(err, allocator, "This build has no libcurl transport.");
}
#endif

emailval_kind emailval_client_new(const char *api_key, const emailval_client_options *options, emailval_client **out,
                                  emailval_error **err) {
  emailval_client_options o;
  if (options != NULL) {
    o = *options;
  } else {
    emailval_client_options_init(&o);
  }
  const emailval_allocator *a = ev_alloc_or_default(o.allocator);
  if (err != NULL) {
    *err = NULL;
  }
  if (out == NULL) {
    return ev_fail_arg(err, a, "out must not be NULL");
  }
  *out = NULL;
  if (!valid_key(api_key)) {
    return ev_fail_arg(err, a, "An API key is required (visible ASCII characters, no whitespace).");
  }
  const char *base = o.base_url != NULL ? o.base_url : EMAILVAL_DEFAULT_BASE_URL;
  size_t base_len = strlen(base);
  bool has_host = names_host(base, base_len);
  while (base_len > 0 && base[base_len - 1] == '/') {
    base_len--;
  }
  if (!has_host || !valid_base_url(base, base_len)) {
    return ev_fail_arg(err, a, "The base URL must be an https URL (plain http only to localhost).");
  }
  if (!(o.timeout > 0) || !isfinite(o.timeout)) {
    return ev_fail_arg(err, a, "The timeout must be a positive number of seconds.");
  }
  emailval_client *c = ev_calloc(a, 1, sizeof *c);
  if (c == NULL) {
    return ev_fail_oom(err, a);
  }
  c->a = a;
  size_t key_len = strlen(api_key);
  size_t auth_len;
  if (!ev_add(key_len, sizeof "Bearer ", &auth_len)) {
    emailval_free(c);
    return ev_fail_oom(err, a);
  }
  /* each buffer is filled as soon as it exists: emailval_client_free reads them (found by the allocation sweep) */
  c->api_key = ev_alloc(a, key_len + 1);
  if (c->api_key != NULL) {
    memcpy(c->api_key, api_key, key_len + 1);
    c->auth_header = ev_alloc(a, auth_len);
  }
  if (c->auth_header != NULL) {
    memcpy(c->auth_header, "Bearer ", 7);
    memcpy(c->auth_header + 7, api_key, key_len + 1);
    c->base_url = ev_alloc(a, base_len + 1);
  }
  if (c->base_url == NULL) {
    emailval_client_free(c);
    return ev_fail_oom(err, a);
  }
  memcpy(c->base_url, base, base_len);
  c->base_url[base_len] = '\0';
  c->timeout = o.timeout;
  c->max_retries = o.max_retries < 0 ? 0 : o.max_retries;
  c->max_retry_wait = (o.max_retry_wait > 0) ? o.max_retry_wait : 0; /* negative and NaN clamp to 0 */
  if (o.hooks != NULL) {
    c->hooks = *o.hooks;
    c->has_hooks = true;
  }
  ev_strlcpy(c->user_agent, "email-validation-c/" EMAILVAL_VERSION, sizeof c->user_agent);
  /* a different jitter sequence per client; atomic, so threads can share the client */
  atomic_init(&c->rng, (uint64_t)(uintptr_t)c ^ (uint64_t)(ev_monotonic() * 1e9));
  if (o.transport != NULL) {
    c->transport = o.transport;
  } else {
#ifdef EMAILVAL_WITH_CURL
    emailval_kind k = emailval_curl_transport_new(a, &c->owned_transport, err);
    if (k != EMAILVAL_OK) {
      emailval_client_free(c);
      return k;
    }
    c->transport = c->owned_transport;
#else
    emailval_client_free(c);
    return ev_fail_arg(err, a, "This build has no built-in transport: pass options.transport.");
#endif
  }
  if (c->transport->send == NULL || c->transport->read == NULL || c->transport->close == NULL) {
    emailval_client_free(c);
    return ev_fail_arg(err, a, "The transport needs send, read and close.");
  }
  *out = c;
  return EMAILVAL_OK;
}

void emailval_client_free(emailval_client *c) {
  if (c == NULL) {
    return;
  }
  if (c->owned_transport != NULL) {
    emailval_transport_free(c->owned_transport);
  }
  if (c->api_key != NULL) {
    ev_secure_zero(c->api_key, strlen(c->api_key));
  }
  if (c->auth_header != NULL) {
    ev_secure_zero(c->auth_header, strlen(c->auth_header));
  }
  emailval_free(c->api_key);
  emailval_free(c->auth_header);
  emailval_free(c->base_url);
  emailval_free(c);
}

size_t emailval_client_describe(const emailval_client *c, char *buf, size_t size) {
  if (c == NULL) {
    return ev_snprintf(buf, size, "%s", "emailval_client{}");
  }
  return ev_snprintf(buf, size, "emailval_client{base_url: \"%s\", api_key: [redacted], timeout: %gs, max_retries: %d}",
                     c->base_url, c->timeout, c->max_retries);
}

/* ---- calls ---- */

void ev_call_init(ev_call *call, const emailval_allocator *a, const char *method, const char *path) {
  memset(call, 0, sizeof *call);
  call->method = method;
  ev_buf_init(&call->path, a);
  ev_buf_puts(&call->path, path);
}

void ev_call_free(ev_call *call) { ev_buf_free(&call->path); }

static void percent_encode(ev_buf *b, const char *s) {
  static const char hex[] = "0123456789ABCDEF";
  for (const unsigned char *p = (const unsigned char *)s; *p != '\0'; p++) {
    unsigned char c = *p;
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.' ||
        c == '_' || c == '~') {
      ev_buf_putc(b, (char)c);
    } else {
      char e[3] = {'%', hex[c >> 4], hex[c & 0xF]};
      ev_buf_append(b, e, 3);
    }
  }
}

void ev_call_query(ev_call *call, const char *key, const char *value) {
  if (value == NULL) {
    return;
  }
  bool first = call->path.data == NULL || memchr(call->path.data, '?', call->path.len) == NULL;
  ev_buf_putc(&call->path, first ? '?' : '&');
  percent_encode(&call->path, key);
  ev_buf_putc(&call->path, '=');
  percent_encode(&call->path, value);
}

/* backoff: base = min(8, 0.5 × 2^attempt) s; wait = base/2 + random × base/2 (attempt 0: 0.25–0.5 s). */
static double backoff(emailval_client *c, int attempt) {
  double base = 0.5;
  for (int i = 0; i < attempt && base < 8; i++) {
    base *= 2;
  }
  if (base > 8) {
    base = 8;
  }
  /* splitmix64 on an atomic counter */
  uint64_t z = atomic_fetch_add(&c->rng, UINT64_C(0x9E3779B97F4A7C15)) + UINT64_C(0x9E3779B97F4A7C15);
  z = (z ^ (z >> 30)) * UINT64_C(0xBF58476D1CE4E5B9);
  z = (z ^ (z >> 27)) * UINT64_C(0x94D049BB133111EB);
  z ^= z >> 31;
  double r = (double)(z >> 11) / 9007199254740992.0; /* [0, 1) */
  return base / 2 + r * base / 2;
}

/* ---- Retry-After ---- */

static int64_t days_from_civil(int64_t y, int64_t m, int64_t d) {
  y -= m <= 2;
  int64_t era = (y >= 0 ? y : y - 399) / 400;
  int64_t yoe = y - era * 400;
  int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}

static int month_index(const char *s) {
  static const char *const months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                       "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  for (int i = 0; i < 12; i++) {
    if (memcmp(s, months[i], 3) == 0) {
      return i + 1;
    }
  }
  return 0;
}

static bool day_name(const char *s, size_t len, bool full) {
  static const char *const shortn[] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
  static const char *const longn[] = {"Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"};
  for (int i = 0; i < 7; i++) {
    const char *n = full ? longn[i] : shortn[i];
    if (strlen(n) == len && memcmp(s, n, len) == 0) {
      return true;
    }
  }
  return false;
}

static bool num(const char *s, size_t len, int64_t *out) {
  if (!ev_is_digits(s, len)) {
    return false;
  }
  int64_t v = 0;
  for (size_t i = 0; i < len; i++) {
    v = v * 10 + (s[i] - '0');
  }
  *out = v;
  return true;
}

/* hh:mm:ss at s (8 characters). */
static bool clock_time(const char *s, int64_t *secs) {
  int64_t h, m, x;
  if (s[2] != ':' || s[5] != ':' || !num(s, 2, &h) || !num(s + 3, 2, &m) || !num(s + 6, 2, &x) || h > 23 || m > 59 ||
      x > 59) {
    return false;
  }
  *secs = h * 3600 + m * 60 + x;
  return true;
}

static bool valid_day(int64_t y, int64_t m, int64_t d) {
  static const int mdays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (m < 1 || m > 12 || d < 1) {
    return false;
  }
  int64_t max = mdays[m - 1];
  if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) {
    max = 29;
  }
  return d <= max;
}

/* An HTTP date (IMF-fixdate, RFC 850 or asctime) as seconds since the epoch. */
static bool parse_http_date(const char *s, size_t len, int64_t *out) {
  int64_t y, m, d, t;
  const char *comma = memchr(s, ',', len);
  if (comma != NULL && comma - s == 3) {
    /* Sun, 06 Nov 1994 08:49:37 GMT */
    if (len != 29 || !day_name(s, 3, false) || s[4] != ' ' || s[7] != ' ' || s[11] != ' ' || s[16] != ' ' ||
        s[25] != ' ' || memcmp(s + 26, "GMT", 3) != 0 || !num(s + 5, 2, &d) || (m = month_index(s + 8)) == 0 ||
        !num(s + 12, 4, &y) || !clock_time(s + 17, &t)) {
      return false;
    }
  } else if (comma != NULL) {
    /* Sunday, 06-Nov-94 08:49:37 GMT */
    size_t n = (size_t)(comma - s);
    const char *r = comma + 1;
    if (!day_name(s, n, true) || len - n != 24 || r[0] != ' ' || r[3] != '-' || r[7] != '-' || r[10] != ' ' ||
        r[19] != ' ' || memcmp(r + 20, "GMT", 3) != 0 || !num(r + 1, 2, &d) || (m = month_index(r + 4)) == 0 ||
        !num(r + 8, 2, &y) || !clock_time(r + 11, &t)) {
      return false;
    }
    y += y < 69 ? 2000 : 1900;
  } else {
    /* Sun Nov  6 08:49:37 1994 (no zone: UTC) */
    if (len != 24 || !day_name(s, 3, false) || s[3] != ' ' || s[7] != ' ' || s[10] != ' ' || s[19] != ' ' ||
        (m = month_index(s + 4)) == 0 || !clock_time(s + 11, &t) || !num(s + 20, 4, &y)) {
      return false;
    }
    if (s[8] == ' ') {
      if (!num(s + 9, 1, &d)) {
        return false;
      }
    } else if (!num(s + 8, 2, &d)) {
      return false;
    }
  }
  if (!valid_day(y, m, d)) {
    return false;
  }
  *out = days_from_civil(y, m, d) * 86400 + t;
  return true;
}

bool ev_parse_retry_after(const char *value, double now, int64_t *out) {
  if (value == NULL) {
    return false;
  }
  size_t len = strlen(value);
  while (len > 0 && (value[0] == ' ' || value[0] == '\t')) {
    value++;
    len--;
  }
  while (len > 0 && (value[len - 1] == ' ' || value[len - 1] == '\t')) {
    len--;
  }
  if (len == 0) {
    return false;
  }
  if (ev_is_digits(value, len)) {
    int64_t v = 0;
    for (size_t i = 0; i < len; i++) {
      int digit = value[i] - '0';
      if (v > (INT64_MAX - digit) / 10) {
        v = INT64_MAX; /* saturates: longer than any max_retry_wait, so the error is raised */
        break;
      }
      v = v * 10 + digit;
    }
    *out = v;
    return true;
  }
  int64_t at;
  if (!parse_http_date(value, len, &at)) {
    return false;
  }
  double diff = ceil((double)at - now);
  *out = diff > 0 ? (int64_t)diff : 0;
  return true;
}

/* ---- errors from answers ---- */

/* Whether a text holds 12 characters of the key in a row, a shorter key as a whole, or an address (@, or the %40 a URL
 * has for it): a proxy in front of the API can repeat the request, and an error's text ends in logs. */
static bool quotes_request(const emailval_client *c, const char *text) {
  if (strchr(text, '@') != NULL || strstr(text, "%40") != NULL) {
    return true;
  }
  size_t len = strlen(c->api_key);
  size_t run = len < 12 ? len : 12;
  char part[13];
  bool found = false;
  for (size_t i = 0; !found && i + run <= len; i++) {
    memcpy(part, c->api_key + i, run);
    part[run] = '\0';
    found = strstr(text, part) != NULL;
  }
  ev_secure_zero(part, sizeof part);
  return found;
}

/* Drops the headers that quote the key or an address: a request id goes into errors. */
static void drop_quoting_headers(const emailval_client *c, struct emailval_response *res) {
  size_t kept = 0;
  for (size_t i = 0; i < res->header_count; i++) {
    if (quotes_request(c, res->headers[i].value)) {
      emailval_free((void *)(uintptr_t)res->headers[i].name);
      emailval_free((void *)(uintptr_t)res->headers[i].value);
    } else {
      res->headers[kept++] = res->headers[i];
    }
  }
  res->header_count = kept;
}

emailval_kind ev_error_from_answer(emailval_client *c, int status, const struct emailval_response *res,
                                   const unsigned char *body, size_t len, emailval_error **err) {
  emailval_kind kind = ev_kind_for_status(status);
  const char *rid = ev_response_header(res, "X-Request-Id");
  int64_t retry_after = 0;
  bool has_retry = ev_parse_retry_after(ev_response_header(res, "Retry-After"), ev_now(c), &retry_after);
  ev_arena *arena = ev_arena_new(c->a);
  if (arena == NULL) {
    return ev_fail_oom(err, c->a);
  }
  bool oom = false;
  const emailval_json *root = len > 0 ? ev_json_parse(arena, (const char *)body, len, &oom) : NULL;
  const emailval_json *e = emailval_json_get(root, "error");
  const char *code = emailval_json_string(emailval_json_get(e, "code"), NULL);
  emailval_kind k;
  if (code != NULL && ev_is_api_error_code(code)) {
    const char *message = emailval_json_string(emailval_json_get(e, "message"), NULL);
    const char *erid = emailval_json_string(emailval_json_get(e, "request_id"), NULL);
    if (message != NULL && quotes_request(c, message)) {
      message = NULL;
    }
    if (erid != NULL && quotes_request(c, erid)) {
      erid = NULL;
    }
    k = ev_fail(err, c->a, kind, status, code, message != NULL ? message : code, erid != NULL ? erid : rid, has_retry,
                retry_after);
  } else if (oom) {
    k = ev_fail_oom(err, c->a); /* the answer could not be read: not the API's "unexpected" one */
  } else {
    char message[64];
    ev_snprintf(message, sizeof message, "Unexpected HTTP %d from the API.", status);
    k = ev_fail(err, c->a, kind, status, EMAILVAL_CODE_UNEXPECTED_RESPONSE, message, rid, has_retry, retry_after);
  }
  ev_arena_free(arena);
  return k;
}

/* ---- the retry loop ---- */

static emailval_kind no_answer(emailval_client *c, int rc, const emailval_cancel *cancel, emailval_error **err) {
  if (rc == EMAILVAL_TRANSPORT_NO_MEMORY) {
    return ev_fail_oom(err, c->a);
  }
  if (rc == EMAILVAL_TRANSPORT_ABORTED || emailval_cancel_requested(cancel)) {
    return ev_fail(err, c->a, EMAILVAL_ERR_CONNECTION, 0, EMAILVAL_CODE_ABORTED, EV_MSG_ABORTED, NULL, false, 0);
  }
  if (rc == EMAILVAL_TRANSPORT_TIMEOUT) {
    return ev_fail(err, c->a, EMAILVAL_ERR_CONNECTION, 0, EMAILVAL_CODE_TIMEOUT, EV_MSG_TIMED_OUT, NULL, false, 0);
  }
  return ev_fail(err, c->a, EMAILVAL_ERR_CONNECTION, 0, EMAILVAL_CODE_CONNECTION_ERROR, EV_MSG_UNREACHABLE, NULL, false,
                 0);
}

static double drain_allowance(size_t size) {
  const double cap = 4.0 * 1024 * 1024, rate = 128.0 * 1024;
  double s = (double)size;
  return (s < cap ? s : cap) / rate;
}

/* Reads a whole body (at most limit bytes; more is *too_big). Returns a transport result. */
static int read_all(const emailval_transport *t, void *body, ev_buf *out, size_t limit, double deadline,
                    const emailval_cancel *cancel, bool *too_big) {
  unsigned char chunk[16384];
  *too_big = false;
  for (;;) {
    if (emailval_cancel_requested(cancel)) {
      return EMAILVAL_TRANSPORT_ABORTED;
    }
    if (deadline > 0 && ev_monotonic() >= deadline) {
      return EMAILVAL_TRANSPORT_TIMEOUT; /* a trickling answer cannot keep the attempt alive */
    }
    ptrdiff_t n = t->read(t->ctx, body, chunk, sizeof chunk);
    if (n == 0) {
      return EMAILVAL_TRANSPORT_OK;
    }
    if (n < 0) {
      return n < -4 ? EMAILVAL_TRANSPORT_CONNECTION : (int)n;
    }
    if ((size_t)n > sizeof chunk) {
      return EMAILVAL_TRANSPORT_CONNECTION; /* a transport that claims more than it was given */
    }
    if (out->len + (size_t)n > limit) {
      *too_big = true;
      return EMAILVAL_TRANSPORT_OK;
    }
    ev_buf_append(out, chunk, (size_t)n);
    if (out->failed) {
      return EMAILVAL_TRANSPORT_NO_MEMORY;
    }
  }
}

static bool valid_header_value(const char *v) {
  for (const unsigned char *p = (const unsigned char *)v; *p != '\0'; p++) {
    if (*p < 0x20 || *p == 0x7F) {
      return false;
    }
  }
  return true;
}

/* The media type of a results file, and the Accept header that asks for one. */
static const char CSV[] = "text/csv";

/* NULL when a Content-Type says CSV (parameters and case do not count), else what it is, for the error's message: one
 * of three known types by name; any other text is a stranger's and is not quoted. */
static const char *not_csv(const char *value) {
  static const char *const named[] = {CSV, "text/html", "text/plain", "application/json"};
  size_t len = value != NULL ? strcspn(value, ";") : 0;
  while (len > 0 && (*value == ' ' || *value == '\t')) {
    value++;
    len--;
  }
  while (len > 0 && (value[len - 1] == ' ' || value[len - 1] == '\t')) {
    len--;
  }
  if (len == 0) {
    return "no content type";
  }
  for (size_t i = 0; i < sizeof named / sizeof *named; i++) {
    size_t at = 0;
    while (at < len && named[i][at] != '\0' &&
           (value[at] >= 'A' && value[at] <= 'Z' ? value[at] + ('a' - 'A') : value[at]) == named[i][at]) {
      at++;
    }
    if (at == len && named[i][at] == '\0') {
      return i == 0 ? NULL : named[i];
    }
  }
  return "another type";
}

emailval_kind ev_send(emailval_client *c, ev_call *call, const emailval_call_options *opts, bool stream, ev_answer *ans,
                      emailval_error **err) {
  memset(ans, 0, sizeof *ans);
  ans->res.a = c->a;
  ev_buf_init(&ans->body, c->a);
  double timeout = c->timeout;
  const emailval_cancel *cancel = NULL;
  if (opts != NULL) {
    if (opts->request_timeout != 0) {
      if (!(opts->request_timeout > 0) || !isfinite(opts->request_timeout)) {
        return ev_fail_arg(err, c->a, "The request timeout must be a positive number of seconds.");
      }
      timeout = opts->request_timeout;
    }
    cancel = opts->cancel;
  }
  if (call->range != NULL && !valid_header_value(call->range)) {
    return ev_fail_arg(err, c->a, "The range must be a header value such as bytes=0-1048575.");
  }
  ev_buf url;
  ev_buf_init(&url, c->a);
  ev_buf_puts(&url, c->base_url);
  ev_buf_append(&url, call->path.data, call->path.len);
  if (url.failed || call->path.failed) {
    ev_buf_free(&url);
    return ev_fail_oom(err, c->a);
  }
  emailval_header headers[6];
  size_t nh = 0;
  headers[nh++] = (emailval_header){"Authorization", c->auth_header};
  headers[nh++] = (emailval_header){"Accept", call->accept != NULL ? call->accept : "application/json"};
  headers[nh++] = (emailval_header){"User-Agent", c->user_agent};
  if (call->has_body && call->content_type != NULL) {
    headers[nh++] = (emailval_header){"Content-Type", call->content_type};
  }
  if (call->range != NULL) {
    headers[nh++] = (emailval_header){"Range", call->range};
  }
  if (call->idempotency_key != NULL) {
    headers[nh++] = (emailval_header){"Idempotency-Key", call->idempotency_key};
  }
  bool transfer = call->transfer || stream;
  double drain = call->has_body ? drain_allowance(call->body_len) : 0;
  static const unsigned char empty[1] = {0};
  emailval_request req = {.method = call->method,
                          .url = (const char *)url.data,
                          .headers = headers,
                          .header_count = nh,
                          .body = call->has_body ? (call->body != NULL ? call->body : empty) : NULL,
                          .body_len = call->body_len,
                          .timeout = timeout,
                          .transfer = transfer,
                          .drain = drain,
                          .cancel = cancel};
  const emailval_transport *t = c->transport;
  emailval_kind result;
  bool keyed = call->idempotency_key != NULL;
  bool resend = keyed || strcmp(call->method, "GET") == 0;
  for (int attempt = 0;; attempt++) {
    if (emailval_cancel_requested(cancel)) {
      result = no_answer(c, EMAILVAL_TRANSPORT_ABORTED, cancel, err);
      break;
    }
    ev_response_clear(&ans->res);
    ans->body.len = 0;
    double deadline = transfer ? 0 : ev_monotonic() + timeout + drain;
    int rc = t->send(t->ctx, &req, &ans->res);
    drop_quoting_headers(c, &ans->res);
    if (rc != EMAILVAL_TRANSPORT_OK && ans->res.body_set) {
      t->close(t->ctx, ans->res.body); /* a misbehaving transport returned both: never leak the body */
      ans->res.body_set = false;
    }
    if (rc == EMAILVAL_TRANSPORT_OK && ans->res.too_many_headers && !ans->res.failed) {
      if (ans->res.body_set) {
        t->close(t->ctx, ans->res.body);
        ans->res.body_set = false;
      }
      rc = EMAILVAL_TRANSPORT_CONNECTION; /* follows the no-answer rules below (retried only when resend) */
    }
    if (rc == EMAILVAL_TRANSPORT_OK && ans->res.failed) {
      if (ans->res.body_set) {
        t->close(t->ctx, ans->res.body);
      }
      result = ev_fail_oom(err, c->a);
      break;
    }
    int status = ans->res.status;
    bool ok = status >= 200 && status < 300;
    if (rc == EMAILVAL_TRANSPORT_OK && ok && call->accept != NULL && strcmp(call->accept, CSV) == 0) {
      /* a proxy's web page must never be taken for the results file */
      const char *other = not_csv(ev_response_header(&ans->res, "Content-Type"));
      if (other != NULL) {
        if (ans->res.body_set) {
          t->close(t->ctx, ans->res.body); /* unread */
          ans->res.body_set = false;
        }
        char message[128];
        ev_snprintf(message, sizeof message, "The API answered with something other than CSV (HTTP %d, %s).", status, other);
        result = ev_fail(err, c->a, EMAILVAL_ERR_EMAIL_VALIDATION, status, EMAILVAL_CODE_UNEXPECTED_RESPONSE, message,
                         ev_response_header(&ans->res, "X-Request-Id"), false, 0);
        break;
      }
    }
    if (rc == EMAILVAL_TRANSPORT_OK && stream && (ok || (call->pass_status != 0 && status == call->pass_status))) {
      ans->open = true;
      ans->client = c;
      ans->timeout = timeout;
      ans->transfer = true;
      ans->cancel = cancel;
      ans->eof = !ans->res.body_set;
      result = EMAILVAL_OK;
      break;
    }
    bool too_big = false;
    if (rc == EMAILVAL_TRANSPORT_OK && ans->res.body_set) {
      rc = read_all(t, ans->res.body, &ans->body, ok ? EV_MAX_JSON_ANSWER : EV_MAX_ERROR_BODY, deadline, cancel,
                    &too_big);
      t->close(t->ctx, ans->res.body);
      ans->res.body = NULL;
      ans->res.body_set = false;
      if (too_big && !ok) {
        too_big = false; /* an error answer is judged on its first part */
      }
    }
    if (rc != EMAILVAL_TRANSPORT_OK) {
      if (rc != EMAILVAL_TRANSPORT_NO_MEMORY && rc != EMAILVAL_TRANSPORT_ABORTED &&
          !emailval_cancel_requested(cancel) && resend && attempt < c->max_retries) {
        result = ev_pause(c, backoff(c, attempt), cancel, err);
        if (result != EMAILVAL_OK) {
          break;
        }
        continue;
      }
      result = no_answer(c, rc, cancel, err);
      break;
    }
    if (ok) {
      result = too_big ? ev_fail(err, c->a, EMAILVAL_ERR_EMAIL_VALIDATION, status, EMAILVAL_CODE_UNEXPECTED_RESPONSE,
                                 EV_MSG_TOO_LARGE, ev_response_header(&ans->res, "X-Request-Id"), false, 0)
                       : EMAILVAL_OK;
      break;
    }
    emailval_error *apierr = NULL;
    result = ev_error_from_answer(c, status, &ans->res, ans->body.data, ans->body.len, &apierr);
    if (apierr == NULL) {
      result = ev_fail_oom(err, c->a);
      break;
    }
    /* a 409 with Retry-After: the first upload with this Idempotency-Key is still being stored */
    bool arriving = keyed && status == 409 && apierr->has_retry_after;
    /* a 429 or 503 of a proxy or gateway does not say whether the API got the request: like no answer */
    bool ours = strcmp(apierr->code, EMAILVAL_CODE_UNEXPECTED_RESPONSE) != 0 && apierr->request_id != NULL &&
                strncmp(apierr->request_id, "req_", 4) == 0;
    bool unavailable = (status == 429 || status == 503) &&
                       strcmp(apierr->code, EMAILVAL_CODE_KEY_DAILY_CAP) != 0 && (ours || resend);
    if ((arriving || unavailable) && attempt < c->max_retries) {
      double wait = apierr->has_retry_after ? (double)apierr->retry_after : backoff(c, attempt);
      if (wait <= c->max_retry_wait) {
        emailval_error_free(apierr);
        result = ev_pause(c, wait, cancel, err);
        if (result != EMAILVAL_OK) {
          break;
        }
        continue;
      }
    }
    if (err != NULL) {
      *err = apierr;
    } else {
      emailval_error_free(apierr);
    }
    break;
  }
  ev_buf_free(&url);
  if (result != EMAILVAL_OK) {
    ev_buf_free(&ans->body);
    ev_response_clear(&ans->res);
  }
  return result;
}

emailval_kind ev_answer_read(ev_answer *ans, unsigned char *buf, size_t size, size_t *n, emailval_error **err) {
  emailval_client *c = ans->client;
  *n = 0;
  if (ans->failed) {
    const char *code = ans->fail_code;
    const char *msg = strcmp(code, EMAILVAL_CODE_TIMEOUT) == 0   ? EV_MSG_TIMED_OUT
                      : strcmp(code, EMAILVAL_CODE_ABORTED) == 0 ? EV_MSG_ABORTED
                                                                 : EV_MSG_UNREACHABLE;
    return ev_fail(err, c->a, EMAILVAL_ERR_CONNECTION, 0, code, msg, NULL, false, 0);
  }
  if (ans->eof || size == 0) {
    return EMAILVAL_OK;
  }
  int rc = EMAILVAL_TRANSPORT_OK;
  ptrdiff_t got = 0;
  if (emailval_cancel_requested(ans->cancel)) {
    rc = EMAILVAL_TRANSPORT_ABORTED;
  } else {
    got = c->transport->read(c->transport->ctx, ans->res.body, buf, size);
    if (got < 0) {
      rc = got < -4 ? EMAILVAL_TRANSPORT_CONNECTION : (int)got;
    } else if ((size_t)got > size) {
      rc = EMAILVAL_TRANSPORT_CONNECTION;
    }
  }
  if (rc == EMAILVAL_TRANSPORT_OK) {
    if (got == 0) {
      ans->eof = true;
    }
    *n = (size_t)got;
    return EMAILVAL_OK;
  }
  if (rc == EMAILVAL_TRANSPORT_NO_MEMORY) {
    return ev_fail_oom(err, c->a);
  }
  ans->failed = true;
  ans->fail_code = (rc == EMAILVAL_TRANSPORT_ABORTED || emailval_cancel_requested(ans->cancel)) ? EMAILVAL_CODE_ABORTED
                   : rc == EMAILVAL_TRANSPORT_TIMEOUT ? EMAILVAL_CODE_TIMEOUT
                                                      : EMAILVAL_CODE_CONNECTION_ERROR;
  return ev_answer_read(ans, buf, size, n, err);
}

void ev_answer_close(ev_answer *ans) {
  if (ans->open && ans->res.body_set) {
    ans->client->transport->close(ans->client->transport->ctx, ans->res.body);
  }
  ans->open = false;
  ev_buf_free(&ans->body);
  ev_response_clear(&ans->res);
}

/* ---- operations ---- */

static emailval_kind json_call(emailval_client *c, ev_call *call, const emailval_call_options *opts, int model,
                               void **out, emailval_error **err) {
  ev_answer ans;
  emailval_kind k = ev_send(c, call, opts, false, &ans, err);
  if (k == EMAILVAL_OK) {
    k = ev_decode_answer(c, &ans, model, out, err);
    ev_buf_free(&ans.body);
    ev_response_clear(&ans.res);
  }
  ev_call_free(call);
  return k;
}

#define CHECK_OUT(c, out, err)                                                                                         \
  do {                                                                                                                 \
    if (err != NULL) {                                                                                                 \
      *err = NULL;                                                                                                     \
    }                                                                                                                  \
    if (c == NULL || out == NULL) {                                                                                    \
      return ev_fail_arg(err, NULL, "client and out must not be NULL");                                                \
    }                                                                                                                  \
    *out = NULL;                                                                                                       \
  } while (0)

emailval_kind emailval_validate(emailval_client *c, const char *email, const emailval_validate_options *options,
                                const emailval_call_options *call_opts, emailval_validation_result **out,
                                emailval_error **err) {
  CHECK_OUT(c, out, err);
  if (email == NULL) {
    return ev_fail_arg(err, c->a, "email must not be NULL");
  }
  ev_buf body;
  ev_buf_init(&body, c->a);
  ev_buf_puts(&body, "{\"email\":");
  ev_json_write_string(&body, email, strlen(email));
  if (options != NULL) {
    if (options->ip_address != NULL) {
      ev_buf_puts(&body, ",\"ip_address\":");
      ev_json_write_string(&body, options->ip_address, strlen(options->ip_address));
    }
    if (options->timeout != 0) {
      ev_buf_puts(&body, ",\"timeout\":");
      ev_buf_put_i64(&body, options->timeout);
    }
    if (options->fresh != EMAILVAL_UNSET) {
      ev_buf_puts(&body, options->fresh == EMAILVAL_TRUE ? ",\"fresh\":true" : ",\"fresh\":false");
    }
  }
  ev_buf_putc(&body, '}');
  if (body.failed) {
    ev_buf_free(&body);
    return ev_fail_oom(err, c->a);
  }
  ev_call call;
  ev_call_init(&call, c->a, "POST", "/v1/validate");
  call.body = body.data;
  call.body_len = body.len;
  call.has_body = true;
  call.content_type = "application/json";
  emailval_kind k = json_call(c, &call, call_opts, EV_MODEL_RESULT, (void **)out, err);
  ev_secure_zero(body.data, body.len); /* the checked address */
  ev_buf_free(&body);
  return k;
}

emailval_kind emailval_credits_get(emailval_client *c, const emailval_call_options *call_opts, emailval_credits **out,
                                   emailval_error **err) {
  CHECK_OUT(c, out, err);
  ev_call call;
  ev_call_init(&call, c->a, "GET", "/v1/credits");
  return json_call(c, &call, call_opts, EV_MODEL_CREDITS, (void **)out, err);
}

emailval_kind emailval_usage_get(emailval_client *c, const emailval_usage_options *options,
                                 const emailval_call_options *call_opts, emailval_usage **out, emailval_error **err) {
  CHECK_OUT(c, out, err);
  ev_call call;
  ev_call_init(&call, c->a, "GET", "/v1/usage");
  if (options != NULL) {
    ev_call_query(&call, "from", options->from);
    ev_call_query(&call, "to", options->to);
    ev_call_query(&call, "group_by", options->group_by);
  }
  return json_call(c, &call, call_opts, EV_MODEL_USAGE, (void **)out, err);
}

emailval_kind emailval_status_get(emailval_client *c, const emailval_call_options *call_opts,
                                  emailval_service_status **out, emailval_error **err) {
  CHECK_OUT(c, out, err);
  ev_call call;
  ev_call_init(&call, c->a, "GET", "/v1/status");
  return json_call(c, &call, call_opts, EV_MODEL_STATUS, (void **)out, err);
}
