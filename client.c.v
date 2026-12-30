module email_validation

// Header is one header of a request or an answer.
pub struct Header {
pub:
	name  string
	value string
}

// Request is one attempt the SDK asks your own `send` to make. Never log its headers: they hold the API key.
pub struct Request {
	handle voidptr
pub:
	method   string
	url      string
	headers  []Header
	body     []u8 // empty: send no body
	timeout  f64  // seconds
	transfer bool // true: `timeout` is the longest wait without a byte. false: it bounds the whole attempt
}

// str hides the headers and the body.
pub fn (r Request) str() string {
	return '${r.method} ${r.url} (headers and body hidden)'
}

// cancelled is true once the call's token was cancelled: stop then. Ask it only while your `send` runs: when that has
// returned, the request is gone.
pub fn (r Request) cancelled() bool {
	return C.evv_request_cancelled(r.handle) != 0
}

// Response is what your own `send` answers with, whatever its status is.
pub struct Response {
pub:
	status  int
	headers []Header
	body    []u8
}

// TransportTimeout is what your own `send` returns when its time is up. Any other error means: no connection.
pub struct TransportTimeout {
	Error
}

pub fn (e TransportTimeout) msg() string {
	return 'timed out'
}

// SendFn sends one request and returns the answer. It must not follow a redirect, and must never send a request a
// second time by itself: a check sent twice may be charged twice.
pub type SendFn = fn (request Request) !Response

type SleepFn = fn (seconds f64)

type NowFn = fn () f64

// ClientOptions: leave out what you do not need.
@[params]
pub struct ClientOptions {
pub:
	base_url       string = default_base_url // eu_base_url for EU data residency
	timeout        f64    = 30.0             // seconds for each attempt
	max_retries    int    = 2                // after the first attempt
	max_retry_wait f64    = 10.0             // seconds: a longer Retry-After is returned to you instead
	send           SendFn = unsafe { nil }     // your own HTTP client
}

// Client calls the API. Make one and share it, also between threads.
@[heap]
pub struct Client {
	send  SendFn  = unsafe { nil }
	sleep SleepFn = unsafe { nil }
	now   NowFn   = unsafe { nil }
mut:
	handle voidptr
}

// Clock is for the tests: they record the waits, and nobody sleeps.
struct Clock {
	sleep SleepFn = unsafe { nil }
	now   NowFn   = unsafe { nil }
}

// new_client makes a client. Keep the API key on your server, and read it from the environment.
pub fn new_client(api_key string, options ClientOptions) !&Client {
	return connect(api_key, options, Clock{})
}

fn connect(api_key string, options ClientOptions, clock Clock) !&Client {
	key := c_text('The API key', api_key)!
	base_url := c_text('base_url', options.base_url)!
	mut client := &Client{
		send:  options.send
		sleep: clock.sleep
		now:   clock.now
	}
	mut send_fn := nothing()
	if options.send != unsafe { nil } {
		send_fn = voidptr(on_send)
	}
	mut sleep_fn := nothing()
	mut now_fn := nothing()
	if clock.sleep != unsafe { nil } && clock.now != unsafe { nil } {
		sleep_fn = voidptr(on_sleep)
		now_fn = voidptr(on_now)
	}
	problem := nothing()
	handle := C.evv_client_new(voidptr(key.str), voidptr(base_url.str), options.timeout,
		i32(options.max_retries), options.max_retry_wait, send_fn, sleep_fn, now_fn, voidptr(client),
		&problem)
	if handle == unsafe { nil } {
		return failure(problem)
	}
	client.handle = handle
	return client
}

// close frees the client. No call may be running, and every later one fails with "The client is closed." An open results
// stream reads no more either, and you still close it.
pub fn (mut c Client) close() {
	C.evv_client_free(c.handle)
	c.handle = nothing()
}

// str never holds the API key.
pub fn (c &Client) str() string {
	if c.handle == unsafe { nil } {
		return 'email_validation.Client (closed)'
	}
	p := C.evv_client_describe(c.handle)
	description := read_text(p)
	C.evv_free_text(p)
	return description
}

fn (c &Client) opened() !voidptr {
	if c.handle == unsafe { nil } {
		return ArgumentError{
			message: 'The client is closed.'
		}
	}
	return c.handle
}

fn on_sleep(v voidptr, seconds f64) i32 {
	client := unsafe { &Client(v) }
	client.sleep(seconds)
	return i32(0)
}

fn on_now(v voidptr) f64 {
	client := unsafe { &Client(v) }
	return client.now()
}

const transport_connection = i32(-1)
const transport_timeout = i32(-2)
const transport_no_memory = i32(-4)

// on_send is called by the C SDK, on the thread of the call, for each attempt.
fn on_send(v voidptr, request voidptr, answer voidptr) i32 {
	client := unsafe { &Client(v) }
	response := client.send(request_from(request)) or {
		if err is TransportTimeout {
			return transport_timeout
		}
		return transport_connection
	}
	for h in response.headers {
		if C.evv_answer_header(answer, voidptr(h.name.str), uint(h.name.len), voidptr(h.value.str),
			uint(h.value.len)) != 0 {
			return transport_no_memory
		}
	}
	return C.evv_answer(answer, i32(response.status), response.body.data, uint(response.body.len))
}

fn request_from(p voidptr) Request {
	r := unsafe { &C.emailval_request(p) }
	mut headers := []Header{}
	for i in 0 .. int(r.header_count) {
		headers << Header{
			name:  read_text(C.evv_header_name(p, uint(i)))
			value: read_text(C.evv_header_value(p, uint(i)))
		}
	}
	return Request{
		handle:   p
		method:   read_text(r.method)
		url:      read_text(r.url)
		headers:  headers
		body:     read_bytes(r.body, int(r.body_len))
		timeout:  r.timeout
		transfer: r.transfer
	}
}

// CancelToken stops a call from another thread: the request or the wait ends at once with the code `aborted`, and
// nothing is sent again. A token stays cancelled, so make a new one for each call or group of calls.
@[heap]
pub struct CancelToken {
mut:
	handle voidptr
}

pub fn new_cancel_token() &CancelToken {
	return &CancelToken{
		handle: C.evv_cancel_new()
	}
}

pub fn (t &CancelToken) cancel() {
	if t.handle != unsafe { nil } {
		C.evv_cancel_request(t.handle)
	}
}

pub fn (t &CancelToken) is_cancelled() bool {
	return t.handle != unsafe { nil } && C.evv_cancel_requested(t.handle) != 0
}

// close frees the token. No call may be using it, but a results stream that is open may.
pub fn (mut t CancelToken) close() {
	C.evv_cancel_free(t.handle)
	t.handle = nothing()
}

fn token_of(cancel &CancelToken) voidptr {
	if voidptr(cancel) == unsafe { nil } {
		return nothing()
	}
	return cancel.handle
}

// CallOptions: every call takes these two, some beside their own.
@[params]
pub struct CallOptions {
pub:
	request_timeout f64 // seconds for each attempt of this call. 0: the client's
	cancel          &CancelToken = unsafe { nil }
}

@[params]
pub struct ValidateOptions {
pub:
	ip_address      ?string // the IP address of the person who gave you the address
	timeout         int     // seconds the API may spend, 5 to 15. 0: the API's default
	fresh           ?bool   // true: check again instead of reusing a recent result
	request_timeout f64
	cancel          &CancelToken = unsafe { nil }
}

// validate checks one address. It is sent in a POST body, never in a URL.
pub fn (c &Client) validate(email string, options ValidateOptions) !ValidationResult {
	address := c_text('The address', email)!
	ip_address := c_optional('ip_address', options.ip_address)!
	handle := c.opened()!
	problem := nothing()
	out := C.evv_validate(voidptr(c), handle, voidptr(address.str), ip_address, i32(options.timeout),
		c_flag(options.fresh), options.request_timeout, token_of(options.cancel), &problem)
	if out == unsafe { nil } {
		return failure(problem)
	}
	result := result_from(out)
	C.evv_free_result(out)
	return result
}

// credits reads the balance.
pub fn (c &Client) credits(options CallOptions) !Credits {
	handle := c.opened()!
	problem := nothing()
	out := C.evv_credits(voidptr(c), handle, options.request_timeout, token_of(options.cancel),
		&problem)
	if out == unsafe { nil } {
		return failure(problem)
	}
	credits := credits_from(out)
	C.evv_free_credits(out)
	return credits
}

@[params]
pub struct UsageOptions {
pub:
	from            ?string // YYYY-MM-DD, UTC
	to              ?string
	group_by        ?string // 'day' (the API's default) or 'key'
	request_timeout f64
	cancel          &CancelToken = unsafe { nil }
}

// usage reads the credits used, by day or by API key.
pub fn (c &Client) usage(options UsageOptions) !Usage {
	from := c_optional('from', options.from)!
	to := c_optional('to', options.to)!
	group_by := c_optional('group_by', options.group_by)!
	handle := c.opened()!
	problem := nothing()
	out := C.evv_usage(voidptr(c), handle, from, to, group_by, options.request_timeout,
		token_of(options.cancel), &problem)
	if out == unsafe { nil } {
		return failure(problem)
	}
	usage := usage_from(out)
	C.evv_free_usage(out)
	return usage
}

// service_status reads whether the service is up. It is free.
pub fn (c &Client) service_status(options CallOptions) !ServiceStatus {
	handle := c.opened()!
	problem := nothing()
	out := C.evv_status(voidptr(c), handle, options.request_timeout, token_of(options.cancel),
		&problem)
	if out == unsafe { nil } {
		return failure(problem)
	}
	status := status_from(out)
	C.evv_free_status(out)
	return status
}
