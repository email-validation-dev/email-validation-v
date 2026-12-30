module email_validation

// ErrorKind says what went wrong. Match on it or on `error_code`, never on the message.
pub enum ErrorKind {
	email_validation     // an answer that is not what the API sends
	invalid_request      // 400, 411, 413 and other 4xx, or a malformed job id before any request
	authentication       // 401
	insufficient_credits // 402, nothing was charged
	permission_denied    // 403
	not_found            // 404
	conflict             // 409
	rate_limit           // 429
	service_unavailable  // 503
	server               // 500, other 5xx, a redirect
	connection           // no answer: connection_error, timeout or aborted
}

// ApiError is the failure of a call. It never holds the API key, a request body or a checked address.
pub struct ApiError {
	Error
pub:
	kind        ErrorKind
	status      int     // the HTTP status, 0 when no answer arrived
	error_code  string  // the API's own code, or connection_error, timeout, unexpected_response, aborted
	message     string  // for people: it may change
	request_id  ?string // quote it to support
	retry_after ?i64    // seconds
}

// msg gives the message with the code and the request id.
pub fn (e ApiError) msg() string {
	id := e.request_id or { '' }
	quoted := if id == '' { '' } else { ', request ${id}' }
	return '${e.message} (${e.error_code}${quoted})'
}

// code gives the HTTP status, 0 when no answer arrived.
pub fn (e ApiError) code() int {
	return e.status
}

// ArgumentError is an argument or option refused before anything was sent.
pub struct ArgumentError {
	Error
pub:
	message string
}

pub fn (e ArgumentError) msg() string {
	return e.message
}

// WebhookError is a delivery that is not genuine, too old or not readable: answer it with 400.
pub struct WebhookError {
	Error
pub:
	message string
}

pub fn (e WebhookError) msg() string {
	return e.message
}

const c_argument = 1
const c_no_memory = 2
const c_webhook = 3

fn kind_from(kind int) ErrorKind {
	return match kind {
		11 { ErrorKind.invalid_request }
		12 { ErrorKind.authentication }
		13 { ErrorKind.insufficient_credits }
		14 { ErrorKind.permission_denied }
		15 { ErrorKind.not_found }
		16 { ErrorKind.conflict }
		17 { ErrorKind.rate_limit }
		18 { ErrorKind.service_unavailable }
		19 { ErrorKind.server }
		20 { ErrorKind.connection }
		else { ErrorKind.email_validation }
	}
}

// failure makes a V error of the C SDK's, and frees that one.
fn failure(problem voidptr) IError {
	if problem == unsafe { nil } {
		return error('email_validation: out of memory')
	}
	e := unsafe { &C.emailval_error(problem) }
	kind := int(e.kind)
	message := read_text(e.message)
	mut retry_after := ?i64(none)
	if e.has_retry_after {
		retry_after = e.retry_after
	}
	api_error := ApiError{
		kind:        kind_from(kind)
		status:      int(e.status)
		error_code:  read_text(e.code)
		message:     message
		request_id:  read_optional(e.request_id)
		retry_after: retry_after
	}
	C.evv_free_error(problem)
	if kind == c_argument {
		return IError(ArgumentError{
			message: message
		})
	}
	if kind == c_no_memory {
		return error('email_validation: out of memory')
	}
	if kind == c_webhook {
		return IError(WebhookError{
			message: message
		})
	}
	return IError(api_error)
}
