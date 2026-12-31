/*
 * email-validation.org C SDK, version 1.0.2. One header for the whole C API (C11; also includable from C++).
 *
 * Ownership, in one rule: every object or string the SDK hands you has exactly one free function, named after its
 * type (emailval_client_free, emailval_error_free, emailval_validation_result_free, ...; emailval_free for strings
 * and byte buffers). Every pointer inside a returned object (strings, arrays, JSON values) belongs to that object
 * and lives until you free it. Pointers you pass in are only borrowed for the duration of the call, except the
 * transport, allocator and cancel token, which must outlive the client or the call that uses them.
 *
 * Errors: every fallible function returns an emailval_kind (EMAILVAL_OK = 0 on success). When it fails and `err` is
 * not NULL, *err receives an emailval_error you free with emailval_error_free (it can be NULL only when even that
 * allocation failed: the return value is always reliable). Branch on the kind or on err->code, never on the message.
 *
 * Threads: a client is immutable after emailval_client_new and may be shared by threads (each call uses its own
 * connection of the built-in transport). Results, errors, streams and webhook events are plain objects: use each
 * from one thread at a time. The SDK has no global mutable state (apart from the libcurl transport's one-time
 * curl_global_init guard) and writes nothing to stdout or stderr. Callbacks you pass (on_progress, file_reader,
 * transports, hooks) must return normally: no C++ exception or longjmp may cross the SDK's frames.
 *
 * Docs: https://email-validation.org/docs/sdks/c/
 */
#ifndef EMAIL_VALIDATION_H
#define EMAIL_VALIDATION_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_WIN32) && defined(EMAILVAL_SHARED)
#if defined(EMAILVAL_BUILDING)
#define EMAILVAL_API __declspec(dllexport)
#else
#define EMAILVAL_API __declspec(dllimport)
#endif
#elif defined(__GNUC__) || defined(__clang__)
#define EMAILVAL_API __attribute__((visibility("default")))
#else
#define EMAILVAL_API
#endif

/* ---- version and constants ---- */

#define EMAILVAL_VERSION "1.0.2"
#define EMAILVAL_VERSION_MAJOR 1
#define EMAILVAL_VERSION_MINOR 0
#define EMAILVAL_VERSION_PATCH 2

/** The SDK version the library was built as (the same as EMAILVAL_VERSION for a matching header). */
EMAILVAL_API const char *emailval_version(void);

#define EMAILVAL_DEFAULT_BASE_URL "https://api.email-validation.org"
/** EU data residency: the same API, validated and stored in the EU. */
#define EMAILVAL_EU_BASE_URL "https://api-eu.email-validation.org"
/** Addresses <reason>@SANDBOX_DOMAIN are free and answer that reason. */
#define EMAILVAL_SANDBOX_DOMAIN "sandbox.email-validation.org"
/** Seconds. */
#define EMAILVAL_DEFAULT_WEBHOOK_TOLERANCE 300
#define EMAILVAL_DEFAULT_TIMEOUT 30.0
#define EMAILVAL_DEFAULT_MAX_RETRIES 2
#define EMAILVAL_DEFAULT_MAX_RETRY_WAIT 10.0

/* Statuses (STATUSES). A result's status is a plain string: a value added to the API later reaches you as is. */
#define EMAILVAL_STATUS_VALID "valid"
#define EMAILVAL_STATUS_INVALID "invalid"
#define EMAILVAL_STATUS_CATCH_ALL "catch_all"
#define EMAILVAL_STATUS_UNKNOWN "unknown"
#define EMAILVAL_STATUS_DISPOSABLE "disposable"

/* Reasons (REASONS), by status. */
#define EMAILVAL_REASON_ACCEPTED "accepted"
#define EMAILVAL_REASON_ALIAS "alias"
#define EMAILVAL_REASON_NORMALIZED "normalized"
#define EMAILVAL_REASON_LOW_ENGAGEMENT "low_engagement"
#define EMAILVAL_REASON_HIGH_ENGAGEMENT "high_engagement"
#define EMAILVAL_REASON_TRUSTED_CATCH_ALL "trusted_catch_all"
#define EMAILVAL_REASON_AI_AGENT "ai_agent"
#define EMAILVAL_REASON_ROLE_ACCOUNT "role_account"
#define EMAILVAL_REASON_ABUSE_LINKED "abuse_linked"
#define EMAILVAL_REASON_SUPPRESSED "suppressed"
#define EMAILVAL_REASON_TRAP_PATTERN "trap_pattern"
#define EMAILVAL_REASON_SPAMTRAP "spamtrap"
#define EMAILVAL_REASON_COMPLAINER "complainer"
#define EMAILVAL_REASON_NO_MAILBOX "no_mailbox"
#define EMAILVAL_REASON_NO_INBOUND_MAIL "no_inbound_mail"
#define EMAILVAL_REASON_INVALID_SYNTAX "invalid_syntax"
#define EMAILVAL_REASON_LIKELY_TYPO "likely_typo"
#define EMAILVAL_REASON_NO_DNS "no_dns"
#define EMAILVAL_REASON_MAILBOX_FULL "mailbox_full"
#define EMAILVAL_REASON_UNROUTABLE "unroutable"
#define EMAILVAL_REASON_UNSPECIFIED "unspecified"
#define EMAILVAL_REASON_CATCH_ALL "catch_all"
#define EMAILVAL_REASON_ROLE_CATCH_ALL "role_catch_all"
#define EMAILVAL_REASON_FORWARDING_DOMAIN "forwarding_domain"
#define EMAILVAL_REASON_DISPOSABLE "disposable"
#define EMAILVAL_REASON_SERVER_UNAVAILABLE "server_unavailable"
#define EMAILVAL_REASON_TEMPORARY_ERROR "temporary_error"
#define EMAILVAL_REASON_GREYLISTED "greylisted"
#define EMAILVAL_REASON_ANTI_SPAM_BLOCK "anti_spam_block"
#define EMAILVAL_REASON_TIMEOUT "timeout"
#define EMAILVAL_REASON_INTERNAL_ERROR "internal_error"

/* Actions (ACTIONS). */
#define EMAILVAL_ACTION_SEND "send"
#define EMAILVAL_ACTION_SEND_WITH_CAUTION "send_with_caution"
#define EMAILVAL_ACTION_REMOVE "remove"
#define EMAILVAL_ACTION_RETRY_LATER "retry_later"

/* Bulk job statuses (BULK_JOB_STATUSES); the last four are terminal. */
#define EMAILVAL_JOB_ANALYZING "analyzing"
#define EMAILVAL_JOB_READY "ready"
#define EMAILVAL_JOB_QUEUED "queued"
#define EMAILVAL_JOB_RUNNING "running"
#define EMAILVAL_JOB_CANCELLING "cancelling"
#define EMAILVAL_JOB_FINALIZING "finalizing"
#define EMAILVAL_JOB_COMPLETED "completed"
#define EMAILVAL_JOB_FAILED "failed"
#define EMAILVAL_JOB_CANCELLED "cancelled"
#define EMAILVAL_JOB_EXPIRED "expired"

/* Error codes: the API's (ERROR_CODES) and the client's own. */
#define EMAILVAL_CODE_INVALID_REQUEST "invalid_request"
#define EMAILVAL_CODE_UNAUTHORIZED "unauthorized"
#define EMAILVAL_CODE_INSUFFICIENT_CREDITS "insufficient_credits"
#define EMAILVAL_CODE_FORBIDDEN "forbidden"
#define EMAILVAL_CODE_FORBIDDEN_ORIGIN "forbidden_origin"
#define EMAILVAL_CODE_NOT_FOUND "not_found"
#define EMAILVAL_CODE_CONFLICT "conflict"
#define EMAILVAL_CODE_LENGTH_REQUIRED "length_required"
#define EMAILVAL_CODE_PAYLOAD_TOO_LARGE "payload_too_large"
#define EMAILVAL_CODE_RATE_LIMITED "rate_limited"
#define EMAILVAL_CODE_ABUSE_THROTTLED "abuse_throttled"
#define EMAILVAL_CODE_KEY_DAILY_CAP "key_daily_cap"
#define EMAILVAL_CODE_INTERNAL_ERROR "internal_error"
#define EMAILVAL_CODE_SERVICE_UNAVAILABLE "service_unavailable"
#define EMAILVAL_CODE_UPSTREAM_CAPACITY "upstream_capacity"
#define EMAILVAL_CODE_CONNECTION_ERROR "connection_error"
#define EMAILVAL_CODE_TIMEOUT "timeout"
#define EMAILVAL_CODE_UNEXPECTED_RESPONSE "unexpected_response"
#define EMAILVAL_CODE_ABORTED "aborted"
/* Codes of errors outside the API family. */
#define EMAILVAL_CODE_INVALID_ARGUMENT "invalid_argument"
#define EMAILVAL_CODE_OUT_OF_MEMORY "out_of_memory"
#define EMAILVAL_CODE_WEBHOOK_VERIFICATION "webhook_verification"

/* Webhook event types (WEBHOOK_EVENTS). */
#define EMAILVAL_EVENT_BULK_COMPLETED "bulk.completed"
#define EMAILVAL_EVENT_BULK_FAILED "bulk.failed"
#define EMAILVAL_EVENT_CREDITS_LOW "credits.low"
#define EMAILVAL_EVENT_CREDITS_EXPIRING "credits.expiring"
#define EMAILVAL_EVENT_WEBHOOK_TEST "webhook.test"

/* Option values. */
#define EMAILVAL_FILTER_ALL "all"
#define EMAILVAL_COLUMNS_ORIGINAL "original"
#define EMAILVAL_COLUMNS_EMAIL_ONLY "email_only"
#define EMAILVAL_GROUP_BY_DAY "day"
#define EMAILVAL_GROUP_BY_KEY "key"
#define EMAILVAL_CONTENT_TYPE_CSV "text/csv"
#define EMAILVAL_CONTENT_TYPE_TEXT "text/plain"

/** A read-only list of strings owned by the library (static storage). */
typedef struct emailval_string_list {
  const char *const *items;
  size_t count;
} emailval_string_list;

EMAILVAL_API emailval_string_list emailval_statuses(void);
EMAILVAL_API emailval_string_list emailval_reasons(void);
/** The reasons of one status, in the API's order (an empty list for an unknown status). */
EMAILVAL_API emailval_string_list emailval_reasons_for_status(const char *status);
EMAILVAL_API emailval_string_list emailval_actions(void);
EMAILVAL_API emailval_string_list emailval_smtp_providers(void);
EMAILVAL_API emailval_string_list emailval_bulk_job_statuses(void);
EMAILVAL_API emailval_string_list emailval_terminal_bulk_job_statuses(void);
EMAILVAL_API emailval_string_list emailval_webhook_events(void);
EMAILVAL_API emailval_string_list emailval_client_error_codes(void);

/** One API error code: its HTTP status, error kind name and whether the SDK retries it by itself. */
typedef struct emailval_error_code_info {
  const char *code;
  int http_status;
  const char *kind;
  bool auto_retry;
} emailval_error_code_info;

/** The API's error codes in the API's order; *count receives their number. */
EMAILVAL_API const emailval_error_code_info *emailval_error_codes(size_t *count);

EMAILVAL_API bool emailval_is_status(const char *value);
EMAILVAL_API bool emailval_is_reason(const char *value);
EMAILVAL_API bool emailval_is_terminal_job_status(const char *value);
/** The status a reason belongs to, or NULL for a reason this SDK does not know. */
EMAILVAL_API const char *emailval_reason_status(const char *reason);
/** The fixed action of a reason, or NULL for a reason this SDK does not know. */
EMAILVAL_API const char *emailval_reason_action(const char *reason);
/**
 * Writes "<reason>@sandbox.email-validation.org" into buf (always NUL-terminated when size > 0) and returns the
 * length of the full address, like snprintf: a result >= size means buf was too small.
 */
EMAILVAL_API size_t emailval_sandbox_address(const char *reason, char *buf, size_t size);

/* ---- memory ---- */

/**
 * An allocator for everything the SDK allocates (optional; the default is malloc and free). alloc must return memory
 * aligned like malloc's (for max_align_t). Both functions must be thread-safe when the client is shared. The
 * allocator must outlive every object allocated with it. Strings from the *_to_json functions use malloc and free.
 */
typedef struct emailval_allocator {
  void *(*alloc)(void *ctx, size_t size);
  void (*free)(void *ctx, void *ptr);
  void *ctx;
} emailval_allocator;

/** Frees a string or byte buffer the SDK returned (to_json output, results bodies, signatures). NULL is ignored. */
EMAILVAL_API void emailval_free(void *ptr);

/* ---- errors ---- */

typedef enum emailval_kind {
  EMAILVAL_OK = 0,
  /** A bad argument or option, refused before any request (not an API error). */
  EMAILVAL_ERR_ARGUMENT = 1,
  /** An allocation failed. */
  EMAILVAL_ERR_NO_MEMORY = 2,
  /** A webhook delivery failed verification (not in the API error family). */
  EMAILVAL_ERR_WEBHOOK_VERIFICATION = 3,
  /* The API error family: */
  /** Base kind, used directly for a 2xx answer that is not JSON (code unexpected_response). */
  EMAILVAL_ERR_EMAIL_VALIDATION = 10,
  /** 400, 411, 413, any other 4xx without its own kind, a malformed job id (status 0), a refused range. */
  EMAILVAL_ERR_INVALID_REQUEST = 11,
  EMAILVAL_ERR_AUTHENTICATION = 12,       /* 401 */
  EMAILVAL_ERR_INSUFFICIENT_CREDITS = 13, /* 402, nothing charged */
  EMAILVAL_ERR_PERMISSION_DENIED = 14,    /* 403 */
  EMAILVAL_ERR_NOT_FOUND = 15,            /* 404 */
  EMAILVAL_ERR_CONFLICT = 16,             /* 409 */
  EMAILVAL_ERR_RATE_LIMIT = 17,           /* 429 */
  EMAILVAL_ERR_SERVICE_UNAVAILABLE = 18,  /* 503 */
  /** 500, any other status >= 500, and any other non-2xx status (a 3xx redirect is never followed). */
  EMAILVAL_ERR_SERVER = 19,
  /** No HTTP answer: connection_error, timeout, aborted (cancelled), or a bulk wait deadline (timeout). */
  EMAILVAL_ERR_CONNECTION = 20
} emailval_kind;

/**
 * An error. Every string is owned by the error. The message is for people and may change; branch on kind or code.
 * No field ever holds the API key, a request body or a checked address.
 */
typedef struct emailval_error {
  emailval_kind kind;
  /** The HTTP status, or 0 when no answer arrived or the call was refused before sending. */
  int status;
  /** An API error code, a client code (connection_error, timeout, unexpected_response, aborted) or, outside the
   * family, invalid_argument, out_of_memory or webhook_verification. Never NULL. */
  const char *code;
  /** Never NULL. */
  const char *message;
  /** The envelope's request id, else the X-Request-Id header, else NULL. */
  const char *request_id;
  /** Whole seconds from Retry-After, when the answer had a valid one. */
  bool has_retry_after;
  int64_t retry_after;
} emailval_error;

EMAILVAL_API void emailval_error_free(emailval_error *err);
/** The canonical kind name: "RateLimitError", "ConnectionError", ..., "ArgumentError", "OutOfMemoryError". */
EMAILVAL_API const char *emailval_kind_name(emailval_kind kind);
/** True for the API error family (EMAILVAL_ERR_EMAIL_VALIDATION to EMAILVAL_ERR_CONNECTION). */
EMAILVAL_API bool emailval_kind_is_api_error(emailval_kind kind);
/**
 * Writes "<Kind> (status <n>, code <code>, request id <id>): <message>" into buf, like snprintf (returns the full
 * length). It never contains the key, a body or an address.
 */
EMAILVAL_API size_t emailval_error_describe(const emailval_error *err, char *buf, size_t size);

/* ---- cancellation ---- */

/**
 * A cancel token. emailval_cancel_request may be called from any thread (or a signal handler): a call that uses the
 * token stops at once (during a request, a retry or poll wait, or a stream read) with EMAILVAL_ERR_CONNECTION, code
 * aborted, and is never retried. A token stays cancelled.
 */
typedef struct emailval_cancel emailval_cancel;

/** Returns NULL when out of memory. */
EMAILVAL_API emailval_cancel *emailval_cancel_new(void);
EMAILVAL_API void emailval_cancel_request(emailval_cancel *cancel);
EMAILVAL_API bool emailval_cancel_requested(const emailval_cancel *cancel);
EMAILVAL_API void emailval_cancel_free(emailval_cancel *cancel);

/* ---- transport (bring your own HTTP client) ---- */

/** A header: name and value, NUL-terminated. */
typedef struct emailval_header {
  const char *name;
  const char *value;
} emailval_header;

/** One HTTP attempt the client asks a transport to send. Never log it: its headers hold the API key. */
typedef struct emailval_request {
  const char *method;
  /** Absolute: base URL, path and percent-encoded query. */
  const char *url;
  /** Authorization, Accept, User-Agent and, with a body, Content-Type (and Range for parts). */
  const emailval_header *headers;
  size_t header_count;
  /** NULL when the request has no body (then send no Content-Type). The same bytes on every retry. */
  const unsigned char *body;
  size_t body_len;
  /** Seconds. transfer false: a deadline on the whole attempt (connect, send, the full answer, all reads).
   * transfer true: an idle timeout (no byte sent or received for that long, while connecting, uploading, waiting
   * for the answer and during each read; no timer between reads). */
  double timeout;
  bool transfer;
  /** Extra seconds of idle bound while an upload is sent and its answer awaited (the send buffer drains). */
  double drain;
  /** The caller's cancel token, or NULL. */
  const emailval_cancel *cancel;
} emailval_request;

/** Writes "<METHOD> <url> (headers and body hidden)" into buf, like snprintf. */
EMAILVAL_API size_t emailval_request_describe(const emailval_request *req, char *buf, size_t size);

/** The answer a transport fills in during send. */
typedef struct emailval_response emailval_response;

/** Copies one response header (call once per header line). Returns 0, or -1 when out of memory. */
EMAILVAL_API int emailval_response_add_header(emailval_response *res, const char *name, size_t name_len,
                                              const char *value, size_t value_len);
EMAILVAL_API void emailval_response_set_status(emailval_response *res, int status);
/** The transport's handle for the body, passed back to read and close (NULL: the answer has no body). */
EMAILVAL_API void emailval_response_set_body(emailval_response *res, void *body);

typedef enum emailval_transport_result {
  EMAILVAL_TRANSPORT_OK = 0,
  EMAILVAL_TRANSPORT_CONNECTION = -1,
  EMAILVAL_TRANSPORT_TIMEOUT = -2,
  EMAILVAL_TRANSPORT_ABORTED = -3,
  EMAILVAL_TRANSPORT_NO_MEMORY = -4
} emailval_transport_result;

/**
 * A transport sends one attempt; the client builds the request, applies retries and maps errors. Duties (the
 * README's "Bring your own HTTP client"): never follow redirects (return the 3xx); send the body with
 * Content-Length (never chunked); send every non-GET request on a fresh connection that is never reused and never
 * resend anything by itself; close a connection whose answer was not read to the end; honour timeout, transfer,
 * drain and cancel (C cannot interrupt a blocked function call, so a transport that blocks past them blocks the
 * call). Functions may be called from several threads at once when the client is shared.
 */
typedef struct emailval_transport {
  void *ctx;
  /** Sends the request and waits for the response head: on an answer it sets the status, headers and body handle
   * and returns EMAILVAL_TRANSPORT_OK (any status); otherwise a negative emailval_transport_result. */
  int (*send)(void *ctx, const emailval_request *req, emailval_response *res);
  /** Reads up to size body bytes: returns how many (> 0), 0 at the end of the body, or a negative
   * emailval_transport_result. */
  ptrdiff_t (*read)(void *ctx, void *body, unsigned char *buf, size_t size);
  /** Releases the body (also before its end). Called exactly once for every body set by send. */
  void (*close)(void *ctx, void *body);
  /** Releases the transport; called by emailval_client_free only when the client owns it. May be NULL. */
  void (*destroy)(void *ctx);
} emailval_transport;

/** True when this build includes the built-in libcurl transport. */
EMAILVAL_API bool emailval_has_curl_transport(void);
/**
 * Creates the built-in libcurl transport (only in builds with it; otherwise EMAILVAL_ERR_ARGUMENT). Free it with
 * emailval_transport_free, after every client that uses it. A client created without a transport makes its own.
 * Also EMAILVAL_ERR_ARGUMENT, with a message naming both versions, when the libcurl loaded at run time is older than
 * 8.24.0: older releases have known vulnerabilities. In a build made with CURL_VENDOR_PATCHED=1 (for a vendor-patched
 * libcurl) the run-time floor is instead the oldest libcurl the build can use: 7.85.0 when it was built on libcurl
 * 7.85.0 or later, else 7.66.0.
 */
EMAILVAL_API emailval_kind emailval_curl_transport_new(const emailval_allocator *allocator, emailval_transport **out,
                                                       emailval_error **err);
/** Destroys a transport created by emailval_curl_transport_new. */
EMAILVAL_API void emailval_transport_free(emailval_transport *transport);

/* ---- client ---- */

typedef struct emailval_client emailval_client;

/** Hooks for tests: a sleep that records waits and a fixed clock. Leave NULL in production. */
typedef struct emailval_hooks {
  /** Waits seconds; returns 0, or nonzero when the cancel token (may be NULL) was triggered during the wait. */
  int (*sleep)(void *ctx, double seconds, const emailval_cancel *cancel);
  /** Seconds since the Unix epoch; used for Retry-After dates and the bulk wait deadline. */
  double (*now)(void *ctx);
  void *ctx;
} emailval_hooks;

typedef struct emailval_client_options {
  /** NULL = EMAILVAL_DEFAULT_BASE_URL. Must be https://, or http:// only to localhost, 127.0.0.1 or [::1]
   * (local testing), and must name a host. Trailing slashes are removed. EMAILVAL_EU_BASE_URL for EU data residency. */
  const char *base_url;
  /** Seconds per attempt, > 0 (default 30): the whole attempt for JSON calls, an idle timeout for transfers. */
  double timeout;
  /** Retries after the first attempt (default 2; negative means 0). */
  int max_retries;
  /** The longest single wait before a retry, seconds (default 10; negative means 0). */
  double max_retry_wait;
  /** NULL = the built-in libcurl transport (when the library was built with it). Borrowed: it must outlive the
   * client. */
  const emailval_transport *transport;
  /** NULL = malloc and free. */
  const emailval_allocator *allocator;
  /** NULL = real sleep and clock. */
  const emailval_hooks *hooks;
} emailval_client_options;

/** Sets the defaults (timeout 30 s, max_retries 2, max_retry_wait 10 s, everything else NULL). */
EMAILVAL_API void emailval_client_options_init(emailval_client_options *options);

/**
 * Creates a client. api_key is your secret key (ev_live_...): keep it on the server. options may be NULL
 * (defaults). An empty key, a key with anything but visible ASCII, a base URL that is not https (or loopback http) or a
 * timeout that is not a positive finite number is EMAILVAL_ERR_ARGUMENT.
 */
EMAILVAL_API emailval_kind emailval_client_new(const char *api_key, const emailval_client_options *options,
                                               emailval_client **out, emailval_error **err);
/** Frees the client (and the transport it created itself; never one you passed). NULL is ignored. */
EMAILVAL_API void emailval_client_free(emailval_client *client);
/** Writes the client's description (base URL, key redacted) into buf, like snprintf. */
EMAILVAL_API size_t emailval_client_describe(const emailval_client *client, char *buf, size_t size);

/** Per-call options, accepted by every operation (NULL = none). */
typedef struct emailval_call_options {
  /** Seconds; replaces the client timeout for this call's attempts (0 = the client's; negative or not finite is
   * EMAILVAL_ERR_ARGUMENT). Its expiry is EMAILVAL_ERR_CONNECTION with code timeout. */
  double request_timeout;
  /** A cancel token, or NULL. */
  const emailval_cancel *cancel;
} emailval_call_options;

/** An optional yes/no: zero-initialised means "not sent" (the server default). */
typedef enum emailval_flag { EMAILVAL_UNSET = 0, EMAILVAL_FALSE = 1, EMAILVAL_TRUE = 2 } emailval_flag;

/** A JSON value that may be null. */
typedef struct emailval_nullable_bool {
  bool has_value;
  bool value;
} emailval_nullable_bool;

typedef struct emailval_nullable_int {
  bool has_value;
  int64_t value;
} emailval_nullable_int;

/** Counts by status. Keeps every key received, a status added later included. */
typedef struct emailval_count {
  const char *status;
  int64_t count;
} emailval_count;

typedef struct emailval_counts {
  const emailval_count *items;
  size_t count;
} emailval_counts;

/** The count of one status; false when the key was not in the answer. */
EMAILVAL_API bool emailval_counts_get(const emailval_counts *counts, const char *status, int64_t *out);

/* ---- JSON values (webhook event data; read-only) ---- */

typedef struct emailval_json emailval_json;

typedef enum emailval_json_type {
  EMAILVAL_JSON_NULL = 0,
  EMAILVAL_JSON_BOOL,
  EMAILVAL_JSON_NUMBER,
  EMAILVAL_JSON_STRING,
  EMAILVAL_JSON_ARRAY,
  EMAILVAL_JSON_OBJECT
} emailval_json_type;

/** NULL counts as JSON null. */
EMAILVAL_API emailval_json_type emailval_json_type_of(const emailval_json *value);
/** A member of an object (the last one of that name), or NULL. */
EMAILVAL_API const emailval_json *emailval_json_get(const emailval_json *object, const char *key);
/** The number of items of an array or members of an object (0 otherwise). */
EMAILVAL_API size_t emailval_json_size(const emailval_json *value);
/** An array item or an object member's value, or NULL past the end. */
EMAILVAL_API const emailval_json *emailval_json_at(const emailval_json *value, size_t index);
/** An object member's name, or NULL. */
EMAILVAL_API const char *emailval_json_key_at(const emailval_json *object, size_t index);
/** A string's UTF-8 bytes (NUL-terminated; len may be NULL; a string can hold \u0000), or NULL. */
EMAILVAL_API const char *emailval_json_string(const emailval_json *value, size_t *len);
/** An integer number that fits in int64. */
EMAILVAL_API bool emailval_json_int(const emailval_json *value, int64_t *out);
/** A number as a double (close to, not always exactly, the nearest double). */
EMAILVAL_API bool emailval_json_double(const emailval_json *value, double *out);
EMAILVAL_API bool emailval_json_bool(const emailval_json *value, bool *out);

/* ---- models ---- */

/** POST /v1/validate. Field order is the API's. Nullable strings are NULL for JSON null. */
typedef struct emailval_validation_result {
  const char *email;
  const char *status;
  const char *reason;
  const char *action;
  const char *account;
  const char *domain;
  const char *did_you_mean;
  emailval_nullable_bool free_email;
  emailval_nullable_bool role_account;
  emailval_nullable_bool disposable;
  emailval_nullable_bool catch_all_domain;
  emailval_nullable_bool mx_found;
  const char *mx_record;
  const char *smtp_provider;
  emailval_nullable_int domain_age_days;
  /** When this result was produced (a reused result can come from a check up to 12 months old). */
  const char *processed_at;
  /** 0 or 1. */
  int64_t credits_used;
  const char *request_id;
} emailval_validation_result;

typedef struct emailval_credit_lot {
  int64_t remaining;
  const char *expires_at;
} emailval_credit_lot;

/** GET /v1/credits. */
typedef struct emailval_credits {
  int64_t balance;
  int64_t debt;
  int64_t pending;
  /** Soonest-expiring first. */
  const emailval_credit_lot *lots;
  size_t lot_count;
} emailval_credits;

typedef struct emailval_usage_day {
  const char *date;
  int64_t credits_used;
  emailval_counts by_status;
} emailval_usage_day;

typedef struct emailval_usage_key {
  const char *key_id;
  /** NULL for a deleted key. */
  const char *name;
  const char *last4;
  int64_t credits_used;
} emailval_usage_key;

/** GET /v1/usage: items are in days when group_by is "day", in keys when it is "key". */
typedef struct emailval_usage {
  const char *from;
  const char *to;
  const char *group_by;
  int64_t total_credits_used;
  emailval_counts total_by_status;
  const emailval_usage_day *days;
  size_t day_count;
  const emailval_usage_key *keys;
  size_t key_count;
} emailval_usage;

/** GET /v1/status. Component states: operational, degraded, outage. */
typedef struct emailval_service_status {
  const char *status;
  const char *website;
  const char *api;
  const char *bulk;
  const char *sign_in;
  const char *payments;
  const char *support;
  const char *updated_at;
} emailval_service_status;

/** A bulk job. Field order is the API's. */
typedef struct emailval_bulk_job {
  const char *id;
  const char *status;
  const char *filename;
  emailval_nullable_int total_rows;
  emailval_nullable_int unique_emails;
  emailval_nullable_int duplicates;
  emailval_nullable_int syntax_invalid;
  emailval_nullable_int local_answered;
  int64_t processed;
  int64_t credits_reserved;
  int64_t credits_charged;
  emailval_counts counts;
  /** Why a job failed or waits in ready, or NULL. */
  const char *error_code;
  const char *webhook_endpoint_id;
  const char *created_at;
  const char *started_at;
  const char *finished_at;
  const char *expires_at;
} emailval_bulk_job;

/** True for completed, failed, cancelled and expired. */
EMAILVAL_API bool emailval_bulk_job_is_terminal(const emailval_bulk_job *job);

/** A verified webhook delivery: any JSON object. type and timestamp are NULL when absent or not strings. */
typedef struct emailval_webhook_event {
  const char *type;
  const char *timestamp;
  /** The event's data member (NULL when absent). */
  const emailval_json *data;
  /** The whole body. */
  const emailval_json *body;
} emailval_webhook_event;

EMAILVAL_API void emailval_validation_result_free(emailval_validation_result *result);
EMAILVAL_API void emailval_credits_free(emailval_credits *credits);
EMAILVAL_API void emailval_usage_free(emailval_usage *usage);
EMAILVAL_API void emailval_service_status_free(emailval_service_status *status);
EMAILVAL_API void emailval_bulk_job_free(emailval_bulk_job *job);
EMAILVAL_API void emailval_webhook_event_free(emailval_webhook_event *event);

/* Decoding from JSON (e.g. a stored result) and encoding back with the API's names (null kept). Unknown fields are
 * ignored and unknown enum values kept as is. allocator may be NULL. The *_to_json strings are freed with
 * emailval_free. */
EMAILVAL_API emailval_kind emailval_validation_result_from_json(const char *json, size_t len,
                                                                const emailval_allocator *allocator,
                                                                emailval_validation_result **out, emailval_error **err);
EMAILVAL_API emailval_kind emailval_credits_from_json(const char *json, size_t len, const emailval_allocator *allocator,
                                                      emailval_credits **out, emailval_error **err);
EMAILVAL_API emailval_kind emailval_usage_from_json(const char *json, size_t len, const emailval_allocator *allocator,
                                                    emailval_usage **out, emailval_error **err);
EMAILVAL_API emailval_kind emailval_service_status_from_json(const char *json, size_t len,
                                                             const emailval_allocator *allocator,
                                                             emailval_service_status **out, emailval_error **err);
EMAILVAL_API emailval_kind emailval_bulk_job_from_json(const char *json, size_t len,
                                                       const emailval_allocator *allocator, emailval_bulk_job **out,
                                                       emailval_error **err);
EMAILVAL_API emailval_kind emailval_validation_result_to_json(const emailval_validation_result *result, char **out);
EMAILVAL_API emailval_kind emailval_credits_to_json(const emailval_credits *credits, char **out);
EMAILVAL_API emailval_kind emailval_usage_to_json(const emailval_usage *usage, char **out);
EMAILVAL_API emailval_kind emailval_service_status_to_json(const emailval_service_status *status, char **out);
EMAILVAL_API emailval_kind emailval_bulk_job_to_json(const emailval_bulk_job *job, char **out);
EMAILVAL_API emailval_kind emailval_webhook_event_to_json(const emailval_webhook_event *event, char **out);

/* ---- single address, account ---- */

typedef struct emailval_validate_options {
  /** The IP address the person used when they gave you the address (NULL = not sent). */
  const char *ip_address;
  /** Seconds the service may spend, 5-15 (0 = server default, 10). Keep the client timeout a few seconds above. */
  int timeout;
  /** EMAILVAL_TRUE checks again even when the address was checked in the last 12 months. */
  emailval_flag fresh;
} emailval_validate_options;

/**
 * Checks one address (always a POST; the address is sent as is in the body). 1 credit unless the result is unknown
 * or answered locally; sandbox addresses are free. options and call may be NULL.
 */
EMAILVAL_API emailval_kind emailval_validate(emailval_client *client, const char *email,
                                             const emailval_validate_options *options,
                                             const emailval_call_options *call, emailval_validation_result **out,
                                             emailval_error **err);

EMAILVAL_API emailval_kind emailval_credits_get(emailval_client *client, const emailval_call_options *call,
                                                emailval_credits **out, emailval_error **err);

typedef struct emailval_usage_options {
  /** YYYY-MM-DD (UTC); NULL = not sent. */
  const char *from;
  const char *to;
  /** EMAILVAL_GROUP_BY_DAY (server default) or EMAILVAL_GROUP_BY_KEY. */
  const char *group_by;
} emailval_usage_options;

EMAILVAL_API emailval_kind emailval_usage_get(emailval_client *client, const emailval_usage_options *options,
                                              const emailval_call_options *call, emailval_usage **out,
                                              emailval_error **err);

/** The public service status (no credits). */
EMAILVAL_API emailval_kind emailval_status_get(emailval_client *client, const emailval_call_options *call,
                                               emailval_service_status **out, emailval_error **err);

/* ---- bulk jobs ---- */

/** A readable stream for bulk_create: returns bytes read (> 0), 0 at the end, or a negative value on failure. */
typedef ptrdiff_t (*emailval_read_fn)(void *ctx, unsigned char *buf, size_t size);

/** Exactly one of emails, file, file_path or file_reader. */
typedef struct emailval_bulk_create_params {
  /** A list of addresses, sent as JSON (up to 100,000). Non-NULL means given (email_count may be 0). */
  const char *const *emails;
  size_t email_count;
  /** A CSV file or one address per line, as bytes (borrowed: sent from your buffer, never copied). */
  const unsigned char *file;
  size_t file_len;
  /** A path to such a file: read into memory once, before sending. */
  const char *file_path;
  /** A stream of such a file: read to the end once, before sending. */
  emailval_read_fn file_reader;
  void *file_reader_ctx;
  /** EMAILVAL_CONTENT_TYPE_CSV (NULL, the default) or EMAILVAL_CONTENT_TYPE_TEXT. */
  const char *content_type;
  /** The 1-based index of the address column (0 = detect), or column_name (NULL = detect); not both. */
  int column_index;
  const char *column_name;
  emailval_flag has_header;
  /** EMAILVAL_FALSE keeps the job in ready after analysis until emailval_bulk_start. */
  emailval_flag start;
  /** A registered webhook endpoint notified when the job ends (NULL = none). */
  const char *webhook_endpoint_id;
  /** Your own Idempotency-Key for this list, 1 to 255 visible ASCII characters without spaces: use the same key for the
   * same list, such as the SHA-256 of the file, and a second run of your program gets the first job instead of a second
   * one. NULL = a new random key, which protects only this call's own retries. */
  const char *idempotency_key;
} emailval_bulk_create_params;

/** Creates a job (status analyzing). A file upload's timeout is an idle timeout. It sends an Idempotency-Key, the same
 * on every attempt of the call, so a list sent again after a lost answer makes no second job. */
EMAILVAL_API emailval_kind emailval_bulk_create(emailval_client *client, const emailval_bulk_create_params *params,
                                                const emailval_call_options *call, emailval_bulk_job **out,
                                                emailval_error **err);
/** A malformed job id fails before any request (EMAILVAL_ERR_INVALID_REQUEST, status 0). */
EMAILVAL_API emailval_kind emailval_bulk_get(emailval_client *client, const char *job_id,
                                             const emailval_call_options *call, emailval_bulk_job **out,
                                             emailval_error **err);
/** Starts a job in ready; credits are held now. */
EMAILVAL_API emailval_kind emailval_bulk_start(emailval_client *client, const char *job_id,
                                               const emailval_call_options *call, emailval_bulk_job **out,
                                               emailval_error **err);
/** Cancels a job; unused credits are returned. */
EMAILVAL_API emailval_kind emailval_bulk_cancel(emailval_client *client, const char *job_id,
                                                const emailval_call_options *call, emailval_bulk_job **out,
                                                emailval_error **err);

typedef struct emailval_wait_options {
  /** Seconds between polls (0 = 5; at least 1). */
  double interval;
  /** Give up after this many seconds with EMAILVAL_ERR_CONNECTION, code timeout (0 = no limit). */
  double timeout;
  /** Called with every polled job (borrowed for the callback only). Return 0 to go on; nonzero stops the wait with
   * EMAILVAL_ERR_CONNECTION, code aborted. It must not throw a C++ exception or longjmp out (the wrapper catches). */
  int (*on_progress)(void *ctx, const emailval_bulk_job *job);
  void *ctx;
} emailval_wait_options;

/**
 * Polls a job until it is completed, failed, cancelled or expired, or ready with an error_code (it could not
 * start). A job created with start false waits in ready until emailval_bulk_start: call start before wait.
 */
EMAILVAL_API emailval_kind emailval_bulk_wait(emailval_client *client, const char *job_id,
                                              const emailval_wait_options *options, const emailval_call_options *call,
                                              emailval_bulk_job **out, emailval_error **err);

typedef struct emailval_results_options {
  /** The rows: EMAILVAL_FILTER_ALL or one status (NULL = server default, all) ... */
  const char *filter;
  /** ... or a non-empty list of statuses (non-NULL means given), joined with commas. Not both. */
  const char *const *filters;
  size_t filter_count;
  /** EMAILVAL_COLUMNS_ORIGINAL (server default) or EMAILVAL_COLUMNS_EMAIL_ONLY. */
  const char *columns;
  /** Neutralises spreadsheet formulas in your cells (server default true). */
  emailval_flag escape_formulas;
  /** A byte range, e.g. "bytes=0-1048575": the answer must be 206, else EMAILVAL_ERR_INVALID_REQUEST. */
  const char *range;
} emailval_results_options;

/** Downloads the whole results CSV (UTF-8 bytes, unchanged; *out is NUL-terminated too, free with emailval_free). */
EMAILVAL_API emailval_kind emailval_bulk_results(emailval_client *client, const char *job_id,
                                                 const emailval_results_options *options,
                                                 const emailval_call_options *call, unsigned char **out,
                                                 size_t *out_len, emailval_error **err);

/** A results download read piece by piece. The client must outlive it. */
typedef struct emailval_results_stream emailval_results_stream;

/** Opens the results CSV as a stream (each read waits at most the timeout for data; no timer between reads). The
 * call's cancel token is read on every later read: it must outlive the stream. */
EMAILVAL_API emailval_kind emailval_bulk_results_open(emailval_client *client, const char *job_id,
                                                      const emailval_results_options *options,
                                                      const emailval_call_options *call, emailval_results_stream **out,
                                                      emailval_error **err);
/** Reads up to size bytes; *nread 0 means the end. Failures are in the API error family. */
EMAILVAL_API emailval_kind emailval_results_stream_read(emailval_results_stream *stream, unsigned char *buf,
                                                        size_t size, size_t *nread, emailval_error **err);
/** Closes the stream (before its end too). NULL is ignored. */
EMAILVAL_API void emailval_results_stream_close(emailval_results_stream *stream);

typedef struct emailval_download_options {
  /** As in emailval_results_options. */
  const char *filter;
  const char *const *filters;
  size_t filter_count;
  const char *columns;
  emailval_flag escape_formulas;
  /** Unset or EMAILVAL_TRUE continues this job's own partial file (<path>.<job id>.<shape>.part), never the file at
   * path; EMAILVAL_FALSE downloads again from the start. */
  emailval_flag resume;
} emailval_download_options;

/**
 * Streams the results CSV into the partial file <path>.<job id>.<shape>.part beside path (the shape is the filter,
 * columns and escaping: results.csv.job_....all-original-escaped.part for the defaults), moves it onto path once
 * complete and stores its size in *size_out. A file already at path is replaced only then, is never read or appended
 * to, and is left as it was when the call fails, so one path can be reused across jobs; it keeps its permission bits.
 * A symbolic link at path is followed (its target is replaced and the partial file sits beside the target). Run one
 * download per destination at a time.
 *
 * When this job's partial file of the same shape has bytes and resume is not EMAILVAL_FALSE, only the rest is asked
 * for (Range: bytes=<size>-) and appended; a partial file that is already complete is moved after one request. Only
 * filter all (or valid, invalid or unknown alone with escape_formulas EMAILVAL_FALSE) with columns original can be
 * resumed: other shapes always download from the start, and delete their partial file when the call fails. A failure part-way keeps the
 * partial file: call again to resume. A second call after success downloads the file again. A 206 answer that does
 * not continue the partial file is EMAILVAL_ERR_EMAIL_VALIDATION with code unexpected_response (the partial file is
 * untouched: call again with resume EMAILVAL_FALSE to start over). A file that cannot be opened, written or moved, or
 * a link at path that does not resolve, is EMAILVAL_ERR_INVALID_REQUEST with status 0; a directory, FIFO or device at
 * path is EMAILVAL_ERR_ARGUMENT, before any request.
 */
EMAILVAL_API emailval_kind emailval_bulk_download(emailval_client *client, const char *job_id, const char *path,
                                                  const emailval_download_options *options,
                                                  const emailval_call_options *call, int64_t *size_out,
                                                  emailval_error **err);

/* ---- webhooks ---- */

typedef struct emailval_webhook_options {
  /** Seconds (0 = EMAILVAL_DEFAULT_WEBHOOK_TOLERANCE). */
  double tolerance;
  /** Replaces the current time (seconds since the epoch) when has_now is true (tests). */
  bool has_now;
  int64_t now;
  /** NULL = malloc and free. */
  const emailval_allocator *allocator;
} emailval_webhook_options;

/**
 * Verifies a delivery (Standard Webhooks) and returns the event. payload is the raw request body; headers are
 * name/value pairs (names in any case; repeated names are joined with a space). Failures are
 * EMAILVAL_ERR_WEBHOOK_VERIFICATION with a fixed message. Deduplicate on the webhook-id header.
 */
EMAILVAL_API emailval_kind emailval_verify_webhook(const void *payload, size_t payload_len,
                                                   const emailval_header *headers, size_t header_count,
                                                   const char *secret, const emailval_webhook_options *options,
                                                   emailval_webhook_event **out, emailval_error **err);

/** Builds a webhook-signature value ("v1,<base64>") to test your endpoint locally; free with emailval_free. */
EMAILVAL_API emailval_kind emailval_sign_webhook(const char *msg_id, int64_t timestamp, const void *payload,
                                                 size_t payload_len, const char *secret,
                                                 const emailval_allocator *allocator, char **out, emailval_error **err);

#ifdef __cplusplus
}
#endif

#endif /* EMAIL_VALIDATION_H */
