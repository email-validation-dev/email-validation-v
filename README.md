# email-validation.org V SDK

Official V client for the [email-validation.org](https://email-validation.org) API: validate single addresses, read
credits, usage and service status, run bulk jobs and verify webhook signatures. Calls return `!T`, answers are structs,
and a fact the check did not find out is `none`. For V 0.5.3, compiled with gcc on Linux (x86-64), where its tests ran
against a server on the same machine. Not run yet: clang, macOS, other systems and the real API. Windows is not
supported.

It is a typed layer over our C SDK, whose sources come with the module and are compiled with your program. They do the
requests, the retries, the downloads and the signatures, over the system's libcurl.

Documentation: https://email-validation.org/docs/sdks/v/

## Install

```sh
v install --git https://github.com/email-validation-dev/email-validation-v
```

You also need a C compiler, gcc or clang, and libcurl with its headers (on Ubuntu `libcurl4-openssl-dev`). V's own
compiler tcc cannot build the C sources, so name the other one:

```text
# with the libcurl that comes with Linux: v -cc gcc -d emailval_curl_vendor_patched run app.v
v -cc gcc run app.v
```

The build stops on a libcurl older than 8.24.0. An operating system's own libcurl often keeps an older version number
while its vendor backports the security fixes: with the vendor's security updates installed, add
`-d emailval_curl_vendor_patched`. The libcurl loaded at run time is checked again, and `new_client` fails on one that is
too old.

## Quick start

```v
module main

import email_validation as ev
import os

fn main() {
	mut client := ev.new_client(os.getenv('EV_API_KEY'))!
	defer {
		client.close()
	}
	result := client.validate('accepted@sandbox.email-validation.org')!
	println('${result.status} ${result.reason} ${result.action}') // valid accepted send
}
```

Every result has one of five statuses: `valid`, `invalid`, `catch_all`, `unknown` or `disposable`. Addresses at
`sandbox.email-validation.org` are free and answer with the reason in their local part (`ev.sandbox_address`).

Keep the API key on your server: read it from the environment, never put it in a web page or in an app you ship.

The examples below import `email_validation as ev`, and `io`, `os` or `time` where they name them. `client` is the client
above and `job_id` a job's id.

## Client options

```v
mut eu := ev.new_client(os.getenv('EV_API_KEY'),
	base_url:       ev.eu_base_url // default: ev.default_base_url
	timeout:        30             // seconds for each attempt
	max_retries:    2              // after the first attempt
	max_retry_wait: 10             // seconds, the longest wait before a retry it accepts
)!
println(eu.credits()!.balance)
eu.close()
```

- `base_url`: `https://api.email-validation.org`, or `eu_base_url` (`https://api-eu.email-validation.org`) for EU data
  residency: the same API, with addresses validated and stored in the EU. Only `https://` (plain `http://` to
  `localhost`, `127.0.0.1` or `[::1]` for local testing).
- `timeout`, `max_retries` and `max_retry_wait`: see "Retries, timeouts and cancellation".
- `send`: your own HTTP client (see "Bring your own HTTP client").

Build the client once and share it, also between threads. A missing or malformed key, a base URL that is not allowed or a
timeout that is not positive is an `ArgumentError`. `close` frees the client: call it when no call is running.

## Validate an address

```v
result := client.validate('accepted@sandbox.email-validation.org',
	ip_address: '203.0.113.7' // the sign-up's IP
	timeout:    10            // seconds the API may spend (5 to 15)
)!

message := match result.action {
	'remove' {
		if other := result.did_you_mean {
			'refuse, did you mean ${other}?'
		} else {
			'refuse: ${result.reason}'
		}
	}
	'send', 'send_with_caution' {
		'accept'
	}
	else {
		'no answer for now: accept, and check again later'
	}
}
println(message)
```

The address is always sent in a POST body, never in a URL. `timeout` is the time the API may spend; keep the client's own
`timeout` a few seconds above it. `fresh: true` checks the address again instead of reusing a recent result. Statuses,
reasons and actions are strings, so a word newer than this SDK reaches you as it is: keep the `else`.

## Credits, usage and status

```v
credits := client.credits()!
println(credits.balance) // also debt, pending and lots

december := client.usage(from: '2026-12-01', to: '2026-12-15')!
for day in december.days {
	println('${day.date} ${day.credits_used}')
}

by_key := client.usage(group_by: 'key')!
for key in by_key.keys {
	println('${key.key_id} ${key.credits_used}')
}

service := client.service_status()!
println(service.status) // operational, degraded or outage
```

`usage` covers the last 90 days at most. Every answer has `to_json()`, and `validation_result_from_json` and its siblings
read it back.

## Bulk jobs

```v
job := client.bulk_create(['accepted@sandbox.email-validation.org', 'catch_all@sandbox.email-validation.org'])!
finished := client.bulk_wait(job.id,
	on_progress: fn (now ev.BulkJob) {
		println(now.processed)
	}
)!

if finished.status == 'completed' {
	// all rows: mail only the rows whose ev_action is "send"
	csv := client.bulk_results(finished.id)!
	println(csv)
} else {
	// failed, cancelled or expired; or still ready: it could not start, e.g. insufficient_credits
	// (buy credits, then client.bulk_start(finished.id))
	reason := finished.error_code or { '-' }
	eprintln('job ${finished.id}: ${finished.status} (${reason})')
	exit(1)
}
```

Each block creates one job: copy one of them, not several (every create is a new job, and a job that starts uses
credits). Or from a file, reviewed before it starts:

```v
mut job := client.bulk_create_file('customers.csv', column: 'email', start: false)!

// the job is analyzed first, and a start before it is ready answers 409: ask until it is ready
for look := 0; job.status == 'analyzing' && look < 120; look++ {
	time.sleep(5 * time.second)
	job = client.bulk_get(job.id)!
}
if job.status != 'ready' {
	return error('not ready: ${job.status}')
}
println('${job.id}: ${job.unique_emails or { 0 }} addresses to check')
```

Stop here and look at the number: nothing has started, and nothing is charged yet. Starting a list of your own spends
credits, at most one for each address counted. To start it, use the id printed above:

```v
id := 'job_3Fv8QpL2xM7nC1rT9kW4yB' // the id printed above
client.bulk_start(id)!
finished := client.bulk_wait(id)!
println(finished.status)
```

`bulk_create` takes up to 100,000 addresses, `bulk_create_file` a CSV file up to 100 MB and `bulk_create_data` a file you
hold in memory; `text: true` means one address on each line. A file is read into memory before it is sent.
`idempotency_key` keeps a list from being checked twice (see "Retries, timeouts and cancellation").

`bulk_wait` returns when the job is `completed`, `failed`, `cancelled` or `expired`, or when it is still `ready` with an
`error_code`: it could not start, for example `insufficient_credits`, and does not go on by itself. Look at the job's
`status` before you read results. It asks every `interval` seconds (default 5, at least 1); `timeout` gives up earlier.
Also: `bulk_get` and `bulk_cancel`.

`bulk_results` gives a small file whole. Write a large one to disk:

```v
size := client.bulk_download(job_id, 'results.csv')!
println('${size} bytes')
```

The bytes go into a file of the job's own beside it, which takes your name only when it is complete. After a failure,
the same call goes on where it stopped if the file is served in parts: filter `'all'` (or `valid`, `invalid` or
`unknown` alone with `escape_formulas: false`) and columns `'original'`. Any other shape starts again. `resume: false`
always starts again. Or read it piece by piece:

```v
mut stream := client.bulk_results_open(job_id)!
defer {
	stream.close()
}
mut buf := []u8{len: 65536}
for {
	n := stream.read(mut buf) or {
		if err is io.Eof {
			break
		}
		return err // the file is not whole
	}
	print(buf[..n].bytestr())
}
```

`filter` is `'all'` or one status, `filters` a list with at least one, `columns` is `'original'` or `'email_only'`, and
`escape_formulas` is `true` unless you say otherwise. `range` (`'bytes=0-1048575'`) reads a part of the file; a file
that is not served in parts is an `.invalid_request` in place of the whole file.

## Handle errors

```v
fn check(client &ev.Client, email string) string {
	result := client.validate(email) or {
		if err is ev.ApiError {
			if err.error_code == 'key_daily_cap' {
				return "the key's daily cap is used: wait until 00:00 UTC or raise it"
			}
			return match err.kind {
				.insufficient_credits { 'buy credits; nothing was charged' }
				.rate_limit { 'try again in ${err.retry_after or { 60 }} seconds' }
				.connection { 'no answer: ${err.error_code}' } // timeout or connection_error
				else { err.msg() }
			}
		}
		return err.msg() // an ev.ArgumentError: nothing was sent
	}
	return result.status
}
```

An `ApiError` has `kind`, `message`, `status` (0 when no answer arrived), `error_code`, `request_id` (quote it to support)
and `retry_after` in seconds. Match on the kind or the code, never on the message.

Kinds: `.invalid_request` (400, 411, 413 and other 4xx, a malformed job id before any request), `.authentication` (401),
`.insufficient_credits` (402), `.permission_denied` (403), `.not_found` (404), `.conflict` (409), `.rate_limit` (429),
`.service_unavailable` (503), `.server` (500, other 5xx, a redirect), `.connection` (no answer: `connection_error`,
`timeout` or `aborted`) and `.email_validation` (an answer that is not what the API sends). A wrong argument, such as an
empty list of filters, is an `ArgumentError` before any request.

## Retries, timeouts and cancellation

- The API's `429` and `503` answers are never charged, so they are retried for every call (except `key_daily_cap`, which
  resets the next day), after their `Retry-After` or else a backoff with jitter (about 0.5 s, 1 s, 2 s, ...), at most
  `max_retries` times and only when the wait is at most `max_retry_wait`.
- A `429` or `503` of something in between (a proxy, a gateway) does not say whether the API got the request: after it
  only a read, and a list with its `Idempotency-Key`, are sent again.
- A call that got no answer (network failure or timeout) is retried only when it is a read (GET) or creates a job. A
  validation, a bulk start or cancel may already have been charged or applied, so it is never sent twice.
- Nothing else is retried.
- A call that creates a job sends an `Idempotency-Key`, the same on every attempt, so a list whose answer was lost is sent
  again and still makes one job, charged once. That key is random and ends with the call. **If your program may run
  twice** (a cron job, a queue, a restart), pass your own `idempotency_key`, the same for the same list, such as the
  SHA-256 of the file: within 24 hours the API answers with the first job, also when that one failed or was canceled. The
  API does not compare the content: another list of the same size under the same key gets the first job. The same key
  with another size, type or option is a `.conflict`. A conflict with a `retry_after` means the first upload is still
  being stored: look for its job before you send the list without that key.
- An upload that still ends in a timeout, a connection error or a cancellation may have created the job (and, unless
  `start` was `false`, charged it). Call it again with the same key of your own. Without one, before you create it again,
  look under **Bulk lists** in the dashboard (`/app/bulk/`, where an API job is an "Untitled list" with its upload time).
  A webhook cannot tell you: an API job sends `bulk.completed` or `bulk.failed` only to the endpoint passed as
  `webhook_endpoint_id`, and only when it ends.
- `timeout` (default 30 s) bounds each attempt of a JSON call as a whole. For a file upload and a results download it is
  the longest wait without a byte. `request_timeout` sets it for one call.
- `cancel` takes a token that another thread can cancel: the request or the wait stops at once, with the code `aborted`,
  and nothing is retried after it.

```v
mut token := ev.new_cancel_token()
spawn fn [token] () {
	time.sleep(5 * time.second)
	token.cancel()
}()
credits := client.credits(cancel: token, request_timeout: 10)!
println(credits.balance)
```

## Verify webhooks

```v
// receive takes the raw body, before any JSON parsing, and gives the HTTP status to answer with
fn receive(body string, headers map[string]string) int {
	secret := os.getenv('EV_WEBHOOK_SECRET')
	event := ev.verify_webhook(body, headers, secret) or { return 400 }
	match event.event_type or { '' } {
		'bulk.completed', 'bulk.failed' {
			println(event.text('job_id') or { '' })
		}
		'credits.low' {
			println('credits left: ${event.number('balance') or { 0 }}')
		}
		else {} // "Send test" in the dashboard, or a newer event
	}
	return 204
}
```

The header names may be in any case. A delivery that fails is a `WebhookError`; the timestamp may be at most `tolerance`
seconds (default 300) from now. `event.body` is the whole delivery. Retries reuse the `webhook-id` header: act on each id
once, and answer 2xx quickly. `sign_webhook(id, timestamp, body, secret)` signs a body to test your endpoint locally.

## Constants

```v
println(ev.statuses) // ['valid', 'invalid', 'catch_all', 'unknown', 'disposable']
println(ev.reasons.len)
println(ev.sandbox_address('catch_all')) // the test address that answers catch_all
```

Also `actions`, `job_statuses`, `ended_job_statuses`, `reasons_by_status`, `smtp_providers`, `error_codes`,
`client_error_codes` and `webhook_events`, and `default_base_url`, `eu_base_url` and `sandbox_domain`.

## Bring your own HTTP client

`send` takes a function that sends one request. For your tests, one that sends nothing:

```v
mut offline := ev.new_client('test',
	send: fn (request ev.Request) !ev.Response {
		return ev.Response{
			status: 200
			body:   '{"balance":5,"debt":0,"pending":0,"lots":[]}'.bytes()
		}
	}
)!
println(offline.credits()!.balance) // 5
offline.close()
```

A `send` of your own must not follow a redirect: the key must not travel to another host. It must never send a request
again by itself: a validation sent twice may be charged twice. It keeps to `request.timeout`, returns
`ev.TransportTimeout{}` when that is over, and any other error for "no connection". It passes the answer's headers on,
`Content-Type` above all: results without it are refused. `request.cancelled()` says when to stop; ask it only while your
function runs. Never log `request.headers`, which hold the key. libcurl is linked all the same.

## Take it out again

Remove the calls, then the module (`v remove email_validation`) and the two environment variables. Delete the API key in
the dashboard, and the webhook endpoint if you made one. The SDK keeps nothing else, but for a `.part` file of a download
that never ended.

## Privacy

The API key travels only in the `Authorization` header: never in a URL, a log line, an error message, or the text form of
the client. Checked addresses and file contents are never in an error of the SDK. The SDK writes nothing to stdout or
stderr and has no telemetry.

## Licence

MIT, see LICENSE.
