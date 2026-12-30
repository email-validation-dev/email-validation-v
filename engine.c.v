module email_validation

// The C SDK this module brings, in c/, and the small layer in glue/ between the two: requests, retries, time limits,
// downloads and signatures are the C SDK's, so what protects your credits is in one place for both.

$if windows {
	$compile_error('email_validation runs on Linux and macOS')
}
$if tinyc {
	$compile_error('email_validation needs GCC or Clang: add `-cc gcc` or `-cc clang` to your v command')
}

#flag -I @VMODROOT/c/include
#flag -I @VMODROOT/c/src
#flag -I @VMODROOT/glue
#flag -DEMAILVAL_WITH_CURL

// libcurl is the system's. A release older than 8.24.0 has known weaknesses and stops the build, unless you say that
// your operating system's own libcurl has its security updates (c/src/curl_floor.h).
$if emailval_curl_vendor_patched ? {
	#flag -DEMAILVAL_CURL_VENDOR_PATCHED
}

#flag @VMODROOT/c/src/alloc.c
#flag @VMODROOT/c/src/json.c
#flag @VMODROOT/c/src/crypto.c
#flag @VMODROOT/c/src/vocabulary.c
#flag @VMODROOT/c/src/errors.c
#flag @VMODROOT/c/src/models.c
#flag @VMODROOT/c/src/client.c
#flag @VMODROOT/c/src/bulk.c
#flag @VMODROOT/c/src/webhooks.c
#flag @VMODROOT/c/src/transport_curl.c
#flag @VMODROOT/glue/ev_glue.c
#flag -lcurl
#flag -lpthread
#flag -lm

#include "ev_glue.h"

@[typedef]
struct C.emailval_error {
	kind            i32
	status          i32
	code            &char
	message         &char
	request_id      &char
	has_retry_after bool
	retry_after     i64
}

@[typedef]
struct C.emailval_nullable_bool {
	has_value bool
	value     bool
}

@[typedef]
struct C.emailval_nullable_int {
	has_value bool
	value     i64
}

@[typedef]
struct C.emailval_count {
	status &char
	count  i64
}

@[typedef]
struct C.emailval_counts {
	items &C.emailval_count
	count uint
}

@[typedef]
struct C.emailval_validation_result {
	email            &char
	status           &char
	reason           &char
	action           &char
	account          &char
	domain           &char
	did_you_mean     &char
	free_email       C.emailval_nullable_bool
	role_account     C.emailval_nullable_bool
	disposable       C.emailval_nullable_bool
	catch_all_domain C.emailval_nullable_bool
	mx_found         C.emailval_nullable_bool
	mx_record        &char
	smtp_provider    &char
	domain_age_days  C.emailval_nullable_int
	processed_at     &char
	credits_used     i64
	request_id       &char
}

@[typedef]
struct C.emailval_credit_lot {
	remaining  i64
	expires_at &char
}

@[typedef]
struct C.emailval_credits {
	balance   i64
	debt      i64
	pending   i64
	lots      &C.emailval_credit_lot
	lot_count uint
}

@[typedef]
struct C.emailval_usage_day {
	date         &char
	credits_used i64
	by_status    C.emailval_counts
}

@[typedef]
struct C.emailval_usage_key {
	key_id       &char
	name         &char
	last4        &char
	credits_used i64
}

@[typedef]
struct C.emailval_usage {
	from               &char
	to                 &char
	group_by           &char
	total_credits_used i64
	total_by_status    C.emailval_counts
	days               &C.emailval_usage_day
	day_count          uint
	keys               &C.emailval_usage_key
	key_count          uint
}

@[typedef]
struct C.emailval_service_status {
	status     &char
	website    &char
	api        &char
	bulk       &char
	sign_in    &char
	payments   &char
	support    &char
	updated_at &char
}

@[typedef]
struct C.emailval_bulk_job {
	id                  &char
	status              &char
	filename            &char
	total_rows          C.emailval_nullable_int
	unique_emails       C.emailval_nullable_int
	duplicates          C.emailval_nullable_int
	syntax_invalid      C.emailval_nullable_int
	local_answered      C.emailval_nullable_int
	processed           i64
	credits_reserved    i64
	credits_charged     i64
	counts              C.emailval_counts
	error_code          &char
	webhook_endpoint_id &char
	created_at          &char
	started_at          &char
	finished_at         &char
	expires_at          &char
}

@[typedef]
struct C.emailval_request {
	method       &char
	url          &char
	header_count uint
	body         &u8
	body_len     uint
	timeout      f64
	transfer     bool
}

fn C.evv_client_new(api_key voidptr, base_url voidptr, timeout f64, max_retries i32, max_retry_wait f64, send voidptr, sleep voidptr, now voidptr, v voidptr, problem &voidptr) voidptr
fn C.evv_client_free(client voidptr)
fn C.evv_client_describe(client voidptr) voidptr

fn C.evv_validate(keep voidptr, client voidptr, email voidptr, ip_address voidptr, timeout i32, fresh i32, request_timeout f64, cancel voidptr, problem &voidptr) voidptr
fn C.evv_credits(keep voidptr, client voidptr, request_timeout f64, cancel voidptr, problem &voidptr) voidptr
fn C.evv_usage(keep voidptr, client voidptr, from voidptr, to voidptr, group_by voidptr, request_timeout f64, cancel voidptr, problem &voidptr) voidptr
fn C.evv_status(keep voidptr, client voidptr, request_timeout f64, cancel voidptr, problem &voidptr) voidptr

fn C.evv_bulk_create(keep voidptr, client voidptr, emails voidptr, email_count uint, file voidptr, file_len uint, file_path voidptr, content_type voidptr, column_index i32, column_name voidptr, has_header i32, start i32, webhook_endpoint_id voidptr, idempotency_key voidptr, request_timeout f64, cancel voidptr, problem &voidptr) voidptr
fn C.evv_bulk_job(keep voidptr, client voidptr, action i32, job_id voidptr, request_timeout f64, cancel voidptr, problem &voidptr) voidptr
fn C.evv_bulk_wait(keep voidptr, client voidptr, job_id voidptr, interval f64, timeout f64, on_progress voidptr, v voidptr, request_timeout f64, cancel voidptr, problem &voidptr) voidptr
fn C.evv_bulk_results(keep voidptr, client voidptr, job_id voidptr, filter voidptr, filters voidptr, filter_count uint, columns voidptr, escape_formulas i32, range voidptr, request_timeout f64, cancel voidptr, len voidptr, problem &voidptr) voidptr
fn C.evv_bulk_results_open(keep voidptr, client voidptr, job_id voidptr, filter voidptr, filters voidptr, filter_count uint, columns voidptr, escape_formulas i32, range voidptr, request_timeout f64, cancel voidptr, problem &voidptr) voidptr
fn C.evv_stream_read(keep voidptr, stream voidptr, buf voidptr, size uint, problem &voidptr) i64
fn C.evv_stream_close(stream voidptr)
fn C.evv_bulk_download(keep voidptr, client voidptr, job_id voidptr, path voidptr, filter voidptr, filters voidptr, filter_count uint, columns voidptr, escape_formulas i32, resume i32, request_timeout f64, cancel voidptr, problem &voidptr) i64

fn C.evv_from_json(what i32, json voidptr, len uint, problem &voidptr) voidptr

fn C.evv_verify_webhook(payload voidptr, len uint, names voidptr, values voidptr, count uint, secret voidptr, tolerance f64, has_now i32, now i64, problem &voidptr) voidptr
fn C.evv_sign_webhook(msg_id voidptr, timestamp i64, payload voidptr, len uint, secret voidptr, problem &voidptr) voidptr
fn C.evv_event_type(event voidptr) voidptr
fn C.evv_event_timestamp(event voidptr) voidptr
fn C.evv_event_size(event voidptr) uint
fn C.evv_event_key(event voidptr, index uint) voidptr
fn C.evv_event_text(event voidptr, index uint, len voidptr) voidptr
fn C.evv_event_number(event voidptr, index uint, number voidptr) i32

fn C.evv_header_name(request voidptr, index uint) voidptr
fn C.evv_header_value(request voidptr, index uint) voidptr
fn C.evv_request_cancelled(request voidptr) i32
fn C.evv_answer_header(answer voidptr, name voidptr, name_len uint, value voidptr, value_len uint) i32
fn C.evv_answer(answer voidptr, status i32, body voidptr, len uint) i32

fn C.evv_free_text(text voidptr)
fn C.evv_free_error(problem voidptr)
fn C.evv_free_result(result voidptr)
fn C.evv_free_credits(credits voidptr)
fn C.evv_free_usage(usage voidptr)
fn C.evv_free_status(status voidptr)
fn C.evv_free_job(job voidptr)
fn C.evv_free_event(event voidptr)

fn C.evv_cancel_new() voidptr
fn C.evv_cancel_request(cancel voidptr)
fn C.evv_cancel_requested(cancel voidptr) i32
fn C.evv_cancel_free(cancel voidptr)

fn nothing() voidptr {
	return unsafe { nil }
}

// read_text copies a text of the C SDK. No text is ''.
fn read_text(p voidptr) string {
	if p == unsafe { nil } {
		return ''
	}
	return unsafe { cstring_to_vstring(&char(p)) }
}

// read_optional copies a text that may be missing.
fn read_optional(p voidptr) ?string {
	if p == unsafe { nil } {
		return none
	}
	return read_text(p)
}

fn read_bytes(p voidptr, len int) []u8 {
	mut out := []u8{len: len}
	if len > 0 {
		unsafe { vmemcpy(out.data, p, len) }
	}
	return out
}

// c_text gives a copy that ends in a zero byte, as C needs. A text with a zero byte inside would arrive cut short, and
// another address would be checked: it is refused.
fn c_text(name string, value string) !string {
	for c in value {
		if c == 0 {
			return ArgumentError{
				message: '${name} holds a zero byte.'
			}
		}
	}
	return value.clone()
}

fn c_optional(name string, value ?string) !voidptr {
	if given := value {
		kept := c_text(name, given)!
		return voidptr(kept.str)
	}
	return nothing()
}

// c_flag: 1 yes, 0 no, -1 not given (then nothing is sent, and the API decides).
fn c_flag(value ?bool) i32 {
	if given := value {
		return if given { i32(1) } else { i32(0) }
	}
	return i32(-1)
}
