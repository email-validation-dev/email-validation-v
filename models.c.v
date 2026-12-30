module email_validation

// ValidationResult is the answer for one address. `none` is a fact the check did not find out.
pub struct ValidationResult {
pub:
	email            string
	status           string // see statuses
	reason           string // see reasons
	action           string // see actions: decide by this one, not by the status alone
	account          ?string
	domain           ?string
	did_you_mean     ?string
	free_email       ?bool
	role_account     ?bool
	disposable       ?bool
	catch_all_domain ?bool
	mx_found         ?bool
	mx_record        ?string
	smtp_provider    ?string
	domain_age_days  ?i64
	processed_at     string // a reused result keeps the time of its check
	credits_used     i64    // 0 or 1
	request_id       string // quote it to support
}

pub struct CreditLot {
pub:
	remaining  i64
	expires_at string
}

pub struct Credits {
pub:
	balance i64
	debt    i64
	pending i64
	lots    []CreditLot // the first to expire comes first
}

pub struct UsageDay {
pub:
	date         string
	credits_used i64
	by_status    map[string]i64
}

pub struct UsageKey {
pub:
	key_id       string
	name         ?string // none for a deleted key
	last4        string
	credits_used i64
}

pub struct Usage {
pub:
	from               string
	to                 string
	group_by           string // 'day' fills days, 'key' fills keys
	total_credits_used i64
	total_by_status    map[string]i64
	days               []UsageDay
	keys               []UsageKey
}

// ServiceStatus: each is operational, degraded or outage.
pub struct ServiceStatus {
pub:
	status     string
	website    string
	api        string
	bulk       string
	sign_in    string
	payments   string
	support    string
	updated_at string
}

pub struct BulkJob {
pub:
	id                  string
	status              string // see job_statuses
	filename            ?string
	total_rows          ?i64
	unique_emails       ?i64
	duplicates          ?i64
	syntax_invalid      ?i64
	local_answered      ?i64
	processed           i64
	credits_reserved    i64
	credits_charged     i64
	counts              map[string]i64
	error_code          ?string // why a job failed, or waits in 'ready'
	webhook_endpoint_id ?string
	created_at          string
	started_at          ?string
	finished_at         ?string
	expires_at          ?string
}

// has_ended is true for a job that does not change any more. Only a 'completed' one has results.
pub fn (j BulkJob) has_ended() bool {
	return j.status in ended_job_statuses
}

fn read_bool(value C.emailval_nullable_bool) ?bool {
	if value.has_value {
		return value.value
	}
	return none
}

fn read_int(value C.emailval_nullable_int) ?i64 {
	if value.has_value {
		return value.value
	}
	return none
}

fn read_counts(counts C.emailval_counts) map[string]i64 {
	mut out := map[string]i64{}
	for i in 0 .. int(counts.count) {
		item := unsafe { counts.items[i] }
		out[read_text(item.status)] = item.count
	}
	return out
}

fn result_from(p voidptr) ValidationResult {
	r := unsafe { &C.emailval_validation_result(p) }
	return ValidationResult{
		email:            read_text(r.email)
		status:           read_text(r.status)
		reason:           read_text(r.reason)
		action:           read_text(r.action)
		account:          read_optional(r.account)
		domain:           read_optional(r.domain)
		did_you_mean:     read_optional(r.did_you_mean)
		free_email:       read_bool(r.free_email)
		role_account:     read_bool(r.role_account)
		disposable:       read_bool(r.disposable)
		catch_all_domain: read_bool(r.catch_all_domain)
		mx_found:         read_bool(r.mx_found)
		mx_record:        read_optional(r.mx_record)
		smtp_provider:    read_optional(r.smtp_provider)
		domain_age_days:  read_int(r.domain_age_days)
		processed_at:     read_text(r.processed_at)
		credits_used:     r.credits_used
		request_id:       read_text(r.request_id)
	}
}

fn credits_from(p voidptr) Credits {
	c := unsafe { &C.emailval_credits(p) }
	mut lots := []CreditLot{}
	for i in 0 .. int(c.lot_count) {
		lot := unsafe { c.lots[i] }
		lots << CreditLot{
			remaining:  lot.remaining
			expires_at: read_text(lot.expires_at)
		}
	}
	return Credits{
		balance: c.balance
		debt:    c.debt
		pending: c.pending
		lots:    lots
	}
}

fn usage_from(p voidptr) Usage {
	u := unsafe { &C.emailval_usage(p) }
	mut days := []UsageDay{}
	for i in 0 .. int(u.day_count) {
		day := unsafe { u.days[i] }
		days << UsageDay{
			date:         read_text(day.date)
			credits_used: day.credits_used
			by_status:    read_counts(day.by_status)
		}
	}
	mut keys := []UsageKey{}
	for i in 0 .. int(u.key_count) {
		key := unsafe { u.keys[i] }
		keys << UsageKey{
			key_id:       read_text(key.key_id)
			name:         read_optional(key.name)
			last4:        read_text(key.last4)
			credits_used: key.credits_used
		}
	}
	return Usage{
		from:               read_text(u.from)
		to:                 read_text(u.to)
		group_by:           read_text(u.group_by)
		total_credits_used: u.total_credits_used
		total_by_status:    read_counts(u.total_by_status)
		days:               days
		keys:               keys
	}
}

fn status_from(p voidptr) ServiceStatus {
	s := unsafe { &C.emailval_service_status(p) }
	return ServiceStatus{
		status:     read_text(s.status)
		website:    read_text(s.website)
		api:        read_text(s.api)
		bulk:       read_text(s.bulk)
		sign_in:    read_text(s.sign_in)
		payments:   read_text(s.payments)
		support:    read_text(s.support)
		updated_at: read_text(s.updated_at)
	}
}

fn job_from(p voidptr) BulkJob {
	j := unsafe { &C.emailval_bulk_job(p) }
	return BulkJob{
		id:                  read_text(j.id)
		status:              read_text(j.status)
		filename:            read_optional(j.filename)
		total_rows:          read_int(j.total_rows)
		unique_emails:       read_int(j.unique_emails)
		duplicates:          read_int(j.duplicates)
		syntax_invalid:      read_int(j.syntax_invalid)
		local_answered:      read_int(j.local_answered)
		processed:           j.processed
		credits_reserved:    j.credits_reserved
		credits_charged:     j.credits_charged
		counts:              read_counts(j.counts)
		error_code:          read_optional(j.error_code)
		webhook_endpoint_id: read_optional(j.webhook_endpoint_id)
		created_at:          read_text(j.created_at)
		started_at:          read_optional(j.started_at)
		finished_at:         read_optional(j.finished_at)
		expires_at:          read_optional(j.expires_at)
	}
}

const stored_result = 0
const stored_credits = 1
const stored_usage = 2
const stored_status = 3
const stored_job = 4

fn stored(what int, json string) !voidptr {
	problem := nothing()
	out := C.evv_from_json(i32(what), voidptr(json.str), uint(json.len), &problem)
	if out == unsafe { nil } {
		return failure(problem)
	}
	return out
}

// validation_result_from_json reads an answer you stored. Fields this version does not know are left out.
pub fn validation_result_from_json(json string) !ValidationResult {
	p := stored(stored_result, json)!
	result := result_from(p)
	C.evv_free_result(p)
	return result
}

pub fn credits_from_json(json string) !Credits {
	p := stored(stored_credits, json)!
	credits := credits_from(p)
	C.evv_free_credits(p)
	return credits
}

pub fn usage_from_json(json string) !Usage {
	p := stored(stored_usage, json)!
	usage := usage_from(p)
	C.evv_free_usage(p)
	return usage
}

pub fn service_status_from_json(json string) !ServiceStatus {
	p := stored(stored_status, json)!
	status := status_from(p)
	C.evv_free_status(p)
	return status
}

pub fn bulk_job_from_json(json string) !BulkJob {
	p := stored(stored_job, json)!
	job := job_from(p)
	C.evv_free_job(p)
	return job
}
