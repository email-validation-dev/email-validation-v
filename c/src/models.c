/*
 * Models: decoding from the API's JSON and encoding back with its names, null kept. Unknown fields are
 * ignored; enum-like fields keep the raw string, so a value added to the API later never fails decoding. A field of
 * the wrong type is an unexpected_response, as in the other official SDKs.
 */
#include "internal.h"

#include <string.h>

/* ---- decoding helpers: false means a field of the wrong type ---- */

static bool get_str(const emailval_json *o, const char *key, const char **out) {
  const emailval_json *v = emailval_json_get(o, key);
  *out = NULL;
  if (v == NULL || v->type == EMAILVAL_JSON_NULL) {
    return true;
  }
  if (v->type != EMAILVAL_JSON_STRING) {
    return false;
  }
  *out = v->str;
  return true;
}

static bool get_int(const emailval_json *o, const char *key, int64_t *out) {
  const emailval_json *v = emailval_json_get(o, key);
  *out = 0;
  if (v == NULL || v->type == EMAILVAL_JSON_NULL) {
    return true;
  }
  return emailval_json_int(v, out);
}

static bool get_nint(const emailval_json *o, const char *key, emailval_nullable_int *out) {
  const emailval_json *v = emailval_json_get(o, key);
  out->has_value = false;
  out->value = 0;
  if (v == NULL || v->type == EMAILVAL_JSON_NULL) {
    return true;
  }
  out->has_value = true;
  return emailval_json_int(v, &out->value);
}

static bool get_nbool(const emailval_json *o, const char *key, emailval_nullable_bool *out) {
  const emailval_json *v = emailval_json_get(o, key);
  out->has_value = false;
  out->value = false;
  if (v == NULL || v->type == EMAILVAL_JSON_NULL) {
    return true;
  }
  out->has_value = true;
  return emailval_json_bool(v, &out->value);
}

static bool get_counts(ev_arena *arena, const emailval_json *o, const char *key, emailval_counts *out) {
  const emailval_json *v = emailval_json_get(o, key);
  out->items = NULL;
  out->count = 0;
  if (v == NULL || v->type == EMAILVAL_JSON_NULL) {
    return true;
  }
  if (v->type != EMAILVAL_JSON_OBJECT) {
    return false;
  }
  if (v->count == 0) {
    return true;
  }
  size_t bytes;
  if (!ev_mul(v->count, sizeof(emailval_count), &bytes)) {
    return false;
  }
  emailval_count *items = ev_arena_alloc(arena, bytes);
  if (items == NULL) {
    return false;
  }
  for (size_t i = 0; i < v->count; i++) {
    items[i].status = v->keys[i];
    if (!emailval_json_int(v->items[i], &items[i].count)) {
      return false;
    }
  }
  out->items = items;
  out->count = v->count;
  return true;
}

/* Allocates an array of n elements of size each; *ok becomes false when it fails. */
static void *alloc_array(ev_arena *arena, size_t n, size_t size, bool *ok) {
  size_t bytes;
  if (n == 0) {
    return NULL;
  }
  if (!ev_mul(n, size, &bytes)) {
    *ok = false;
    return NULL;
  }
  void *p = ev_arena_alloc(arena, bytes);
  if (p == NULL) {
    *ok = false;
  }
  return p;
}

static bool is_object(const emailval_json *v) { return v != NULL && v->type == EMAILVAL_JSON_OBJECT; }

static bool is_array_or_null(const emailval_json *v) {
  return v == NULL || v->type == EMAILVAL_JSON_NULL || v->type == EMAILVAL_JSON_ARRAY;
}

static bool decode_result(ev_arena *arena, const emailval_json *o, void *model) {
  emailval_validation_result *r = model;
  (void)arena;
  return is_object(o) && get_str(o, "email", &r->email) && get_str(o, "status", &r->status) &&
         get_str(o, "reason", &r->reason) && get_str(o, "action", &r->action) && get_str(o, "account", &r->account) &&
         get_str(o, "domain", &r->domain) && get_str(o, "did_you_mean", &r->did_you_mean) &&
         get_nbool(o, "free_email", &r->free_email) && get_nbool(o, "role_account", &r->role_account) &&
         get_nbool(o, "disposable", &r->disposable) && get_nbool(o, "catch_all_domain", &r->catch_all_domain) &&
         get_nbool(o, "mx_found", &r->mx_found) && get_str(o, "mx_record", &r->mx_record) &&
         get_str(o, "smtp_provider", &r->smtp_provider) && get_nint(o, "domain_age_days", &r->domain_age_days) &&
         get_str(o, "processed_at", &r->processed_at) && get_int(o, "credits_used", &r->credits_used) &&
         get_str(o, "request_id", &r->request_id);
}

static bool decode_credits(ev_arena *arena, const emailval_json *o, void *model) {
  emailval_credits *c = model;
  if (!is_object(o) || !get_int(o, "balance", &c->balance) || !get_int(o, "debt", &c->debt) ||
      !get_int(o, "pending", &c->pending)) {
    return false;
  }
  const emailval_json *lots = emailval_json_get(o, "lots");
  if (!is_array_or_null(lots)) {
    return false;
  }
  size_t n = emailval_json_size(lots);
  bool ok = true;
  emailval_credit_lot *items = alloc_array(arena, n, sizeof *items, &ok);
  for (size_t i = 0; ok && i < n; i++) {
    const emailval_json *lot = lots->items[i];
    ok = is_object(lot) && get_int(lot, "remaining", &items[i].remaining) &&
         get_str(lot, "expires_at", &items[i].expires_at);
  }
  c->lots = items;
  c->lot_count = n;
  return ok;
}

static bool decode_usage(ev_arena *arena, const emailval_json *o, void *model) {
  emailval_usage *u = model;
  if (!is_object(o) || !get_str(o, "from", &u->from) || !get_str(o, "to", &u->to) ||
      !get_str(o, "group_by", &u->group_by)) {
    return false;
  }
  const emailval_json *totals = emailval_json_get(o, "totals");
  if (totals != NULL && totals->type != EMAILVAL_JSON_NULL) {
    if (!is_object(totals) || !get_int(totals, "credits_used", &u->total_credits_used) ||
        !get_counts(arena, totals, "by_status", &u->total_by_status)) {
      return false;
    }
  }
  const emailval_json *items = emailval_json_get(o, "items");
  if (!is_array_or_null(items)) {
    return false;
  }
  size_t n = emailval_json_size(items);
  bool ok = true;
  if (ev_streq(u->group_by, EMAILVAL_GROUP_BY_KEY)) {
    emailval_usage_key *keys = alloc_array(arena, n, sizeof *keys, &ok);
    for (size_t i = 0; ok && i < n; i++) {
      const emailval_json *it = items->items[i];
      ok = is_object(it) && get_str(it, "key_id", &keys[i].key_id) && get_str(it, "name", &keys[i].name) &&
           get_str(it, "last4", &keys[i].last4) && get_int(it, "credits_used", &keys[i].credits_used);
    }
    u->keys = keys;
    u->key_count = n;
  } else {
    emailval_usage_day *days = alloc_array(arena, n, sizeof *days, &ok);
    for (size_t i = 0; ok && i < n; i++) {
      const emailval_json *it = items->items[i];
      ok = is_object(it) && get_str(it, "date", &days[i].date) && get_int(it, "credits_used", &days[i].credits_used) &&
           get_counts(arena, it, "by_status", &days[i].by_status);
    }
    u->days = days;
    u->day_count = n;
  }
  return ok;
}

static bool decode_status(ev_arena *arena, const emailval_json *o, void *model) {
  emailval_service_status *s = model;
  (void)arena;
  if (!is_object(o) || !get_str(o, "status", &s->status) || !get_str(o, "updated_at", &s->updated_at)) {
    return false;
  }
  const emailval_json *c = emailval_json_get(o, "components");
  if (c == NULL || c->type == EMAILVAL_JSON_NULL) {
    return true;
  }
  return is_object(c) && get_str(c, "website", &s->website) && get_str(c, "api", &s->api) &&
         get_str(c, "bulk", &s->bulk) && get_str(c, "sign_in", &s->sign_in) && get_str(c, "payments", &s->payments) &&
         get_str(c, "support", &s->support);
}

static bool decode_job(ev_arena *arena, const emailval_json *o, void *model) {
  emailval_bulk_job *j = model;
  return is_object(o) && get_str(o, "id", &j->id) && get_str(o, "status", &j->status) &&
         get_str(o, "filename", &j->filename) && get_nint(o, "total_rows", &j->total_rows) &&
         get_nint(o, "unique_emails", &j->unique_emails) && get_nint(o, "duplicates", &j->duplicates) &&
         get_nint(o, "syntax_invalid", &j->syntax_invalid) && get_nint(o, "local_answered", &j->local_answered) &&
         get_int(o, "processed", &j->processed) && get_int(o, "credits_reserved", &j->credits_reserved) &&
         get_int(o, "credits_charged", &j->credits_charged) && get_counts(arena, o, "counts", &j->counts) &&
         get_str(o, "error_code", &j->error_code) && get_str(o, "webhook_endpoint_id", &j->webhook_endpoint_id) &&
         get_str(o, "created_at", &j->created_at) && get_str(o, "started_at", &j->started_at) &&
         get_str(o, "finished_at", &j->finished_at) && get_str(o, "expires_at", &j->expires_at);
}

typedef bool (*decode_fn)(ev_arena *, const emailval_json *, void *);

static const struct {
  size_t size;
  decode_fn decode;
} MODELS[] = {
    [EV_MODEL_RESULT] = {sizeof(emailval_validation_result), decode_result},
    [EV_MODEL_CREDITS] = {sizeof(emailval_credits), decode_credits},
    [EV_MODEL_USAGE] = {sizeof(emailval_usage), decode_usage},
    [EV_MODEL_STATUS] = {sizeof(emailval_service_status), decode_status},
    [EV_MODEL_JOB] = {sizeof(emailval_bulk_job), decode_job},
};

/* Decodes text into a new model; *status_out tells the cause of a failure (oom or not JSON). */
static emailval_kind decode_model(const emailval_allocator *a, int which, const char *text, size_t len, void **out,
                                  bool *oom) {
  ev_arena *arena;
  void *model = ev_model_new(a, MODELS[which].size, &arena);
  *oom = false;
  if (model == NULL) {
    *oom = true;
    return EMAILVAL_ERR_NO_MEMORY;
  }
  const emailval_json *root = ev_json_parse(arena, text, len, oom);
  if (root == NULL || !MODELS[which].decode(arena, root, model)) {
    ev_model_free(model);
    return *oom ? EMAILVAL_ERR_NO_MEMORY : EMAILVAL_ERR_EMAIL_VALIDATION;
  }
  *out = model;
  return EMAILVAL_OK;
}

emailval_kind ev_decode_answer(emailval_client *c, ev_answer *ans, int which, void **out, emailval_error **err) {
  bool oom;
  emailval_kind k = decode_model(c->a, which, (const char *)ans->body.data, ans->body.len, out, &oom);
  if (k == EMAILVAL_OK) {
    return k;
  }
  if (oom) {
    return ev_fail_oom(err, c->a);
  }
  return ev_fail(err, c->a, EMAILVAL_ERR_EMAIL_VALIDATION, ans->res.status, EMAILVAL_CODE_UNEXPECTED_RESPONSE,
                 EV_MSG_NOT_JSON, ev_response_header(&ans->res, "X-Request-Id"), false, 0);
}

static emailval_kind from_json(int which, const char *json, size_t len, const emailval_allocator *a, void **out,
                               emailval_error **err) {
  if (out == NULL) {
    return ev_fail_arg(err, a, "out must not be NULL");
  }
  *out = NULL;
  bool oom;
  emailval_kind k = decode_model(a, which, json, len, out, &oom);
  if (k == EMAILVAL_OK) {
    return k;
  }
  if (oom) {
    return ev_fail_oom(err, a);
  }
  return ev_fail(err, a, EMAILVAL_ERR_EMAIL_VALIDATION, 0, EMAILVAL_CODE_UNEXPECTED_RESPONSE, EV_MSG_NOT_JSON, NULL,
                 false, 0);
}

emailval_kind emailval_validation_result_from_json(const char *json, size_t len, const emailval_allocator *a,
                                                   emailval_validation_result **out, emailval_error **err) {
  return from_json(EV_MODEL_RESULT, json, len, a, (void **)out, err);
}
emailval_kind emailval_credits_from_json(const char *json, size_t len, const emailval_allocator *a,
                                         emailval_credits **out, emailval_error **err) {
  return from_json(EV_MODEL_CREDITS, json, len, a, (void **)out, err);
}
emailval_kind emailval_usage_from_json(const char *json, size_t len, const emailval_allocator *a, emailval_usage **out,
                                       emailval_error **err) {
  return from_json(EV_MODEL_USAGE, json, len, a, (void **)out, err);
}
emailval_kind emailval_service_status_from_json(const char *json, size_t len, const emailval_allocator *a,
                                                emailval_service_status **out, emailval_error **err) {
  return from_json(EV_MODEL_STATUS, json, len, a, (void **)out, err);
}
emailval_kind emailval_bulk_job_from_json(const char *json, size_t len, const emailval_allocator *a,
                                          emailval_bulk_job **out, emailval_error **err) {
  return from_json(EV_MODEL_JOB, json, len, a, (void **)out, err);
}

void emailval_validation_result_free(emailval_validation_result *r) { ev_model_free(r); }
void emailval_credits_free(emailval_credits *c) { ev_model_free(c); }
void emailval_usage_free(emailval_usage *u) { ev_model_free(u); }
void emailval_service_status_free(emailval_service_status *s) { ev_model_free(s); }
void emailval_bulk_job_free(emailval_bulk_job *j) { ev_model_free(j); }
void emailval_webhook_event_free(emailval_webhook_event *e) { ev_model_free(e); }

bool emailval_counts_get(const emailval_counts *counts, const char *status, int64_t *out) {
  if (counts == NULL || status == NULL) {
    return false;
  }
  for (size_t i = counts->count; i-- > 0;) {
    if (ev_streq(counts->items[i].status, status)) {
      if (out != NULL) {
        *out = counts->items[i].count;
      }
      return true;
    }
  }
  return false;
}

bool emailval_bulk_job_is_terminal(const emailval_bulk_job *job) {
  return job != NULL && emailval_is_terminal_job_status(job->status);
}

/* ---- encoding ---- */

typedef struct writer {
  ev_buf b;
  bool first;
} writer;

static void key(writer *w, const char *k) {
  if (!w->first) {
    ev_buf_putc(&w->b, ',');
  }
  w->first = false;
  ev_json_write_string(&w->b, k, strlen(k));
  ev_buf_putc(&w->b, ':');
}

static void put_str(writer *w, const char *k, const char *v) {
  key(w, k);
  if (v == NULL) {
    ev_buf_puts(&w->b, "null");
  } else {
    ev_json_write_string(&w->b, v, strlen(v));
  }
}

static void put_int(writer *w, const char *k, int64_t v) {
  key(w, k);
  ev_buf_put_i64(&w->b, v);
}

static void put_nint(writer *w, const char *k, emailval_nullable_int v) {
  if (v.has_value) {
    put_int(w, k, v.value);
  } else {
    key(w, k);
    ev_buf_puts(&w->b, "null");
  }
}

static void put_nbool(writer *w, const char *k, emailval_nullable_bool v) {
  key(w, k);
  ev_buf_puts(&w->b, !v.has_value ? "null" : (v.value ? "true" : "false"));
}

static void open_obj(writer *w) {
  ev_buf_putc(&w->b, '{');
  w->first = true;
}

static void close_obj(writer *w) {
  ev_buf_putc(&w->b, '}');
  w->first = false;
}

static void put_counts(writer *w, const char *k, const emailval_counts *c) {
  key(w, k);
  open_obj(w);
  for (size_t i = 0; i < c->count; i++) {
    put_int(w, c->items[i].status != NULL ? c->items[i].status : "", c->items[i].count);
  }
  close_obj(w);
}

static emailval_kind finish(writer *w, char **out) {
  if (out == NULL) {
    ev_buf_free(&w->b);
    return EMAILVAL_ERR_ARGUMENT;
  }
  *out = ev_buf_take(&w->b, NULL);
  return *out != NULL ? EMAILVAL_OK : EMAILVAL_ERR_NO_MEMORY;
}

/* The output uses the default allocator: a model may be one the caller built (no arena of the SDK's in front of it),
 * and emailval_free finds the allocator in the block's own header. */
static void writer_init(writer *w, const void *model) {
  (void)model;
  ev_buf_init(&w->b, NULL);
  w->first = true;
}

emailval_kind emailval_validation_result_to_json(const emailval_validation_result *r, char **out) {
  if (r == NULL) {
    return EMAILVAL_ERR_ARGUMENT;
  }
  writer w;
  writer_init(&w, r);
  open_obj(&w);
  put_str(&w, "email", r->email);
  put_str(&w, "status", r->status);
  put_str(&w, "reason", r->reason);
  put_str(&w, "action", r->action);
  put_str(&w, "account", r->account);
  put_str(&w, "domain", r->domain);
  put_str(&w, "did_you_mean", r->did_you_mean);
  put_nbool(&w, "free_email", r->free_email);
  put_nbool(&w, "role_account", r->role_account);
  put_nbool(&w, "disposable", r->disposable);
  put_nbool(&w, "catch_all_domain", r->catch_all_domain);
  put_nbool(&w, "mx_found", r->mx_found);
  put_str(&w, "mx_record", r->mx_record);
  put_str(&w, "smtp_provider", r->smtp_provider);
  put_nint(&w, "domain_age_days", r->domain_age_days);
  put_str(&w, "processed_at", r->processed_at);
  put_int(&w, "credits_used", r->credits_used);
  put_str(&w, "request_id", r->request_id);
  close_obj(&w);
  return finish(&w, out);
}

emailval_kind emailval_credits_to_json(const emailval_credits *c, char **out) {
  if (c == NULL) {
    return EMAILVAL_ERR_ARGUMENT;
  }
  writer w;
  writer_init(&w, c);
  open_obj(&w);
  put_int(&w, "balance", c->balance);
  put_int(&w, "debt", c->debt);
  put_int(&w, "pending", c->pending);
  key(&w, "lots");
  ev_buf_putc(&w.b, '[');
  for (size_t i = 0; i < c->lot_count; i++) {
    if (i > 0) {
      ev_buf_putc(&w.b, ',');
    }
    open_obj(&w);
    put_int(&w, "remaining", c->lots[i].remaining);
    put_str(&w, "expires_at", c->lots[i].expires_at);
    close_obj(&w);
  }
  ev_buf_putc(&w.b, ']');
  close_obj(&w);
  return finish(&w, out);
}

emailval_kind emailval_usage_to_json(const emailval_usage *u, char **out) {
  if (u == NULL) {
    return EMAILVAL_ERR_ARGUMENT;
  }
  writer w;
  writer_init(&w, u);
  open_obj(&w);
  put_str(&w, "from", u->from);
  put_str(&w, "to", u->to);
  put_str(&w, "group_by", u->group_by);
  key(&w, "totals");
  open_obj(&w);
  put_int(&w, "credits_used", u->total_credits_used);
  put_counts(&w, "by_status", &u->total_by_status);
  close_obj(&w);
  key(&w, "items");
  ev_buf_putc(&w.b, '[');
  bool by_key = ev_streq(u->group_by, EMAILVAL_GROUP_BY_KEY);
  size_t n = by_key ? u->key_count : u->day_count;
  for (size_t i = 0; i < n; i++) {
    if (i > 0) {
      ev_buf_putc(&w.b, ',');
    }
    open_obj(&w);
    if (by_key) {
      put_str(&w, "key_id", u->keys[i].key_id);
      put_str(&w, "name", u->keys[i].name);
      put_str(&w, "last4", u->keys[i].last4);
      put_int(&w, "credits_used", u->keys[i].credits_used);
    } else {
      put_str(&w, "date", u->days[i].date);
      put_int(&w, "credits_used", u->days[i].credits_used);
      put_counts(&w, "by_status", &u->days[i].by_status);
    }
    close_obj(&w);
  }
  ev_buf_putc(&w.b, ']');
  close_obj(&w);
  return finish(&w, out);
}

emailval_kind emailval_service_status_to_json(const emailval_service_status *s, char **out) {
  if (s == NULL) {
    return EMAILVAL_ERR_ARGUMENT;
  }
  writer w;
  writer_init(&w, s);
  open_obj(&w);
  put_str(&w, "status", s->status);
  key(&w, "components");
  open_obj(&w);
  put_str(&w, "website", s->website);
  put_str(&w, "api", s->api);
  put_str(&w, "bulk", s->bulk);
  put_str(&w, "sign_in", s->sign_in);
  put_str(&w, "payments", s->payments);
  put_str(&w, "support", s->support);
  close_obj(&w);
  put_str(&w, "updated_at", s->updated_at);
  close_obj(&w);
  return finish(&w, out);
}

emailval_kind emailval_bulk_job_to_json(const emailval_bulk_job *j, char **out) {
  if (j == NULL) {
    return EMAILVAL_ERR_ARGUMENT;
  }
  writer w;
  writer_init(&w, j);
  open_obj(&w);
  put_str(&w, "id", j->id);
  put_str(&w, "status", j->status);
  put_str(&w, "filename", j->filename);
  put_nint(&w, "total_rows", j->total_rows);
  put_nint(&w, "unique_emails", j->unique_emails);
  put_nint(&w, "duplicates", j->duplicates);
  put_nint(&w, "syntax_invalid", j->syntax_invalid);
  put_nint(&w, "local_answered", j->local_answered);
  put_int(&w, "processed", j->processed);
  put_int(&w, "credits_reserved", j->credits_reserved);
  put_int(&w, "credits_charged", j->credits_charged);
  put_counts(&w, "counts", &j->counts);
  put_str(&w, "error_code", j->error_code);
  put_str(&w, "webhook_endpoint_id", j->webhook_endpoint_id);
  put_str(&w, "created_at", j->created_at);
  put_str(&w, "started_at", j->started_at);
  put_str(&w, "finished_at", j->finished_at);
  put_str(&w, "expires_at", j->expires_at);
  close_obj(&w);
  return finish(&w, out);
}

emailval_kind emailval_webhook_event_to_json(const emailval_webhook_event *e, char **out) {
  if (e == NULL) {
    return EMAILVAL_ERR_ARGUMENT;
  }
  writer w;
  writer_init(&w, e);
  ev_json_write(&w.b, e->body);
  return finish(&w, out);
}
