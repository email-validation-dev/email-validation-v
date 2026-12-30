/* The error family: objects, kind names and the string form. */
#include "internal.h"

#include <string.h>

emailval_kind ev_fail(emailval_error **err, const emailval_allocator *a, emailval_kind kind, int status,
                      const char *code, const char *message, const char *request_id, bool has_retry_after,
                      int64_t retry_after) {
  if (err == NULL) {
    return kind;
  }
  *err = NULL;
  ev_arena *arena;
  emailval_error *e = ev_model_new(a, sizeof *e, &arena);
  if (e == NULL) {
    return kind;
  }
  e->kind = kind;
  e->status = status;
  e->code = ev_arena_strdup(arena, code != NULL ? code : "");
  e->message = ev_arena_strdup(arena, message != NULL ? message : (code != NULL ? code : ""));
  e->request_id = request_id != NULL ? ev_arena_strdup(arena, request_id) : NULL;
  e->has_retry_after = has_retry_after;
  e->retry_after = has_retry_after ? retry_after : 0;
  if (e->code == NULL || e->message == NULL || (request_id != NULL && e->request_id == NULL)) {
    ev_model_free(e);
    return kind;
  }
  *err = e;
  return kind;
}

emailval_kind ev_fail_arg(emailval_error **err, const emailval_allocator *a, const char *message) {
  return ev_fail(err, a, EMAILVAL_ERR_ARGUMENT, 0, EMAILVAL_CODE_INVALID_ARGUMENT, message, NULL, false, 0);
}

emailval_kind ev_fail_oom(emailval_error **err, const emailval_allocator *a) {
  return ev_fail(err, a, EMAILVAL_ERR_NO_MEMORY, 0, EMAILVAL_CODE_OUT_OF_MEMORY, "Out of memory.", NULL, false, 0);
}

void emailval_error_free(emailval_error *err) { ev_model_free(err); }

emailval_kind ev_kind_for_status(int status) {
  switch (status) {
  case 401:
    return EMAILVAL_ERR_AUTHENTICATION;
  case 402:
    return EMAILVAL_ERR_INSUFFICIENT_CREDITS;
  case 403:
    return EMAILVAL_ERR_PERMISSION_DENIED;
  case 404:
    return EMAILVAL_ERR_NOT_FOUND;
  case 409:
    return EMAILVAL_ERR_CONFLICT;
  case 429:
    return EMAILVAL_ERR_RATE_LIMIT;
  case 503:
    return EMAILVAL_ERR_SERVICE_UNAVAILABLE;
  default:
    if (status >= 400 && status < 500) {
      return EMAILVAL_ERR_INVALID_REQUEST;
    }
    return EMAILVAL_ERR_SERVER; /* >= 500, and any other non-2xx status such as a redirect */
  }
}

const char *emailval_kind_name(emailval_kind kind) {
  switch (kind) {
  case EMAILVAL_OK:
    return "OK";
  case EMAILVAL_ERR_ARGUMENT:
    return "ArgumentError";
  case EMAILVAL_ERR_NO_MEMORY:
    return "OutOfMemoryError";
  case EMAILVAL_ERR_WEBHOOK_VERIFICATION:
    return "WebhookVerificationError";
  case EMAILVAL_ERR_EMAIL_VALIDATION:
    return "EmailValidationError";
  case EMAILVAL_ERR_INVALID_REQUEST:
    return "InvalidRequestError";
  case EMAILVAL_ERR_AUTHENTICATION:
    return "AuthenticationError";
  case EMAILVAL_ERR_INSUFFICIENT_CREDITS:
    return "InsufficientCreditsError";
  case EMAILVAL_ERR_PERMISSION_DENIED:
    return "PermissionDeniedError";
  case EMAILVAL_ERR_NOT_FOUND:
    return "NotFoundError";
  case EMAILVAL_ERR_CONFLICT:
    return "ConflictError";
  case EMAILVAL_ERR_RATE_LIMIT:
    return "RateLimitError";
  case EMAILVAL_ERR_SERVICE_UNAVAILABLE:
    return "ServiceUnavailableError";
  case EMAILVAL_ERR_SERVER:
    return "ServerError";
  case EMAILVAL_ERR_CONNECTION:
    return "ConnectionError";
  }
  return "UnknownError";
}

bool emailval_kind_is_api_error(emailval_kind kind) {
  return kind >= EMAILVAL_ERR_EMAIL_VALIDATION && kind <= EMAILVAL_ERR_CONNECTION;
}

size_t emailval_error_describe(const emailval_error *err, char *buf, size_t size) {
  if (err == NULL) {
    return ev_snprintf(buf, size, "%s", "(no error)");
  }
  return ev_snprintf(buf, size, "%s (status %d, code %s, request id %s): %s", emailval_kind_name(err->kind),
                     err->status, err->code, err->request_id != NULL ? err->request_id : "none", err->message);
}
