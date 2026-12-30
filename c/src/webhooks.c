/*
 * Webhook verification (the Standard Webhooks scheme): HMAC-SHA256 over
 * "<webhook-id>.<webhook-timestamp>.<raw body>" with the endpoint secret (the base64 after "whsec_"); header
 * "webhook-signature: v1,<base64> [v1,<base64> ...]". The comparison runs in constant time.
 */
#include "internal.h"

#include <math.h>
#include <string.h>
#include <time.h>

#define MSG_MISSING_HEADERS "Missing webhook headers."
#define MSG_BAD_TIMESTAMP "Invalid webhook timestamp."
#define MSG_TOLERANCE "Webhook timestamp is outside the allowed tolerance."
#define MSG_MISSING_SECRET "Missing webhook secret."
#define MSG_BAD_SECRET "The webhook secret is not valid (expected whsec_ followed by base64)."
#define MSG_NO_MATCH "No webhook signature matched."
#define MSG_NOT_JSON "The webhook body is not JSON."

static emailval_kind webhook_error(emailval_error **err, const emailval_allocator *a, const char *message) {
  return ev_fail(err, a, EMAILVAL_ERR_WEBHOOK_VERIFICATION, 0, EMAILVAL_CODE_WEBHOOK_VERIFICATION, message, NULL, false,
                 0);
}

/* All values of a header name (any case), in order, joined with a space. NULL names or values are skipped. */
static void header(const emailval_header *headers, size_t count, const char *name, ev_buf *out) {
  bool first = true;
  for (size_t i = 0; headers != NULL && i < count; i++) {
    if (headers[i].name == NULL || headers[i].value == NULL || !ev_strieq(headers[i].name, name)) {
      continue;
    }
    if (!first) {
      ev_buf_putc(out, ' ');
    }
    ev_buf_puts(out, headers[i].value);
    first = false;
  }
}

/* Decodes the secret into key (at most key_cap bytes). Returns NULL on success or the failure message. */
static const char *webhook_key(const char *secret, ev_buf *key) {
  if (secret == NULL || secret[0] == '\0') {
    return MSG_MISSING_SECRET;
  }
  if (strncmp(secret, "whsec_", 6) == 0) {
    secret += 6;
  }
  size_t len = strlen(secret);
  if (!ev_buf_reserve(key, ev_base64_max_decoded(len))) {
    return NULL; /* out of memory: the caller checks key->failed */
  }
  size_t n = 0;
  if (!ev_base64_decode(secret, len, key->data, &n) || n == 0) {
    return MSG_BAD_SECRET;
  }
  key->len = n;
  return NULL;
}

static void mac(const ev_buf *key, const char *id, size_t id_len, const char *ts, size_t ts_len, const void *payload,
                size_t payload_len, unsigned char out[EV_SHA256_LEN]) {
  ev_hmac h;
  ev_hmac_init(&h, key->data, key->len);
  ev_hmac_update(&h, id, id_len);
  ev_hmac_update(&h, ".", 1);
  ev_hmac_update(&h, ts, ts_len);
  ev_hmac_update(&h, ".", 1);
  ev_hmac_update(&h, payload, payload_len);
  ev_hmac_final(&h, out);
}

static void wipe(ev_buf *b) {
  if (b->data != NULL) {
    ev_secure_zero(b->data, b->cap);
  }
  ev_buf_free(b);
}

static bool is_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f'; }

/* Whether one signature entry ("v1,<base64>", a trailing comma allowed) matches expected. */
static bool entry_matches(const char *e, size_t len, const unsigned char expected[EV_SHA256_LEN]) {
  if (len > 0 && e[len - 1] == ',') {
    len--; /* a stack that joined repeated header lines with ", " */
  }
  const char *comma = memchr(e, ',', len);
  if (comma == NULL || comma - e != 2 || memcmp(e, "v1", 2) != 0) {
    return false;
  }
  const char *sig = comma + 1;
  size_t sig_len = len - 3;
  /* 44 characters hold 32 bytes; anything much longer cannot match */
  unsigned char given[96];
  size_t n;
  if (sig_len == 0 || sig_len > 128 || !ev_base64_decode(sig, sig_len, given, &n)) {
    return false;
  }
  bool match = ev_ct_equal(given, n, expected, EV_SHA256_LEN);
  ev_secure_zero(given, sizeof given);
  return match;
}

emailval_kind emailval_verify_webhook(const void *payload, size_t payload_len, const emailval_header *headers,
                                      size_t header_count, const char *secret, const emailval_webhook_options *options,
                                      emailval_webhook_event **out, emailval_error **err) {
  const emailval_allocator *a = ev_alloc_or_default(options != NULL ? options->allocator : NULL);
  if (err != NULL) {
    *err = NULL;
  }
  if (out == NULL || (payload == NULL && payload_len > 0)) {
    return ev_fail_arg(err, a, "out must not be NULL and payload must be set");
  }
  *out = NULL;
  if (payload == NULL) {
    payload = "";
  }
  ev_buf id, ts, sigs, key;
  ev_buf_init(&id, a);
  ev_buf_init(&ts, a);
  ev_buf_init(&sigs, a);
  ev_buf_init(&key, a);
  emailval_kind k = EMAILVAL_OK;
  header(headers, header_count, "webhook-id", &id);
  header(headers, header_count, "webhook-timestamp", &ts);
  header(headers, header_count, "webhook-signature", &sigs);
  if (id.failed || ts.failed || sigs.failed) {
    k = ev_fail_oom(err, a);
    goto done;
  }
  if (id.len == 0 || ts.len == 0 || sigs.len == 0) {
    k = webhook_error(err, a, MSG_MISSING_HEADERS);
    goto done;
  }
  if (ts.len > 12 || !ev_is_digits((const char *)ts.data, ts.len)) {
    k = webhook_error(err, a, MSG_BAD_TIMESTAMP);
    goto done;
  }
  int64_t stamp = 0;
  for (size_t i = 0; i < ts.len; i++) {
    stamp = stamp * 10 + (ts.data[i] - '0'); /* at most 12 digits: never overflows */
  }
  double tolerance = EMAILVAL_DEFAULT_WEBHOOK_TOLERANCE;
  int64_t now = (int64_t)time(NULL);
  if (options != NULL) {
    if (options->tolerance != 0) {
      tolerance = options->tolerance;
    }
    if (options->has_now) {
      now = options->now;
    }
  }
  if (!(fabs((double)now - (double)stamp) <= tolerance)) {
    k = webhook_error(err, a, MSG_TOLERANCE);
    goto done;
  }
  const char *bad = webhook_key(secret, &key);
  if (key.failed) {
    k = ev_fail_oom(err, a);
    goto done;
  }
  if (bad != NULL) {
    k = webhook_error(err, a, bad);
    goto done;
  }
  unsigned char expected[EV_SHA256_LEN];
  mac(&key, (const char *)id.data, id.len, (const char *)ts.data, ts.len, payload, payload_len, expected);
  bool matched = false;
  const char *s = (const char *)sigs.data;
  size_t i = 0;
  while (i < sigs.len && !matched) {
    while (i < sigs.len && is_space(s[i])) {
      i++;
    }
    size_t start = i;
    while (i < sigs.len && !is_space(s[i])) {
      i++;
    }
    if (i > start) {
      matched = entry_matches(s + start, i - start, expected);
    }
  }
  ev_secure_zero(expected, sizeof expected);
  if (!matched) {
    k = webhook_error(err, a, MSG_NO_MATCH);
    goto done;
  }
  ev_arena *arena;
  emailval_webhook_event *event = ev_model_new(a, sizeof *event, &arena);
  if (event == NULL) {
    k = ev_fail_oom(err, a);
    goto done;
  }
  bool oom = false;
  const emailval_json *root = ev_json_parse(arena, payload, payload_len, &oom);
  if (root == NULL || root->type != EMAILVAL_JSON_OBJECT) {
    ev_model_free(event);
    k = oom ? ev_fail_oom(err, a) : webhook_error(err, a, MSG_NOT_JSON);
    goto done;
  }
  /* any object is an event (forward compatible): a member of another type is left NULL */
  event->type = emailval_json_string(emailval_json_get(root, "type"), NULL);
  event->timestamp = emailval_json_string(emailval_json_get(root, "timestamp"), NULL);
  event->data = emailval_json_get(root, "data");
  event->body = root;
  *out = event;
done:
  ev_buf_free(&id);
  ev_buf_free(&ts);
  ev_buf_free(&sigs);
  wipe(&key);
  return k;
}

emailval_kind emailval_sign_webhook(const char *msg_id, int64_t timestamp, const void *payload, size_t payload_len,
                                    const char *secret, const emailval_allocator *allocator, char **out,
                                    emailval_error **err) {
  const emailval_allocator *a = ev_alloc_or_default(allocator);
  if (err != NULL) {
    *err = NULL;
  }
  if (out == NULL || msg_id == NULL || (payload == NULL && payload_len > 0)) {
    return ev_fail_arg(err, a, "out and msg_id must not be NULL and payload must be set");
  }
  *out = NULL;
  if (payload == NULL) {
    payload = "";
  }
  ev_buf key;
  ev_buf_init(&key, a);
  const char *bad = webhook_key(secret, &key);
  if (key.failed) {
    wipe(&key);
    return ev_fail_oom(err, a);
  }
  if (bad != NULL) {
    wipe(&key);
    return webhook_error(err, a, bad);
  }
  char ts[24];
  size_t ts_len = ev_snprintf(ts, sizeof ts, "%lld", (long long)timestamp);
  unsigned char sig[EV_SHA256_LEN];
  mac(&key, msg_id, strlen(msg_id), ts, ts_len, payload, payload_len, sig);
  wipe(&key);
  ev_buf b;
  ev_buf_init(&b, a);
  ev_buf_puts(&b, "v1,");
  ev_base64_encode(sig, sizeof sig, &b);
  ev_secure_zero(sig, sizeof sig);
  *out = ev_buf_take(&b, NULL);
  if (*out == NULL) {
    return ev_fail_oom(err, a);
  }
  return EMAILVAL_OK;
}
