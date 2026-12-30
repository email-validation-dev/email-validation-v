// email-validation.org C++ wrapper (header-only, C++17) over the C SDK in email_validation.h.
//
// RAII: every object the C API returns is held by a std::unique_ptr with its free function, so nothing leaks when an
// exception passes. Errors are exceptions: an API error throws a subclass of email_validation::Error (RateLimitError,
// ConnectionError, ...), a bad argument std::invalid_argument, an allocation failure std::bad_alloc and a failed
// webhook check WebhookVerificationError. (C++17 has no std::expected; exceptions keep every call a plain value and
// match the error families of the other SDKs.) A Client may be shared by threads, like the C client.
#ifndef EMAIL_VALIDATION_HPP
#define EMAIL_VALIDATION_HPP

#include "email_validation.h"

#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <new>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace email_validation {

// ---- constants (the same values as the C macros) ----

inline constexpr std::string_view VERSION = "1.0.1";
inline constexpr std::string_view DEFAULT_BASE_URL = "https://api.email-validation.org";
/** EU data residency: the same API, validated and stored in the EU. */
inline constexpr std::string_view EU_BASE_URL = "https://api-eu.email-validation.org";
inline constexpr std::string_view SANDBOX_DOMAIN = "sandbox.email-validation.org";
static_assert(VERSION == EMAILVAL_VERSION, "C++ and C versions differ");
static_assert(DEFAULT_BASE_URL == EMAILVAL_DEFAULT_BASE_URL, "C++ and C base URLs differ");
static_assert(EU_BASE_URL == EMAILVAL_EU_BASE_URL, "C++ and C EU base URLs differ");
static_assert(SANDBOX_DOMAIN == EMAILVAL_SANDBOX_DOMAIN, "C++ and C sandbox domains differ");

// ---- errors ----

/** An API error (one family of errors). what() is the describe() form: kind, status, code, request id. */
class Error : public std::runtime_error {
public:
  explicit Error(const emailval_error &e)
      : std::runtime_error(describe(e)), kind_(e.kind), status_(e.status), code_(e.code), message_(e.message),
        request_id_(e.request_id != nullptr ? std::optional<std::string>(e.request_id) : std::nullopt),
        retry_after_(e.has_retry_after ? std::optional<std::int64_t>(e.retry_after) : std::nullopt) {}

  emailval_kind kind() const noexcept { return kind_; }
  int status() const noexcept { return status_; }
  const std::string &code() const noexcept { return code_; }
  const std::string &message() const noexcept { return message_; }
  const std::optional<std::string> &request_id() const noexcept { return request_id_; }
  const std::optional<std::int64_t> &retry_after() const noexcept { return retry_after_; }

private:
  static std::string describe(const emailval_error &e) {
    std::size_t n = emailval_error_describe(&e, nullptr, 0);
    std::string s(n, '\0');
    emailval_error_describe(&e, s.data(), n + 1);
    return s;
  }

  emailval_kind kind_;
  int status_;
  std::string code_;
  std::string message_;
  std::optional<std::string> request_id_;
  std::optional<std::int64_t> retry_after_;
};

#define EMAILVAL_ERROR_KIND(Name)                                                                                      \
  class Name : public Error {                                                                                          \
  public:                                                                                                              \
    using Error::Error;                                                                                                \
  };
EMAILVAL_ERROR_KIND(InvalidRequestError)
EMAILVAL_ERROR_KIND(AuthenticationError)
EMAILVAL_ERROR_KIND(InsufficientCreditsError)
EMAILVAL_ERROR_KIND(PermissionDeniedError)
EMAILVAL_ERROR_KIND(NotFoundError)
EMAILVAL_ERROR_KIND(ConflictError)
EMAILVAL_ERROR_KIND(RateLimitError)
EMAILVAL_ERROR_KIND(ServiceUnavailableError)
EMAILVAL_ERROR_KIND(ServerError)
EMAILVAL_ERROR_KIND(ConnectionError)
#undef EMAILVAL_ERROR_KIND

/** A webhook delivery that failed verification (not in the API error family). */
class WebhookVerificationError : public std::runtime_error {
public:
  using std::runtime_error::runtime_error;
};

namespace detail {

struct ErrorFree {
  void operator()(emailval_error *e) const noexcept { emailval_error_free(e); }
};

/** Throws the exception of a failed call and frees the C error. */
[[noreturn]] inline void raise(emailval_kind kind, emailval_error *raw) {
  std::unique_ptr<emailval_error, ErrorFree> e(raw);
  if (kind == EMAILVAL_ERR_NO_MEMORY || !e) {
    throw std::bad_alloc();
  }
  switch (kind) {
  case EMAILVAL_ERR_ARGUMENT:
    throw std::invalid_argument(e->message);
  case EMAILVAL_ERR_WEBHOOK_VERIFICATION:
    throw WebhookVerificationError(e->message);
  case EMAILVAL_ERR_INVALID_REQUEST:
    throw InvalidRequestError(*e);
  case EMAILVAL_ERR_AUTHENTICATION:
    throw AuthenticationError(*e);
  case EMAILVAL_ERR_INSUFFICIENT_CREDITS:
    throw InsufficientCreditsError(*e);
  case EMAILVAL_ERR_PERMISSION_DENIED:
    throw PermissionDeniedError(*e);
  case EMAILVAL_ERR_NOT_FOUND:
    throw NotFoundError(*e);
  case EMAILVAL_ERR_CONFLICT:
    throw ConflictError(*e);
  case EMAILVAL_ERR_RATE_LIMIT:
    throw RateLimitError(*e);
  case EMAILVAL_ERR_SERVICE_UNAVAILABLE:
    throw ServiceUnavailableError(*e);
  case EMAILVAL_ERR_SERVER:
    throw ServerError(*e);
  case EMAILVAL_ERR_CONNECTION:
    throw ConnectionError(*e);
  default:
    throw Error(*e);
  }
}

/** Throws when a call failed. It takes the error's address and reads it only here: function arguments are evaluated
 * in an unspecified order (GCC on x86-64 goes right to left), so with the error by value, check(f(..., &e), e) could
 * copy e before f set it, and every API error became std::bad_alloc. */
inline void check(emailval_kind kind, emailval_error *const *e) {
  if (kind != EMAILVAL_OK) {
    raise(kind, *e);
  }
}

template <class T, void (*Free)(T *)> struct Deleter {
  void operator()(T *p) const noexcept { Free(p); }
};

struct FreeBytes {
  void operator()(void *p) const noexcept { emailval_free(p); }
};

} // namespace detail

// ---- owned results ----

using ValidationResult = std::unique_ptr<emailval_validation_result,
                                         detail::Deleter<emailval_validation_result, emailval_validation_result_free>>;
using Credits = std::unique_ptr<emailval_credits, detail::Deleter<emailval_credits, emailval_credits_free>>;
using Usage = std::unique_ptr<emailval_usage, detail::Deleter<emailval_usage, emailval_usage_free>>;
using ServiceStatus =
    std::unique_ptr<emailval_service_status, detail::Deleter<emailval_service_status, emailval_service_status_free>>;
using BulkJob = std::unique_ptr<emailval_bulk_job, detail::Deleter<emailval_bulk_job, emailval_bulk_job_free>>;
using WebhookEvent =
    std::unique_ptr<emailval_webhook_event, detail::Deleter<emailval_webhook_event, emailval_webhook_event_free>>;

/** A field that may be JSON null, as std::optional. */
inline std::optional<std::string> optional_string(const char *s) {
  return s != nullptr ? std::optional<std::string>(s) : std::nullopt;
}

// ---- cancellation and per-call options ----

/** A cancel token (cancel() may be called from any thread). */
class CancelToken {
public:
  CancelToken() : token_(emailval_cancel_new()) {
    if (!token_) {
      throw std::bad_alloc();
    }
  }
  void cancel() noexcept { emailval_cancel_request(token_.get()); }
  bool cancelled() const noexcept { return emailval_cancel_requested(token_.get()); }
  const emailval_cancel *get() const noexcept { return token_.get(); }

private:
  std::unique_ptr<emailval_cancel, detail::Deleter<emailval_cancel, emailval_cancel_free>> token_;
};

struct CallOptions {
  /** Seconds; replaces the client timeout for this call (0 = the client's). */
  double request_timeout = 0;
  const CancelToken *cancel = nullptr;

  emailval_call_options c() const noexcept {
    emailval_call_options o{};
    o.request_timeout = request_timeout;
    o.cancel = cancel != nullptr ? cancel->get() : nullptr;
    return o;
  }
};

// ---- results stream ----

/** A results download read piece by piece (closed by its destructor). The client must outlive it. */
class ResultsStream {
public:
  explicit ResultsStream(emailval_results_stream *s) noexcept : s_(s) {}
  /** Reads up to size bytes; 0 means the end. Throws an Error on failure. */
  std::size_t read(unsigned char *buf, std::size_t size) {
    std::size_t n = 0;
    emailval_error *e = nullptr;
    detail::check(emailval_results_stream_read(s_.get(), buf, size, &n, &e), &e);
    return n;
  }

private:
  std::unique_ptr<emailval_results_stream, detail::Deleter<emailval_results_stream, emailval_results_stream_close>> s_;
};

// ---- client ----

class Client {
public:
  /** options may be null (defaults); see emailval_client_options. */
  explicit Client(const std::string &api_key, const emailval_client_options *options = nullptr) {
    emailval_client *c = nullptr;
    emailval_error *e = nullptr;
    detail::check(emailval_client_new(api_key.c_str(), options, &c, &e), &e);
    client_.reset(c);
  }

  emailval_client *get() const noexcept { return client_.get(); }

  /** The client's description, with the key redacted. */
  std::string describe() const {
    std::size_t n = emailval_client_describe(client_.get(), nullptr, 0);
    std::string s(n, '\0');
    emailval_client_describe(client_.get(), s.data(), n + 1);
    return s;
  }

  ValidationResult validate(const std::string &email, const emailval_validate_options *options = nullptr,
                            const CallOptions &call = {}) const {
    emailval_validation_result *r = nullptr;
    emailval_error *e = nullptr;
    emailval_call_options o = call.c();
    detail::check(emailval_validate(client_.get(), email.c_str(), options, &o, &r, &e), &e);
    return ValidationResult(r);
  }

  Credits credits(const CallOptions &call = {}) const {
    emailval_credits *r = nullptr;
    emailval_error *e = nullptr;
    emailval_call_options o = call.c();
    detail::check(emailval_credits_get(client_.get(), &o, &r, &e), &e);
    return Credits(r);
  }

  Usage usage(const emailval_usage_options *options = nullptr, const CallOptions &call = {}) const {
    emailval_usage *r = nullptr;
    emailval_error *e = nullptr;
    emailval_call_options o = call.c();
    detail::check(emailval_usage_get(client_.get(), options, &o, &r, &e), &e);
    return Usage(r);
  }

  ServiceStatus status(const CallOptions &call = {}) const {
    emailval_service_status *r = nullptr;
    emailval_error *e = nullptr;
    emailval_call_options o = call.c();
    detail::check(emailval_status_get(client_.get(), &o, &r, &e), &e);
    return ServiceStatus(r);
  }

  /** Creates a job from any emailval_bulk_create_params (a file, a path, a stream). */
  BulkJob bulk_create(const emailval_bulk_create_params &params, const CallOptions &call = {}) const {
    emailval_bulk_job *r = nullptr;
    emailval_error *e = nullptr;
    emailval_call_options o = call.c();
    detail::check(emailval_bulk_create(client_.get(), &params, &o, &r, &e), &e);
    return BulkJob(r);
  }

  /** Creates a job from a list of addresses (sent as JSON); options holds column, start, ... (its emails ignored). */
  BulkJob bulk_create(const std::vector<std::string> &emails, emailval_bulk_create_params options = {},
                      const CallOptions &call = {}) const {
    std::vector<const char *> list;
    list.reserve(emails.size());
    for (const std::string &s : emails) {
      list.push_back(s.c_str());
    }
    static const char *const none[1] = {nullptr};
    options.emails = list.empty() ? none : list.data();
    options.email_count = list.size();
    options.file = nullptr;
    options.file_path = nullptr;
    options.file_reader = nullptr;
    return bulk_create(options, call);
  }

  BulkJob bulk_get(const std::string &job_id, const CallOptions &call = {}) const {
    return job_op(emailval_bulk_get, job_id, call);
  }
  BulkJob bulk_start(const std::string &job_id, const CallOptions &call = {}) const {
    return job_op(emailval_bulk_start, job_id, call);
  }
  BulkJob bulk_cancel(const std::string &job_id, const CallOptions &call = {}) const {
    return job_op(emailval_bulk_cancel, job_id, call);
  }

  /** Polls until the job ends (or waits in ready with an error_code). interval and timeout in seconds (0 = 5 s and
   * no limit). */
  BulkJob bulk_wait(const std::string &job_id, double interval = 0, double timeout = 0,
                    const std::function<void(const emailval_bulk_job &)> &on_progress = {},
                    const CallOptions &call = {}) const {
    emailval_wait_options w{};
    w.interval = interval;
    w.timeout = timeout;
    // An exception from on_progress never crosses the C frames: the trampoline catches it, stops the wait, and it is
    // rethrown here once the C call has freed everything.
    struct Progress {
      const std::function<void(const emailval_bulk_job &)> *fn;
      std::exception_ptr thrown;
    } progress{&on_progress, nullptr};
    if (on_progress) {
      w.on_progress = [](void *ctx, const emailval_bulk_job *job) -> int {
        auto *p = static_cast<Progress *>(ctx);
        try {
          (*p->fn)(*job);
          return 0;
        } catch (...) {
          p->thrown = std::current_exception();
          return 1;
        }
      };
      w.ctx = &progress;
    }
    emailval_bulk_job *r = nullptr;
    emailval_error *e = nullptr;
    emailval_call_options o = call.c();
    emailval_kind kind = emailval_bulk_wait(client_.get(), job_id.c_str(), &w, &o, &r, &e);
    if (progress.thrown) {
      emailval_error_free(e);
      emailval_bulk_job_free(r);
      std::rethrow_exception(progress.thrown);
    }
    detail::check(kind, &e);
    return BulkJob(r);
  }

  /** The whole results CSV, bytes unchanged. */
  std::string bulk_results(const std::string &job_id, const emailval_results_options *options = nullptr,
                           const CallOptions &call = {}) const {
    unsigned char *data = nullptr;
    std::size_t len = 0;
    emailval_error *e = nullptr;
    emailval_call_options o = call.c();
    detail::check(emailval_bulk_results(client_.get(), job_id.c_str(), options, &o, &data, &len, &e), &e);
    std::unique_ptr<unsigned char, detail::FreeBytes> owned(data);
    return std::string(reinterpret_cast<const char *>(owned.get()), len);
  }

  ResultsStream bulk_results_open(const std::string &job_id, const emailval_results_options *options = nullptr,
                                  const CallOptions &call = {}) const {
    emailval_results_stream *s = nullptr;
    emailval_error *e = nullptr;
    emailval_call_options o = call.c();
    detail::check(emailval_bulk_results_open(client_.get(), job_id.c_str(), options, &o, &s, &e), &e);
    return ResultsStream(s);
  }

  /** Streams the results into the job's own partial file beside path, moves it onto path when complete and returns
   * its size in bytes (as emailval_bulk_download: a file at path is replaced only then, and never resumed). */
  std::int64_t bulk_download(const std::string &job_id, const std::string &path,
                             const emailval_download_options *options = nullptr, const CallOptions &call = {}) const {
    std::int64_t size = 0;
    emailval_error *e = nullptr;
    emailval_call_options o = call.c();
    detail::check(emailval_bulk_download(client_.get(), job_id.c_str(), path.c_str(), options, &o, &size, &e), &e);
    return size;
  }

private:
  using JobFn = emailval_kind (*)(emailval_client *, const char *, const emailval_call_options *, emailval_bulk_job **,
                                  emailval_error **);

  BulkJob job_op(JobFn fn, const std::string &job_id, const CallOptions &call) const {
    emailval_bulk_job *r = nullptr;
    emailval_error *e = nullptr;
    emailval_call_options o = call.c();
    detail::check(fn(client_.get(), job_id.c_str(), &o, &r, &e), &e);
    return BulkJob(r);
  }

  std::unique_ptr<emailval_client, detail::Deleter<emailval_client, emailval_client_free>> client_;
};

// ---- webhooks ----

using Headers = std::vector<std::pair<std::string, std::string>>;

/** Verifies a delivery: the raw body and the request headers (any case; repeated names allowed). */
inline WebhookEvent verify_webhook(std::string_view payload, const Headers &headers, const std::string &secret,
                                   const emailval_webhook_options *options = nullptr) {
  std::vector<emailval_header> list;
  list.reserve(headers.size());
  for (const auto &h : headers) {
    list.push_back(emailval_header{h.first.c_str(), h.second.c_str()});
  }
  emailval_webhook_event *ev = nullptr;
  emailval_error *e = nullptr;
  detail::check(emailval_verify_webhook(payload.data(), payload.size(), list.data(), list.size(), secret.c_str(),
                                        options, &ev, &e),
                &e);
  return WebhookEvent(ev);
}

/** A webhook-signature value ("v1,<base64>") for local tests. */
inline std::string sign_webhook(const std::string &msg_id, std::int64_t timestamp, std::string_view payload,
                                const std::string &secret) {
  char *out = nullptr;
  emailval_error *e = nullptr;
  detail::check(emailval_sign_webhook(msg_id.c_str(), timestamp, payload.data(), payload.size(), secret.c_str(),
                                      nullptr, &out, &e),
                &e);
  std::unique_ptr<char, detail::FreeBytes> owned(out);
  return std::string(owned.get());
}

/** "<reason>@sandbox.email-validation.org". */
inline std::string sandbox_address(const std::string &reason) { return reason + "@" + EMAILVAL_SANDBOX_DOMAIN; }

} // namespace email_validation

#endif // EMAIL_VALIDATION_HPP
