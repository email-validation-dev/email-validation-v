/*
 * Between the V module and the C SDK it brings (c/). V has no parser for C headers, so every function here takes and
 * returns plain pointers and numbers, and V states each once (engine.c.v).
 *
 * keep: a V object the call needs until it returns. V's garbage collector does not look into memory the C SDK
 * allocated, so each call holds that object on its own stack, which the collector does read.
 */
#ifndef EV_GLUE_H
#define EV_GLUE_H

#include <email_validation.h>
#include <stddef.h>
#include <stdint.h>

/* Functions of the V side. The request and the answer are the C SDK's own types behind a void pointer. */
typedef int (*evv_send_fn)(void *v, void *request, void *answer);
typedef int (*evv_progress_fn)(void *v, void *job);
typedef int (*evv_sleep_fn)(void *v, double seconds);
typedef double (*evv_now_fn)(void *v);

/* One client, with the transport and the test clock it may have. */
void *evv_client_new(const char *api_key, const char *base_url, double timeout, int max_retries, double max_retry_wait,
                     void *send, void *sleep, void *now, void *v, void **err);
void evv_client_free(void *client);
char *evv_client_describe(void *client);

void *evv_validate(void *keep, void *client, const char *email, const char *ip_address, int timeout, int fresh,
                   double request_timeout, void *cancel, void **err);
void *evv_credits(void *keep, void *client, double request_timeout, void *cancel, void **err);
void *evv_usage(void *keep, void *client, const char *from, const char *to, const char *group_by,
                double request_timeout, void *cancel, void **err);
void *evv_status(void *keep, void *client, double request_timeout, void *cancel, void **err);

/* Exactly one of emails (email_count of them), file (file_len bytes) and file_path is set. */
void *evv_bulk_create(void *keep, void *client, void *emails, size_t email_count, void *file, size_t file_len,
                      const char *file_path, const char *content_type, int column_index, const char *column_name,
                      int has_header, int start, const char *webhook_endpoint_id, const char *idempotency_key,
                      double request_timeout, void *cancel, void **err);
/* action: 0 get, 1 start, 2 cancel */
void *evv_bulk_job(void *keep, void *client, int action, const char *job_id, double request_timeout, void *cancel,
                   void **err);
void *evv_bulk_wait(void *keep, void *client, const char *job_id, double interval, double timeout, void *on_progress,
                    void *v, double request_timeout, void *cancel, void **err);
/* filters: a list of filter_count statuses, or NULL for the one in filter. *len receives the size. */
void *evv_bulk_results(void *keep, void *client, const char *job_id, const char *filter, void *filters,
                       size_t filter_count, const char *columns, int escape_formulas, const char *range,
                       double request_timeout, void *cancel, void *len, void **err);
void *evv_bulk_results_open(void *keep, void *client, const char *job_id, const char *filter, void *filters,
                            size_t filter_count, const char *columns, int escape_formulas, const char *range,
                            double request_timeout, void *cancel, void **err);
/* The bytes read, 0 at the end, -1 with *err. The stream keeps its client and its token until it is closed itself. */
int64_t evv_stream_read(void *keep, void *stream, void *buf, size_t size, void **err);
void evv_stream_close(void *stream);
/* The size of the file, or -1 with *err. */
int64_t evv_bulk_download(void *keep, void *client, const char *job_id, const char *path, const char *filter,
                          void *filters, size_t filter_count, const char *columns, int escape_formulas, int resume,
                          double request_timeout, void *cancel, void **err);

/* A stored answer read again. what: 0 validation result, 1 credits, 2 usage, 3 service status, 4 bulk job */
void *evv_from_json(int what, const char *json, size_t len, void **err);

/* names and values: count strings each. */
void *evv_verify_webhook(const void *payload, size_t len, void *names, void *values, size_t count, const char *secret,
                         double tolerance, int has_now, int64_t now, void **err);
char *evv_sign_webhook(const char *msg_id, int64_t timestamp, const void *payload, size_t len, const char *secret,
                       void **err);
const char *evv_event_type(void *event);
const char *evv_event_timestamp(void *event);
size_t evv_event_size(void *event);
const char *evv_event_key(void *event, size_t index);
/* The member's text (its size in *len), or NULL when it is no text. */
const char *evv_event_text(void *event, size_t index, void *len);
int evv_event_number(void *event, size_t index, void *number);

/* What the V side of a transport calls. */
const char *evv_header_name(void *request, size_t index);
const char *evv_header_value(void *request, size_t index);
int evv_request_cancelled(void *request);
int evv_answer_header(void *answer, const char *name, size_t name_len, const char *value, size_t value_len);
int evv_answer(void *answer, int status, const void *body, size_t len);

void evv_free_text(void *text);
void evv_free_error(void *err);
void evv_free_result(void *result);
void evv_free_credits(void *credits);
void evv_free_usage(void *usage);
void evv_free_status(void *status);
void evv_free_job(void *job);
void evv_free_event(void *event);

void *evv_cancel_new(void);
void evv_cancel_request(void *cancel);
int evv_cancel_requested(void *cancel);
void evv_cancel_free(void *cancel);

#endif
