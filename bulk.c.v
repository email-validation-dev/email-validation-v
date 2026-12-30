module email_validation

import io

@[params]
pub struct BulkOptions {
pub:
	text                bool    // a file with one address on each line, not a CSV
	column              ?string // the header of the address column. Left out: it is found
	column_index        int     // or its number, from 1
	has_header          ?bool
	start               ?bool   // false: the job waits in 'ready' until bulk_start
	webhook_endpoint_id ?string // the endpoint told when the job ends
	idempotency_key     ?string // your own key for this list: a second run of your program gets the first job
	request_timeout     f64
	cancel              &CancelToken = unsafe { nil }
}

// bulk_create makes a job of a list, up to 100,000 addresses.
pub fn (c &Client) bulk_create(emails []string, options BulkOptions) !BulkJob {
	if options.text {
		return ArgumentError{
			message: 'text is for a file, not for a list.'
		}
	}
	mut kept := []string{}
	mut pointers := []voidptr{}
	for email in emails {
		address := c_text('An address', email)!
		kept << address
		pointers << voidptr(address.str)
	}
	// one more, so that an empty list is a list too: the API refuses it, not we
	pointers << nothing()
	job := c.create(pointers.data, emails.len, nothing(), 0, nothing(), options)!
	kept.clear()
	return job
}

// bulk_create_file makes a job of a file on disk, up to 100 MB. It is read into memory before it is sent.
pub fn (c &Client) bulk_create_file(path string, options BulkOptions) !BulkJob {
	file_path := c_text('The path', path)!
	return c.create(nothing(), 0, nothing(), 0, voidptr(file_path.str), options)
}

// bulk_create_data makes a job of a file you hold in memory.
pub fn (c &Client) bulk_create_data(data []u8, options BulkOptions) !BulkJob {
	mut bytes := data.clone()
	bytes << u8(0) // so that an empty file is a file too
	return c.create(nothing(), 0, bytes.data, data.len, nothing(), options)
}

fn (c &Client) create(emails voidptr, email_count int, data voidptr, len int, path voidptr, options BulkOptions) !BulkJob {
	content_type := c_optional('text', if options.text {
		?string('text/plain')
	} else {
		?string(none)
	})!
	column := c_optional('column', options.column)!
	endpoint := c_optional('webhook_endpoint_id', options.webhook_endpoint_id)!
	idempotency_key := c_optional('idempotency_key', options.idempotency_key)!
	handle := c.opened()!
	problem := nothing()
	out := C.evv_bulk_create(voidptr(c), handle, emails, uint(email_count), data, uint(len),
		path, content_type, i32(options.column_index), column, c_flag(options.has_header),
		c_flag(options.start), endpoint, idempotency_key, options.request_timeout, token_of(options.cancel),
		&problem)
	return take_job(out, problem)
}

fn take_job(out voidptr, problem voidptr) !BulkJob {
	if out == unsafe { nil } {
		return failure(problem)
	}
	job := job_from(out)
	C.evv_free_job(out)
	return job
}

const action_get = 0
const action_start = 1
const action_cancel = 2

fn (c &Client) act(action int, job_id string, options CallOptions) !BulkJob {
	id := c_text('The job id', job_id)!
	handle := c.opened()!
	problem := nothing()
	out := C.evv_bulk_job(voidptr(c), handle, i32(action), voidptr(id.str), options.request_timeout,
		token_of(options.cancel), &problem)
	return take_job(out, problem)
}

// bulk_get reads a job.
pub fn (c &Client) bulk_get(job_id string, options CallOptions) !BulkJob {
	return c.act(action_get, job_id, options)
}

// bulk_start starts a job that waits in 'ready'. It uses credits.
pub fn (c &Client) bulk_start(job_id string, options CallOptions) !BulkJob {
	return c.act(action_start, job_id, options)
}

// bulk_cancel cancels a job. Credits it did not use come back.
pub fn (c &Client) bulk_cancel(job_id string, options CallOptions) !BulkJob {
	return c.act(action_cancel, job_id, options)
}

// ProgressFn gets the job at every look.
pub type ProgressFn = fn (job BulkJob)

@[params]
pub struct WaitOptions {
pub:
	interval        f64 // seconds between two looks, at least 1. 0: 5
	timeout         f64 // seconds after which to give up. 0: never
	on_progress     ProgressFn = unsafe { nil }
	request_timeout f64
	cancel          &CancelToken = unsafe { nil }
}

@[heap]
struct Progress {
	show ProgressFn = unsafe { nil }
}

fn on_job(v voidptr, job voidptr) i32 {
	progress := unsafe { &Progress(v) }
	progress.show(job_from(job))
	return i32(0)
}

// bulk_wait returns when the job is completed, failed, cancelled or expired, or when it is 'ready' with an `error_code`:
// it could not start, and does not go on by itself. Look at the job's status before you read results.
pub fn (c &Client) bulk_wait(job_id string, options WaitOptions) !BulkJob {
	id := c_text('The job id', job_id)!
	progress := &Progress{
		show: options.on_progress
	}
	mut progress_fn := nothing()
	if options.on_progress != unsafe { nil } {
		progress_fn = voidptr(on_job)
	}
	handle := c.opened()!
	problem := nothing()
	out := C.evv_bulk_wait(voidptr(c), handle, voidptr(id.str), options.interval, options.timeout,
		progress_fn, voidptr(progress), options.request_timeout, token_of(options.cancel),
		&problem)
	return take_job(out, problem)
}

@[params]
pub struct ResultsOptions {
pub:
	filter          ?string   // 'all' or one status
	filters         ?[]string // or a list of statuses, at least one
	columns         ?string   // 'original' (the API's default) or 'email_only'
	escape_formulas ?bool     // the API's default is true
	// a part of the file, such as 'bytes=0-1048575'. For another shape than these the call fails with:
	// This download cannot be fetched in parts: use filter "all" (or valid, invalid or unknown alone with
	// escape_formulas false) and columns "original" with a range.
	range           ?string
	request_timeout f64
	cancel          &CancelToken = unsafe { nil }
}

// Filters keeps the texts of a list of statuses while C reads them.
struct Filters {
	texts    []string
	pointers []voidptr
	given    bool
}

fn filters_of(filters ?[]string) !Filters {
	if list := filters {
		mut texts := []string{}
		mut pointers := []voidptr{}
		for status in list {
			text := c_text('A status', status)!
			texts << text
			pointers << voidptr(text.str)
		}
		pointers << nothing()
		return Filters{
			texts:    texts
			pointers: pointers
			given:    true
		}
	}
	return Filters{}
}

fn (f Filters) data() voidptr {
	return if f.given { f.pointers.data } else { nothing() }
}

// bulk_results reads the whole results file, a CSV, into memory.
pub fn (c &Client) bulk_results(job_id string, options ResultsOptions) !string {
	id := c_text('The job id', job_id)!
	filter := c_optional('filter', options.filter)!
	filters := filters_of(options.filters)!
	columns := c_optional('columns', options.columns)!
	range := c_optional('range', options.range)!
	handle := c.opened()!
	size := uint(0)
	problem := nothing()
	out := C.evv_bulk_results(voidptr(c), handle, voidptr(id.str), filter, filters.data(),
		uint(filters.texts.len), columns, c_flag(options.escape_formulas), range, options.request_timeout,
		token_of(options.cancel), voidptr(&size), &problem)
	if out == unsafe { nil } {
		return failure(problem)
	}
	csv := read_bytes(out, int(size)).bytestr()
	C.evv_free_text(out)
	return csv
}

// ResultsStream reads a results file piece by piece. It is an io.Reader.
@[heap]
pub struct ResultsStream {
	client &Client
	cancel &CancelToken = unsafe { nil }
mut:
	handle voidptr
}

// bulk_results_open opens the results file. Close the stream when you are done, also before its end.
pub fn (c &Client) bulk_results_open(job_id string, options ResultsOptions) !&ResultsStream {
	id := c_text('The job id', job_id)!
	filter := c_optional('filter', options.filter)!
	filters := filters_of(options.filters)!
	columns := c_optional('columns', options.columns)!
	range := c_optional('range', options.range)!
	handle := c.opened()!
	problem := nothing()
	out := C.evv_bulk_results_open(voidptr(c), handle, voidptr(id.str), filter, filters.data(),
		uint(filters.texts.len), columns, c_flag(options.escape_formulas), range, options.request_timeout,
		token_of(options.cancel), &problem)
	if out == unsafe { nil } {
		return failure(problem)
	}
	return &ResultsStream{
		client: c
		cancel: options.cancel
		handle: out
	}
}

// read fills buf and returns how many bytes it wrote. At the end of the file it returns io.Eof, and any other error
// means that what you have is not the whole file. After client.close() a stream reads no more.
pub fn (mut s ResultsStream) read(mut buf []u8) !int {
	if s.handle == unsafe { nil } {
		return ArgumentError{
			message: 'The stream is closed.'
		}
	}
	_ = s.client.opened()!
	if buf.len == 0 {
		return 0
	}
	problem := nothing()
	got := C.evv_stream_read(voidptr(s.client), s.handle, buf.data, uint(buf.len), &problem)
	if got < 0 {
		return failure(problem)
	}
	if got == 0 {
		return io.Eof{}
	}
	return int(got)
}

// close ends the download, also before its end and also after client.close().
pub fn (mut s ResultsStream) close() {
	C.evv_stream_close(s.handle)
	s.handle = nothing()
}

@[params]
pub struct DownloadOptions {
pub:
	filter          ?string
	filters         ?[]string
	columns         ?string
	escape_formulas ?bool
	resume          ?bool // false: from the start, not from what an earlier call left
	request_timeout f64
	cancel          &CancelToken = unsafe { nil }
}

// bulk_download writes the results to a file and returns its size. The bytes go into a file of the job's own beside
// `path`, `<path>.<job id>.<shape>.part`, and take the name `path` only when they are complete. After a failure, the
// same call goes on where it stopped, if the API serves this file in parts (see `range` of ResultsOptions), and else starts
// again.
pub fn (c &Client) bulk_download(job_id string, path string, options DownloadOptions) !i64 {
	id := c_text('The job id', job_id)!
	file := c_text('The path', path)!
	filter := c_optional('filter', options.filter)!
	filters := filters_of(options.filters)!
	columns := c_optional('columns', options.columns)!
	handle := c.opened()!
	problem := nothing()
	size := C.evv_bulk_download(voidptr(c), handle, voidptr(id.str), voidptr(file.str), filter,
		filters.data(), uint(filters.texts.len), columns, c_flag(options.escape_formulas), c_flag(options.resume),
		options.request_timeout, token_of(options.cancel), &problem)
	if size < 0 {
		return failure(problem)
	}
	return size
}
