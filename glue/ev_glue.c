/* Between the V module and the C SDK it brings: see ev_glue.h. */
#include "ev_glue.h"

#include "internal.h" /* the C SDK's own header: the User-Agent, and a stored answer read again */

#include <limits.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#define USER_AGENT "email-validation-v/1.0.1"

/* Around one call: holds a V object on this stack until it is through (ev_glue.h, keep), and hands its error over. */
#define BEGIN(object)                                                                                                  \
  void *volatile kept = (object);                                                                                      \
  emailval_error *failure = NULL
#define END()                                                                                                          \
  do {                                                                                                                 \
    (void)kept;                                                                                                        \
    *err = failure;                                                                                                    \
  } while (0)

typedef struct evv_client {
  emailval_client *client;
  emailval_transport transport;
  emailval_hooks hooks;
  evv_send_fn send;
  evv_sleep_fn sleep;
  evv_now_fn now;
  void *v;
  atomic_int holders;
} evv_client;

typedef struct evv_token {
  emailval_cancel *cancel;
  atomic_int holders;
} evv_token;

/* A results stream reads through its client and asks its token, so it holds both: whichever of the three V closes first,
 * nothing is freed while another one still needs it. */
typedef struct evv_stream {
  emailval_results_stream *stream;
  evv_client *client;
  evv_token *token; /* or NULL */
} evv_stream;

/* The body of an answer a V transport gave, read by the C SDK. */
typedef struct evv_body {
  size_t len;
  size_t at;
  unsigned char bytes[];
} evv_body;

static emailval_call_options call_options(double request_timeout, void *cancel) {
  emailval_call_options call = {0};
  call.request_timeout = request_timeout;
  call.cancel = cancel != NULL ? ((evv_token *)cancel)->cancel : NULL;
  return call;
}

static emailval_flag flag(int value) {
  return value > 0 ? EMAILVAL_TRUE : value == 0 ? EMAILVAL_FALSE : EMAILVAL_UNSET;
}

/* ---- transport ---- */

static int transport_send(void *ctx, const emailval_request *request, emailval_response *answer) {
  evv_client *c = ctx;
  int result = c->send(c->v, (void *)(uintptr_t)request, answer);
  if (result != EMAILVAL_TRANSPORT_OK && emailval_cancel_requested(request->cancel)) {
    return EMAILVAL_TRANSPORT_ABORTED;
  }
  return result;
}

static ptrdiff_t transport_read(void *ctx, void *body, unsigned char *buf, size_t size) {
  (void)ctx;
  evv_body *b = body;
  size_t left = b->len - b->at;
  size_t n = left < size ? left : size;
  memcpy(buf, b->bytes + b->at, n);
  b->at += n;
  return (ptrdiff_t)n;
}

static void transport_close(void *ctx, void *body) {
  (void)ctx;
  free(body);
}

static int hook_sleep(void *ctx, double seconds, const emailval_cancel *cancel) {
  evv_client *c = ctx;
  return c->sleep(c->v, seconds) != 0 || emailval_cancel_requested(cancel);
}

static double hook_now(void *ctx) {
  evv_client *c = ctx;
  return c->now(c->v);
}

const char *evv_header_name(void *request, size_t index) {
  const emailval_request *r = request;
  return index < r->header_count ? r->headers[index].name : NULL;
}

const char *evv_header_value(void *request, size_t index) {
  const emailval_request *r = request;
  return index < r->header_count ? r->headers[index].value : NULL;
}

int evv_request_cancelled(void *request) {
  const emailval_request *r = request;
  return emailval_cancel_requested(r->cancel) ? 1 : 0;
}

int evv_answer_header(void *answer, const char *name, size_t name_len, const char *value, size_t value_len) {
  return emailval_response_add_header(answer, name, name_len, value, value_len);
}

int evv_answer(void *answer, int status, const void *body, size_t len) {
  evv_body *b = len < SIZE_MAX - sizeof *b ? malloc(sizeof *b + len) : NULL;
  if (b == NULL) {
    return EMAILVAL_TRANSPORT_NO_MEMORY;
  }
  b->len = len;
  b->at = 0;
  if (len > 0) {
    memcpy(b->bytes, body, len);
  }
  emailval_response_set_status(answer, status);
  emailval_response_set_body(answer, b);
  return EMAILVAL_TRANSPORT_OK;
}

/* ---- client ---- */

void *evv_client_new(const char *api_key, const char *base_url, double timeout, int max_retries, double max_retry_wait,
                     void *send, void *sleep, void *now, void *v, void **err) {
  BEGIN(v);
  evv_client *c = calloc(1, sizeof *c);
  if (c == NULL) {
    return NULL;
  }
  c->v = v;
  atomic_init(&c->holders, 1);
  emailval_client_options options;
  emailval_client_options_init(&options);
  options.base_url = base_url;
  options.timeout = timeout;
  options.max_retries = max_retries;
  options.max_retry_wait = max_retry_wait;
  if (send != NULL) {
    c->send = (evv_send_fn)(uintptr_t)send;
    c->transport.ctx = c;
    c->transport.send = transport_send;
    c->transport.read = transport_read;
    c->transport.close = transport_close;
    options.transport = &c->transport;
  }
  if (sleep != NULL && now != NULL) {
    c->sleep = (evv_sleep_fn)(uintptr_t)sleep;
    c->now = (evv_now_fn)(uintptr_t)now;
    c->hooks.sleep = hook_sleep;
    c->hooks.now = hook_now;
    c->hooks.ctx = c;
    options.hooks = &c->hooks;
  }
  emailval_kind kind = emailval_client_new(api_key, &options, &c->client, &failure);
  END();
  if (kind != EMAILVAL_OK) {
    free(c);
    return NULL;
  }
  (void)ev_strlcpy(c->client->user_agent, USER_AGENT, sizeof c->client->user_agent);
  return c;
}

/* Gives up one hold: V's own, or an open stream's. */
void evv_client_free(void *client) {
  evv_client *c = client;
  if (c != NULL && atomic_fetch_sub(&c->holders, 1) == 1) {
    emailval_client_free(c->client);
    free(c);
  }
}

char *evv_client_describe(void *client) {
  evv_client *c = client;
  size_t size = emailval_client_describe(c->client, NULL, 0) + 1;
  char *text = ev_alloc(NULL, size);
  if (text != NULL) {
    (void)emailval_client_describe(c->client, text, size);
  }
  return text;
}

#define CLIENT(handle) (((evv_client *)(handle))->client)

/* ---- single address, account ---- */

void *evv_validate(void *keep, void *client, const char *email, const char *ip_address, int timeout, int fresh,
                   double request_timeout, void *cancel, void **err) {
  BEGIN(keep);
  emailval_validate_options options = {0};
  options.ip_address = ip_address;
  options.timeout = timeout;
  options.fresh = flag(fresh);
  emailval_call_options call = call_options(request_timeout, cancel);
  emailval_validation_result *out = NULL;
  (void)emailval_validate(CLIENT(client), email, &options, &call, &out, &failure);
  END();
  return out;
}

void *evv_credits(void *keep, void *client, double request_timeout, void *cancel, void **err) {
  BEGIN(keep);
  emailval_call_options call = call_options(request_timeout, cancel);
  emailval_credits *out = NULL;
  (void)emailval_credits_get(CLIENT(client), &call, &out, &failure);
  END();
  return out;
}

void *evv_usage(void *keep, void *client, const char *from, const char *to, const char *group_by,
                double request_timeout, void *cancel, void **err) {
  BEGIN(keep);
  emailval_usage_options options = {from, to, group_by};
  emailval_call_options call = call_options(request_timeout, cancel);
  emailval_usage *out = NULL;
  (void)emailval_usage_get(CLIENT(client), &options, &call, &out, &failure);
  END();
  return out;
}

void *evv_status(void *keep, void *client, double request_timeout, void *cancel, void **err) {
  BEGIN(keep);
  emailval_call_options call = call_options(request_timeout, cancel);
  emailval_service_status *out = NULL;
  (void)emailval_status_get(CLIENT(client), &call, &out, &failure);
  END();
  return out;
}

/* ---- bulk jobs ---- */

void *evv_bulk_create(void *keep, void *client, void *emails, size_t email_count, void *file, size_t file_len,
                      const char *file_path, const char *content_type, int column_index, const char *column_name,
                      int has_header, int start, const char *webhook_endpoint_id, const char *idempotency_key,
                      double request_timeout, void *cancel, void **err) {
  BEGIN(keep);
  emailval_bulk_create_params params = {0};
  params.emails = emails;
  params.email_count = email_count;
  params.file = file;
  params.file_len = file_len;
  params.file_path = file_path;
  params.content_type = content_type;
  params.column_index = column_index;
  params.column_name = column_name;
  params.has_header = flag(has_header);
  params.start = flag(start);
  params.webhook_endpoint_id = webhook_endpoint_id;
  params.idempotency_key = idempotency_key;
  emailval_call_options call = call_options(request_timeout, cancel);
  emailval_bulk_job *out = NULL;
  (void)emailval_bulk_create(CLIENT(client), &params, &call, &out, &failure);
  END();
  return out;
}

void *evv_bulk_job(void *keep, void *client, int action, const char *job_id, double request_timeout, void *cancel,
                   void **err) {
  BEGIN(keep);
  emailval_call_options call = call_options(request_timeout, cancel);
  emailval_bulk_job *out = NULL;
  switch (action) {
  case 0:
    (void)emailval_bulk_get(CLIENT(client), job_id, &call, &out, &failure);
    break;
  case 1:
    (void)emailval_bulk_start(CLIENT(client), job_id, &call, &out, &failure);
    break;
  default:
    (void)emailval_bulk_cancel(CLIENT(client), job_id, &call, &out, &failure);
  }
  END();
  return out;
}

typedef struct evv_progress {
  evv_progress_fn fn;
  void *v;
} evv_progress;

static int on_progress(void *ctx, const emailval_bulk_job *job) {
  evv_progress *p = ctx;
  return p->fn(p->v, (void *)(uintptr_t)job);
}

void *evv_bulk_wait(void *keep, void *client, const char *job_id, double interval, double timeout, void *progress,
                    void *v, double request_timeout, void *cancel, void **err) {
  BEGIN(keep);
  evv_progress p = {(evv_progress_fn)(uintptr_t)progress, v};
  emailval_wait_options options = {0};
  options.interval = interval;
  options.timeout = timeout;
  if (progress != NULL) {
    options.on_progress = on_progress;
    options.ctx = &p;
  }
  emailval_call_options call = call_options(request_timeout, cancel);
  emailval_bulk_job *out = NULL;
  (void)emailval_bulk_wait(CLIENT(client), job_id, &options, &call, &out, &failure);
  END();
  return out;
}

static emailval_results_options results_options(const char *filter, void *filters, size_t filter_count,
                                                const char *columns, int escape_formulas, const char *range) {
  emailval_results_options options = {0};
  options.filter = filter;
  options.filters = filters;
  options.filter_count = filter_count;
  options.columns = columns;
  options.escape_formulas = flag(escape_formulas);
  options.range = range;
  return options;
}

void *evv_bulk_results(void *keep, void *client, const char *job_id, const char *filter, void *filters,
                       size_t filter_count, const char *columns, int escape_formulas, const char *range,
                       double request_timeout, void *cancel, void *len, void **err) {
  BEGIN(keep);
  emailval_results_options options =
      results_options(filter, filters, filter_count, columns, escape_formulas, range);
  emailval_call_options call = call_options(request_timeout, cancel);
  unsigned char *out = NULL;
  size_t size = 0;
  emailval_kind kind = emailval_bulk_results(CLIENT(client), job_id, &options, &call, &out, &size, &failure);
  if (kind == EMAILVAL_OK && size > INT_MAX) { /* the largest array V has on every platform */
    emailval_free(out);
    out = NULL;
    (void)ev_fail_arg(&failure, NULL, "The results are too large for one array: use bulk_download.");
  }
  END();
  *(size_t *)len = size;
  return out;
}

void *evv_bulk_results_open(void *keep, void *client, const char *job_id, const char *filter, void *filters,
                            size_t filter_count, const char *columns, int escape_formulas, const char *range,
                            double request_timeout, void *cancel, void **err) {
  BEGIN(keep);
  emailval_results_options options =
      results_options(filter, filters, filter_count, columns, escape_formulas, range);
  emailval_call_options call = call_options(request_timeout, cancel);
  evv_stream *out = calloc(1, sizeof *out);
  if (out == NULL) {
    (void)ev_fail_oom(&failure, NULL);
  } else if (emailval_bulk_results_open(CLIENT(client), job_id, &options, &call, &out->stream, &failure) !=
             EMAILVAL_OK) {
    free(out);
    out = NULL;
  } else {
    out->client = client;
    atomic_fetch_add(&out->client->holders, 1);
    out->token = cancel;
    if (out->token != NULL) {
      atomic_fetch_add(&out->token->holders, 1);
    }
  }
  END();
  return out;
}

int64_t evv_stream_read(void *keep, void *stream, void *buf, size_t size, void **err) {
  BEGIN(keep);
  size_t got = 0;
  emailval_kind kind = emailval_results_stream_read(((evv_stream *)stream)->stream, buf, size, &got, &failure);
  END();
  return kind == EMAILVAL_OK ? (int64_t)got : -1;
}

void evv_stream_close(void *stream) {
  evv_stream *s = stream;
  if (s != NULL) {
    emailval_results_stream_close(s->stream);
    evv_client_free(s->client);
    evv_cancel_free(s->token);
    free(s);
  }
}

int64_t evv_bulk_download(void *keep, void *client, const char *job_id, const char *path, const char *filter,
                          void *filters, size_t filter_count, const char *columns, int escape_formulas, int resume,
                          double request_timeout, void *cancel, void **err) {
  BEGIN(keep);
  emailval_download_options options = {0};
  options.filter = filter;
  options.filters = filters;
  options.filter_count = filter_count;
  options.columns = columns;
  options.escape_formulas = flag(escape_formulas);
  options.resume = flag(resume);
  emailval_call_options call = call_options(request_timeout, cancel);
  int64_t size = 0;
  emailval_kind kind = emailval_bulk_download(CLIENT(client), job_id, path, &options, &call, &size, &failure);
  END();
  return kind == EMAILVAL_OK ? size : -1;
}

/* ---- stored answers ---- */

void *evv_from_json(int what, const char *json, size_t len, void **err) {
  BEGIN(NULL);
  void *out = NULL;
  if (what == 0) {
    emailval_validation_result *result = NULL;
    (void)emailval_validation_result_from_json(json, len, NULL, &result, &failure);
    out = result;
  } else if (what == 1) {
    emailval_credits *credits = NULL;
    (void)emailval_credits_from_json(json, len, NULL, &credits, &failure);
    out = credits;
  } else if (what == 2) {
    emailval_usage *usage = NULL;
    (void)emailval_usage_from_json(json, len, NULL, &usage, &failure);
    out = usage;
  } else if (what == 3) {
    emailval_service_status *status = NULL;
    (void)emailval_service_status_from_json(json, len, NULL, &status, &failure);
    out = status;
  } else {
    emailval_bulk_job *job = NULL;
    (void)emailval_bulk_job_from_json(json, len, NULL, &job, &failure);
    out = job;
  }
  END();
  return out;
}

/* ---- webhooks ---- */

void *evv_verify_webhook(const void *payload, size_t len, void *names, void *values, size_t count, const char *secret,
                         double tolerance, int has_now, int64_t now, void **err) {
  BEGIN(NULL);
  char **name = names;
  char **value = values;
  emailval_header *headers = calloc(count + 1, sizeof *headers);
  if (headers == NULL) {
    return NULL;
  }
  for (size_t i = 0; i < count; i++) {
    headers[i].name = name[i];
    headers[i].value = value[i];
  }
  emailval_webhook_options options = {0};
  options.tolerance = tolerance;
  options.has_now = has_now != 0;
  options.now = now;
  emailval_webhook_event *event = NULL;
  (void)emailval_verify_webhook(payload, len, headers, count, secret, &options, &event, &failure);
  free(headers);
  END();
  return event;
}

char *evv_sign_webhook(const char *msg_id, int64_t timestamp, const void *payload, size_t len, const char *secret,
                       void **err) {
  BEGIN(NULL);
  char *out = NULL;
  (void)emailval_sign_webhook(msg_id, timestamp, payload, len, secret, NULL, &out, &failure);
  END();
  return out;
}

const char *evv_event_type(void *event) { return ((emailval_webhook_event *)event)->type; }

const char *evv_event_timestamp(void *event) { return ((emailval_webhook_event *)event)->timestamp; }

size_t evv_event_size(void *event) {
  const emailval_json *data = ((emailval_webhook_event *)event)->data;
  return emailval_json_type_of(data) == EMAILVAL_JSON_OBJECT ? emailval_json_size(data) : 0;
}

const char *evv_event_key(void *event, size_t index) {
  return emailval_json_key_at(((emailval_webhook_event *)event)->data, index);
}

const char *evv_event_text(void *event, size_t index, void *len) {
  return emailval_json_string(emailval_json_at(((emailval_webhook_event *)event)->data, index), len);
}

int evv_event_number(void *event, size_t index, void *number) {
  return emailval_json_int(emailval_json_at(((emailval_webhook_event *)event)->data, index), number) ? 1 : 0;
}

/* ---- memory ---- */

void evv_free_text(void *text) { emailval_free(text); }
void evv_free_error(void *err) { emailval_error_free(err); }
void evv_free_result(void *result) { emailval_validation_result_free(result); }
void evv_free_credits(void *credits) { emailval_credits_free(credits); }
void evv_free_usage(void *usage) { emailval_usage_free(usage); }
void evv_free_status(void *status) { emailval_service_status_free(status); }
void evv_free_job(void *job) { emailval_bulk_job_free(job); }
void evv_free_event(void *event) { emailval_webhook_event_free(event); }

/* ---- cancellation ---- */

void *evv_cancel_new(void) {
  evv_token *t = calloc(1, sizeof *t);
  if (t != NULL) {
    atomic_init(&t->holders, 1);
    t->cancel = emailval_cancel_new();
    if (t->cancel == NULL) {
      free(t);
      t = NULL;
    }
  }
  return t;
}

void evv_cancel_request(void *cancel) { emailval_cancel_request(((evv_token *)cancel)->cancel); }

int evv_cancel_requested(void *cancel) { return emailval_cancel_requested(((evv_token *)cancel)->cancel) ? 1 : 0; }

/* Gives up one hold: V's own, or an open stream's. */
void evv_cancel_free(void *cancel) {
  evv_token *t = cancel;
  if (t != NULL && atomic_fetch_sub(&t->holders, 1) == 1) {
    emailval_cancel_free(t->cancel);
    free(t);
  }
}
