/* Private to the SDK: never installed. */
#ifndef EMAILVAL_INTERNAL_H
#define EMAILVAL_INTERNAL_H

#include "email_validation.h"

#include <stdarg.h>

/* ---- allocation ---- */

/* The default allocator (malloc/free), used when a caller passes NULL. */
extern const emailval_allocator ev_default_allocator;

const emailval_allocator *ev_alloc_or_default(const emailval_allocator *a);

/* Allocates size bytes that emailval_free releases (a header before the block remembers the allocator). Returns
 * NULL on overflow or when out of memory. */
void *ev_alloc(const emailval_allocator *a, size_t size);
void *ev_calloc(const emailval_allocator *a, size_t count, size_t size);

/* Overflow-checked size arithmetic: returns false when the result would not fit. */
bool ev_add(size_t a, size_t b, size_t *out);
bool ev_mul(size_t a, size_t b, size_t *out);

/* A bump arena: many small allocations freed at once. The arena itself is the first allocation. */
typedef struct ev_arena ev_arena;

ev_arena *ev_arena_new(const emailval_allocator *a);
void ev_arena_free(ev_arena *arena);
void *ev_arena_alloc(ev_arena *arena, size_t size); /* zeroed, aligned */
char *ev_arena_strndup(ev_arena *arena, const char *s, size_t len);
char *ev_arena_strdup(ev_arena *arena, const char *s);
const emailval_allocator *ev_arena_allocator(const ev_arena *arena);

/* A model allocated in its own arena: the object sits right after an arena pointer, so that the free function can
 * find the arena. */
void *ev_model_new(const emailval_allocator *a, size_t size, ev_arena **arena_out);
ev_arena *ev_model_arena(const void *model);
void ev_model_free(void *model);

/* A growable byte buffer (always NUL-terminated after its contents when data is not NULL). */
typedef struct ev_buf {
  const emailval_allocator *a;
  unsigned char *data;
  size_t len;
  size_t cap;
  bool failed; /* an allocation or size check failed: every later append is ignored */
} ev_buf;

void ev_buf_init(ev_buf *b, const emailval_allocator *a);
void ev_buf_free(ev_buf *b);
bool ev_buf_reserve(ev_buf *b, size_t extra);
void ev_buf_append(ev_buf *b, const void *data, size_t len);
void ev_buf_puts(ev_buf *b, const char *s);
void ev_buf_putc(ev_buf *b, char c);
void ev_buf_put_i64(ev_buf *b, int64_t v);
/* Hands the contents over as an emailval_free-able string (NULL when the buffer failed). */
char *ev_buf_take(ev_buf *b, size_t *len);

/* Bounded string helpers. */
size_t ev_strlcpy(char *dst, const char *src, size_t size);
size_t ev_snprintf(char *buf, size_t size, const char *fmt, ...)
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((format(printf, 3, 4)))
#endif
    ;
bool ev_streq(const char *a, const char *b);
bool ev_strieq(const char *a, const char *b);
bool ev_is_digits(const char *s, size_t len);

/* ---- errors ---- */

/* Creates an error (strings copied); stores it in *err when err is not NULL and returns kind. When the error itself
 * cannot be allocated, *err is NULL and the kind is still returned. */
emailval_kind ev_fail(emailval_error **err, const emailval_allocator *a, emailval_kind kind, int status,
                      const char *code, const char *message, const char *request_id, bool has_retry_after,
                      int64_t retry_after);
emailval_kind ev_fail_arg(emailval_error **err, const emailval_allocator *a, const char *message);
emailval_kind ev_fail_oom(emailval_error **err, const emailval_allocator *a);
emailval_kind ev_kind_for_status(int status);

/* Fixed messages. */
#define EV_MSG_NOT_JSON "The API answered with something other than JSON."
#define EV_MSG_UNREACHABLE "The API could not be reached."
#define EV_MSG_TIMED_OUT "The request timed out."
#define EV_MSG_ABORTED "The request was aborted."
#define EV_MSG_BAD_JOB_ID "Not a bulk job id (expected job_ followed by 22 letters and digits)."
#define EV_MSG_RANGE_REFUSED                                                                                           \
  "This download cannot be fetched in parts: use filter \"all\" (or valid, invalid or unknown alone with "             \
  "escape_formulas false) and columns \"original\" with a range."
#define EV_MSG_FILE_FAILED "The results file could not be read or written."
#define EV_MSG_PART_MISMATCH "The partial download does not match the result file."
#define EV_MSG_TOO_LARGE                                                                                               \
  "The answer is larger than this call accepts: use emailval_bulk_results_open or emailval_bulk_download."

/* ---- JSON (strict RFC 8259 reader, compact writer) ---- */

struct emailval_json {
  emailval_json_type type;
  bool boolean;
  /* numbers: the source text, and the integer value when it is an integer that fits */
  bool is_int;
  int64_t i;
  const char *num;
  /* strings */
  const char *str;
  size_t str_len;
  /* arrays and objects */
  size_t count;
  const emailval_json **items;
  const char **keys;
  size_t *key_lens;
};

#define EV_JSON_MAX_DEPTH 64

/* Parses len bytes into values allocated in arena. Returns NULL on any syntax error, invalid UTF-8, nesting deeper
 * than EV_JSON_MAX_DEPTH or allocation failure (*oom tells which, may be NULL). */
const emailval_json *ev_json_parse(ev_arena *arena, const char *text, size_t len, bool *oom);
bool ev_json_equal(const emailval_json *a, const emailval_json *b);
void ev_json_write(ev_buf *b, const emailval_json *v);
void ev_json_write_string(ev_buf *b, const char *s, size_t len);
/* A decimal number's approximate double value (locale-independent). */
double ev_parse_double(const char *s, size_t len);

/* ---- crypto ---- */

#define EV_SHA256_LEN 32

typedef struct ev_sha256 {
  uint32_t h[8];
  uint64_t total;
  unsigned char block[64];
  size_t used;
} ev_sha256;

void ev_sha256_init(ev_sha256 *s);
void ev_sha256_update(ev_sha256 *s, const void *data, size_t len);
void ev_sha256_final(ev_sha256 *s, unsigned char out[EV_SHA256_LEN]);
void ev_sha256_digest(const void *data, size_t len, unsigned char out[EV_SHA256_LEN]);

typedef struct ev_hmac {
  ev_sha256 inner;
  ev_sha256 outer;
} ev_hmac;

void ev_hmac_init(ev_hmac *h, const unsigned char *key, size_t key_len);
void ev_hmac_update(ev_hmac *h, const void *data, size_t len);
void ev_hmac_final(ev_hmac *h, unsigned char out[EV_SHA256_LEN]);
void ev_hmac_sha256(const unsigned char *key, size_t key_len, const void *data, size_t len,
                    unsigned char out[EV_SHA256_LEN]);
/* Constant-time comparison: the time depends on the lengths only. */
bool ev_ct_equal(const unsigned char *a, size_t a_len, const unsigned char *b, size_t b_len);
/* Strict standard base64 (RFC 4648 §4, padded, no whitespace). out must hold base64_max_decoded(len) bytes.
 * Returns false on any character outside the alphabet or bad padding. */
size_t ev_base64_max_decoded(size_t len);
bool ev_base64_decode(const char *in, size_t len, unsigned char *out, size_t *out_len);
void ev_base64_encode(const unsigned char *in, size_t len, ev_buf *out);
void ev_secure_zero(void *p, size_t len);

/* ---- client plumbing shared by the operations ---- */

struct emailval_response {
  const emailval_allocator *a;
  int status;
  void *body;
  bool body_set;
  emailval_header *headers; /* name and value strings allocated with ev_alloc */
  size_t header_count;
  size_t header_cap;
  bool failed;
  bool too_many_headers; /* a broken answer, reported as connection_error */
};

const char *ev_response_header(const struct emailval_response *res, const char *name);
void ev_response_clear(struct emailval_response *res);

struct emailval_client {
  const emailval_allocator *a;
  char *api_key;
  char *auth_header;
  char *base_url;
  double timeout;
  int max_retries;
  double max_retry_wait;
  const emailval_transport *transport;
  emailval_transport *owned_transport;
  emailval_hooks hooks;
  bool has_hooks;
  char user_agent[64];
  _Atomic uint64_t rng; /* jitter state: atomic, so a shared client needs no lock */
};

/* The clock of bulk wait deadlines: the hook when set, else a monotonic clock. */
double ev_wait_clock(const emailval_client *c);

/* One call: what to send. */
typedef struct ev_call {
  const char *method;
  ev_buf path; /* path and encoded query */
  const unsigned char *body;
  size_t body_len;
  bool has_body;
  const char *content_type;
  const char *accept;
  const char *range;
  const char *idempotency_key; /* bulk create only: one job per key, so the call may be sent again */
  bool transfer;
  int pass_status; /* a non-2xx status returned as an answer (download reads a 416's Content-Range) */
} ev_call;

void ev_call_init(ev_call *c, const emailval_allocator *a, const char *method, const char *path);
void ev_call_free(ev_call *c);
/* Appends "?k=v" or "&k=v" (percent-encoded); NULL values are skipped. */
void ev_call_query(ev_call *c, const char *key, const char *value);

/* An answer to a call: the whole body, or an open body (stream). */
typedef struct ev_answer {
  struct emailval_response res;
  ev_buf body;
  bool open;
  /* for an open body */
  emailval_client *client;
  double timeout;
  bool transfer;
  const emailval_cancel *cancel;
  bool eof;
  /* a failed read is sticky: later reads fail the same way */
  bool failed;
  const char *fail_code;
} ev_answer;

emailval_kind ev_send(emailval_client *c, ev_call *call, const emailval_call_options *opts, bool stream, ev_answer *ans,
                      emailval_error **err);
/* Reads the open body: n bytes (0 at the end) or an error in the family. */
emailval_kind ev_answer_read(ev_answer *ans, unsigned char *buf, size_t size, size_t *n, emailval_error **err);
void ev_answer_close(ev_answer *ans);
emailval_kind ev_error_from_answer(emailval_client *c, int status, const struct emailval_response *res,
                                   const unsigned char *body, size_t len, emailval_error **err);
emailval_kind ev_pause(emailval_client *c, double seconds, const emailval_cancel *cancel, emailval_error **err);
double ev_now(const emailval_client *c);
double ev_monotonic(void);
bool ev_parse_retry_after(const char *value, double now, int64_t *out);

/* Decoding answers into models (models.c). */
emailval_kind ev_decode_answer(emailval_client *c, ev_answer *ans, int which, void **out, emailval_error **err);
enum { EV_MODEL_RESULT, EV_MODEL_CREDITS, EV_MODEL_USAGE, EV_MODEL_STATUS, EV_MODEL_JOB };

/* JSON request bodies. */
/* The API's JSON answers are well under 1 MiB; the reader needs up to ~60x the text in memory, so 2 MiB bounds a call
 * at ~120 MiB even against a misbehaving server. */
#define EV_MAX_JSON_ANSWER ((size_t)2 << 20)
#define EV_MAX_ERROR_BODY ((size_t)1 << 20)
#define EV_MAX_RESULTS_BODY ((size_t)1 << 30)

/* The vocabulary (vocabulary.c). */
bool ev_is_api_error_code(const char *code);

/* Bulk download (bulk.c): a partial file the download may continue is a regular file with one name (no other hard
 * link) owned by euid; any other file at the partial file's name is replaced, never appended to. */
struct stat;
bool ev_part_continuable(const struct stat *st, unsigned long euid);

#if defined(EMAILVAL_WITH_CURL) && defined(EMAILVAL_TESTING)
/* Tests only (tests.mk and CMake's test library define EMAILVAL_TESTING; the library a user builds has no such
 * symbol): when set, the built-in transport reads the loaded libcurl's version number from here instead of
 * curl_version_info, so the run-time floor (src/curl_floor.h) is tested without an old libcurl installed. */
extern unsigned int (*ev_curl_version_for_tests)(void);
/* Whether the transport's one-time curl_global_init has run (the version is read only after it). */
bool ev_curl_initialized_for_tests(void);
#endif

#endif
