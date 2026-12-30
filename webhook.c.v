module email_validation

// WebhookEvent is a genuine delivery.
pub struct WebhookEvent {
	texts   map[string]string
	numbers map[string]i64
pub:
	event_type ?string // see webhook_events. Answer a newer one with 2xx too
	timestamp  ?string
	body       string // the whole delivery, JSON
}

// text gives a text of the event's data, such as 'job_id' or 'status'.
pub fn (e WebhookEvent) text(name string) ?string {
	if name in e.texts {
		return e.texts[name]
	}
	return none
}

// number gives a whole number of the event's data, such as 'balance' or 'credits_charged'.
pub fn (e WebhookEvent) number(name string) ?i64 {
	if name in e.numbers {
		return e.numbers[name]
	}
	return none
}

@[params]
pub struct WebhookOptions {
pub:
	tolerance f64  // seconds the timestamp may be away from now. 0: 300
	now       ?i64 // seconds since 1970, for your tests
}

// verify_webhook checks that a delivery is ours. `payload` is the raw request body, before any JSON parsing, and the names of
// the headers may be in any case. A delivery that fails is a WebhookError: answer it with 400. Act once on each value of
// the header `webhook-id`: a retry has the same one.
pub fn verify_webhook(payload string, headers map[string]string, secret string, options WebhookOptions) !WebhookEvent {
	mut kept := []string{}
	mut names := []voidptr{}
	mut values := []voidptr{}
	for name, value in headers {
		header_name := c_text('A header', name)!
		header_value := c_text('A header', value)!
		kept << header_name
		kept << header_value
		names << voidptr(header_name.str)
		values << voidptr(header_value.str)
	}
	key := c_text('The webhook secret', secret)!
	mut now := i64(0)
	mut has_now := i32(0)
	if given := options.now {
		now = given
		has_now = i32(1)
	}
	problem := nothing()
	event := C.evv_verify_webhook(voidptr(payload.str), uint(payload.len), names.data, values.data,
		uint(names.len), voidptr(key.str), options.tolerance, has_now, now, &problem)
	kept.clear()
	if event == unsafe { nil } {
		return failure(problem)
	}
	mut texts := map[string]string{}
	mut numbers := map[string]i64{}
	for i in 0 .. int(C.evv_event_size(event)) {
		name := read_text(C.evv_event_key(event, uint(i)))
		len := uint(0)
		text := C.evv_event_text(event, uint(i), voidptr(&len))
		number := i64(0)
		if text != unsafe { nil } {
			texts[name] = read_bytes(text, int(len)).bytestr()
		} else if C.evv_event_number(event, uint(i), voidptr(&number)) != 0 {
			numbers[name] = number
		}
	}
	verified := WebhookEvent{
		texts:      texts
		numbers:    numbers
		event_type: read_optional(C.evv_event_type(event))
		timestamp:  read_optional(C.evv_event_timestamp(event))
		body:       payload
	}
	C.evv_free_event(event)
	return verified
}

// sign_webhook gives the value of the header `webhook-signature` for a delivery of your own, to test your endpoint.
pub fn sign_webhook(id string, timestamp i64, body string, secret string) !string {
	message_id := c_text('The id', id)!
	key := c_text('The webhook secret', secret)!
	problem := nothing()
	p := C.evv_sign_webhook(voidptr(message_id.str), timestamp, voidptr(body.str), uint(body.len),
		voidptr(key.str), &problem)
	if p == unsafe { nil } {
		return failure(problem)
	}
	signature := read_text(p)
	C.evv_free_text(p)
	return signature
}
