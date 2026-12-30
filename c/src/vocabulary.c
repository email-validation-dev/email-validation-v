/* The closed lists of the API (a test compares them with the shared vocabulary file). Read-only static data. */
#include "internal.h"

#include <string.h>

#define LIST(name, ...)                                                                                                \
  static const char *const name##_items[] = {__VA_ARGS__};                                                             \
  static const emailval_string_list name = {name##_items, sizeof(name##_items) / sizeof(name##_items[0])}

LIST(statuses, EMAILVAL_STATUS_VALID, EMAILVAL_STATUS_INVALID, EMAILVAL_STATUS_CATCH_ALL, EMAILVAL_STATUS_UNKNOWN,
     EMAILVAL_STATUS_DISPOSABLE);

LIST(reasons_valid, EMAILVAL_REASON_ACCEPTED, EMAILVAL_REASON_ALIAS, EMAILVAL_REASON_NORMALIZED,
     EMAILVAL_REASON_LOW_ENGAGEMENT, EMAILVAL_REASON_HIGH_ENGAGEMENT, EMAILVAL_REASON_TRUSTED_CATCH_ALL,
     EMAILVAL_REASON_AI_AGENT, EMAILVAL_REASON_ROLE_ACCOUNT, EMAILVAL_REASON_ABUSE_LINKED, EMAILVAL_REASON_SUPPRESSED,
     EMAILVAL_REASON_TRAP_PATTERN, EMAILVAL_REASON_SPAMTRAP, EMAILVAL_REASON_COMPLAINER);
LIST(reasons_invalid, EMAILVAL_REASON_NO_MAILBOX, EMAILVAL_REASON_NO_INBOUND_MAIL, EMAILVAL_REASON_INVALID_SYNTAX,
     EMAILVAL_REASON_LIKELY_TYPO, EMAILVAL_REASON_NO_DNS, EMAILVAL_REASON_MAILBOX_FULL, EMAILVAL_REASON_UNROUTABLE,
     EMAILVAL_REASON_UNSPECIFIED);
LIST(reasons_catch_all, EMAILVAL_REASON_CATCH_ALL, EMAILVAL_REASON_ROLE_CATCH_ALL, EMAILVAL_REASON_FORWARDING_DOMAIN);
LIST(reasons_unknown, EMAILVAL_REASON_SERVER_UNAVAILABLE, EMAILVAL_REASON_TEMPORARY_ERROR, EMAILVAL_REASON_GREYLISTED,
     EMAILVAL_REASON_ANTI_SPAM_BLOCK, EMAILVAL_REASON_TIMEOUT, EMAILVAL_REASON_INTERNAL_ERROR);
LIST(reasons_disposable, EMAILVAL_REASON_DISPOSABLE);

LIST(reasons, EMAILVAL_REASON_ACCEPTED, EMAILVAL_REASON_ALIAS, EMAILVAL_REASON_NORMALIZED,
     EMAILVAL_REASON_LOW_ENGAGEMENT, EMAILVAL_REASON_HIGH_ENGAGEMENT, EMAILVAL_REASON_TRUSTED_CATCH_ALL,
     EMAILVAL_REASON_AI_AGENT, EMAILVAL_REASON_ROLE_ACCOUNT, EMAILVAL_REASON_ABUSE_LINKED, EMAILVAL_REASON_SUPPRESSED,
     EMAILVAL_REASON_TRAP_PATTERN, EMAILVAL_REASON_SPAMTRAP, EMAILVAL_REASON_COMPLAINER, EMAILVAL_REASON_NO_MAILBOX,
     EMAILVAL_REASON_NO_INBOUND_MAIL, EMAILVAL_REASON_INVALID_SYNTAX, EMAILVAL_REASON_LIKELY_TYPO,
     EMAILVAL_REASON_NO_DNS, EMAILVAL_REASON_MAILBOX_FULL, EMAILVAL_REASON_UNROUTABLE, EMAILVAL_REASON_UNSPECIFIED,
     EMAILVAL_REASON_CATCH_ALL, EMAILVAL_REASON_ROLE_CATCH_ALL, EMAILVAL_REASON_FORWARDING_DOMAIN,
     EMAILVAL_REASON_DISPOSABLE,
     EMAILVAL_REASON_SERVER_UNAVAILABLE, EMAILVAL_REASON_TEMPORARY_ERROR, EMAILVAL_REASON_GREYLISTED,
     EMAILVAL_REASON_ANTI_SPAM_BLOCK, EMAILVAL_REASON_TIMEOUT, EMAILVAL_REASON_INTERNAL_ERROR);

LIST(actions, EMAILVAL_ACTION_SEND, EMAILVAL_ACTION_SEND_WITH_CAUTION, EMAILVAL_ACTION_REMOVE,
     EMAILVAL_ACTION_RETRY_LATER);

LIST(smtp_providers, "google", "microsoft", "yahoo", "apple", "zoho", "proton", "fastmail", "gmx", "yandex", "mailru",
     "amazon", "mimecast", "proofpoint", "barracuda", "other");

LIST(job_statuses, EMAILVAL_JOB_ANALYZING, EMAILVAL_JOB_READY, EMAILVAL_JOB_QUEUED, EMAILVAL_JOB_RUNNING,
     EMAILVAL_JOB_CANCELLING, EMAILVAL_JOB_FINALIZING, EMAILVAL_JOB_COMPLETED, EMAILVAL_JOB_FAILED,
     EMAILVAL_JOB_CANCELLED, EMAILVAL_JOB_EXPIRED);
LIST(terminal_job_statuses, EMAILVAL_JOB_COMPLETED, EMAILVAL_JOB_FAILED, EMAILVAL_JOB_CANCELLED, EMAILVAL_JOB_EXPIRED);

LIST(webhook_events, EMAILVAL_EVENT_BULK_COMPLETED, EMAILVAL_EVENT_BULK_FAILED, EMAILVAL_EVENT_CREDITS_LOW,
     EMAILVAL_EVENT_CREDITS_EXPIRING, EMAILVAL_EVENT_WEBHOOK_TEST);

LIST(client_error_codes, EMAILVAL_CODE_CONNECTION_ERROR, EMAILVAL_CODE_TIMEOUT, EMAILVAL_CODE_UNEXPECTED_RESPONSE,
     EMAILVAL_CODE_ABORTED);

static const emailval_error_code_info error_codes[] = {
    {EMAILVAL_CODE_INVALID_REQUEST, 400, "InvalidRequestError", false},
    {EMAILVAL_CODE_UNAUTHORIZED, 401, "AuthenticationError", false},
    {EMAILVAL_CODE_INSUFFICIENT_CREDITS, 402, "InsufficientCreditsError", false},
    {EMAILVAL_CODE_FORBIDDEN, 403, "PermissionDeniedError", false},
    {EMAILVAL_CODE_FORBIDDEN_ORIGIN, 403, "PermissionDeniedError", false},
    {EMAILVAL_CODE_NOT_FOUND, 404, "NotFoundError", false},
    {EMAILVAL_CODE_CONFLICT, 409, "ConflictError", false},
    {EMAILVAL_CODE_LENGTH_REQUIRED, 411, "InvalidRequestError", false},
    {EMAILVAL_CODE_PAYLOAD_TOO_LARGE, 413, "InvalidRequestError", false},
    {EMAILVAL_CODE_RATE_LIMITED, 429, "RateLimitError", true},
    {EMAILVAL_CODE_ABUSE_THROTTLED, 429, "RateLimitError", true},
    {EMAILVAL_CODE_KEY_DAILY_CAP, 429, "RateLimitError", false},
    {EMAILVAL_CODE_INTERNAL_ERROR, 500, "ServerError", false},
    {EMAILVAL_CODE_SERVICE_UNAVAILABLE, 503, "ServiceUnavailableError", true},
    {EMAILVAL_CODE_UPSTREAM_CAPACITY, 503, "ServiceUnavailableError", true},
};

const char *emailval_version(void) { return EMAILVAL_VERSION; }

emailval_string_list emailval_statuses(void) { return statuses; }
emailval_string_list emailval_reasons(void) { return reasons; }
emailval_string_list emailval_actions(void) { return actions; }
emailval_string_list emailval_smtp_providers(void) { return smtp_providers; }
emailval_string_list emailval_bulk_job_statuses(void) { return job_statuses; }
emailval_string_list emailval_terminal_bulk_job_statuses(void) { return terminal_job_statuses; }
emailval_string_list emailval_webhook_events(void) { return webhook_events; }
emailval_string_list emailval_client_error_codes(void) { return client_error_codes; }

emailval_string_list emailval_reasons_for_status(const char *status) {
  static const emailval_string_list empty = {NULL, 0};
  if (ev_streq(status, EMAILVAL_STATUS_VALID)) {
    return reasons_valid;
  }
  if (ev_streq(status, EMAILVAL_STATUS_INVALID)) {
    return reasons_invalid;
  }
  if (ev_streq(status, EMAILVAL_STATUS_CATCH_ALL)) {
    return reasons_catch_all;
  }
  if (ev_streq(status, EMAILVAL_STATUS_UNKNOWN)) {
    return reasons_unknown;
  }
  if (ev_streq(status, EMAILVAL_STATUS_DISPOSABLE)) {
    return reasons_disposable;
  }
  return empty;
}

const emailval_error_code_info *emailval_error_codes(size_t *count) {
  if (count != NULL) {
    *count = sizeof error_codes / sizeof error_codes[0];
  }
  return error_codes;
}

static bool in_list(emailval_string_list list, const char *value) {
  for (size_t i = 0; i < list.count; i++) {
    if (ev_streq(list.items[i], value)) {
      return true;
    }
  }
  return false;
}

bool emailval_is_status(const char *value) { return in_list(statuses, value); }
bool emailval_is_reason(const char *value) { return in_list(reasons, value); }
bool emailval_is_terminal_job_status(const char *value) { return in_list(terminal_job_statuses, value); }

bool ev_is_api_error_code(const char *code) {
  for (size_t i = 0; i < sizeof error_codes / sizeof error_codes[0]; i++) {
    if (ev_streq(error_codes[i].code, code)) {
      return true;
    }
  }
  return false;
}

const char *emailval_reason_status(const char *reason) {
  for (size_t s = 0; s < statuses.count; s++) {
    if (in_list(emailval_reasons_for_status(statuses.items[s]), reason)) {
      return statuses.items[s];
    }
  }
  return NULL;
}

const char *emailval_reason_action(const char *reason) {
  const char *status = emailval_reason_status(reason);
  if (status == NULL) {
    return NULL;
  }
  if (ev_streq(status, EMAILVAL_STATUS_VALID)) {
    if (ev_streq(reason, EMAILVAL_REASON_LOW_ENGAGEMENT) || ev_streq(reason, EMAILVAL_REASON_AI_AGENT) ||
        ev_streq(reason, EMAILVAL_REASON_ROLE_ACCOUNT)) {
      return EMAILVAL_ACTION_SEND_WITH_CAUTION;
    }
    if (ev_streq(reason, EMAILVAL_REASON_ABUSE_LINKED) || ev_streq(reason, EMAILVAL_REASON_SUPPRESSED) ||
        ev_streq(reason, EMAILVAL_REASON_TRAP_PATTERN) || ev_streq(reason, EMAILVAL_REASON_SPAMTRAP) ||
        ev_streq(reason, EMAILVAL_REASON_COMPLAINER)) {
      return EMAILVAL_ACTION_REMOVE;
    }
    return EMAILVAL_ACTION_SEND;
  }
  if (ev_streq(status, EMAILVAL_STATUS_CATCH_ALL)) {
    return EMAILVAL_ACTION_SEND_WITH_CAUTION;
  }
  if (ev_streq(status, EMAILVAL_STATUS_UNKNOWN)) {
    return EMAILVAL_ACTION_RETRY_LATER;
  }
  return EMAILVAL_ACTION_REMOVE; /* invalid and disposable */
}

size_t emailval_sandbox_address(const char *reason, char *buf, size_t size) {
  return ev_snprintf(buf, size, "%s@%s", reason != NULL ? reason : "", EMAILVAL_SANDBOX_DOMAIN);
}
