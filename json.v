module email_validation

// The answers as JSON with the API's own names, to store them: `*_from_json` reads them back.

fn json_text(value string) string {
	mut out := []u8{cap: value.len + 2}
	out << u8(34)
	for c in value {
		if c == 34 || c == 92 {
			out << u8(92)
			out << c
		} else if c < 32 {
			out << '\\u00${c:02x}'.bytes()
		} else {
			out << c
		}
	}
	out << u8(34)
	return out.bytestr()
}

fn json_optional_text(value ?string) string {
	if given := value {
		return json_text(given)
	}
	return 'null'
}

fn json_optional_bool(value ?bool) string {
	if given := value {
		return if given { 'true' } else { 'false' }
	}
	return 'null'
}

fn json_optional_int(value ?i64) string {
	if given := value {
		return given.str()
	}
	return 'null'
}

fn json_member(name string, json string) string {
	return '${json_text(name)}:${json}'
}

fn json_object(members []string) string {
	return '{' + members.join(',') + '}'
}

fn json_array(items []string) string {
	return '[' + items.join(',') + ']'
}

fn json_counts(counts map[string]i64) string {
	mut members := []string{}
	for status, count in counts {
		members << json_member(status, count.str())
	}
	return json_object(members)
}

pub fn (r ValidationResult) to_json() string {
	return json_object([
		json_member('email', json_text(r.email)),
		json_member('status', json_text(r.status)),
		json_member('reason', json_text(r.reason)),
		json_member('action', json_text(r.action)),
		json_member('account', json_optional_text(r.account)),
		json_member('domain', json_optional_text(r.domain)),
		json_member('did_you_mean', json_optional_text(r.did_you_mean)),
		json_member('free_email', json_optional_bool(r.free_email)),
		json_member('role_account', json_optional_bool(r.role_account)),
		json_member('disposable', json_optional_bool(r.disposable)),
		json_member('catch_all_domain', json_optional_bool(r.catch_all_domain)),
		json_member('mx_found', json_optional_bool(r.mx_found)),
		json_member('mx_record', json_optional_text(r.mx_record)),
		json_member('smtp_provider', json_optional_text(r.smtp_provider)),
		json_member('domain_age_days', json_optional_int(r.domain_age_days)),
		json_member('processed_at', json_text(r.processed_at)),
		json_member('credits_used', r.credits_used.str()),
		json_member('request_id', json_text(r.request_id)),
	])
}

pub fn (c Credits) to_json() string {
	mut lots := []string{}
	for lot in c.lots {
		lots << json_object([
			json_member('remaining', lot.remaining.str()),
			json_member('expires_at', json_text(lot.expires_at)),
		])
	}
	return json_object([
		json_member('balance', c.balance.str()),
		json_member('debt', c.debt.str()),
		json_member('pending', c.pending.str()),
		json_member('lots', json_array(lots)),
	])
}

pub fn (u Usage) to_json() string {
	mut items := []string{}
	for day in u.days {
		items << json_object([
			json_member('date', json_text(day.date)),
			json_member('credits_used', day.credits_used.str()),
			json_member('by_status', json_counts(day.by_status)),
		])
	}
	for key in u.keys {
		items << json_object([
			json_member('key_id', json_text(key.key_id)),
			json_member('name', json_optional_text(key.name)),
			json_member('last4', json_text(key.last4)),
			json_member('credits_used', key.credits_used.str()),
		])
	}
	return json_object([
		json_member('from', json_text(u.from)),
		json_member('to', json_text(u.to)),
		json_member('group_by', json_text(u.group_by)),
		json_member('totals', json_object([
			json_member('credits_used', u.total_credits_used.str()),
			json_member('by_status', json_counts(u.total_by_status)),
		])),
		json_member('items', json_array(items)),
	])
}

pub fn (s ServiceStatus) to_json() string {
	return json_object([
		json_member('status', json_text(s.status)),
		json_member('components', json_object([
			json_member('website', json_text(s.website)),
			json_member('api', json_text(s.api)),
			json_member('bulk', json_text(s.bulk)),
			json_member('sign_in', json_text(s.sign_in)),
			json_member('payments', json_text(s.payments)),
			json_member('support', json_text(s.support)),
		])),
		json_member('updated_at', json_text(s.updated_at)),
	])
}

pub fn (j BulkJob) to_json() string {
	return json_object([
		json_member('id', json_text(j.id)),
		json_member('status', json_text(j.status)),
		json_member('filename', json_optional_text(j.filename)),
		json_member('total_rows', json_optional_int(j.total_rows)),
		json_member('unique_emails', json_optional_int(j.unique_emails)),
		json_member('duplicates', json_optional_int(j.duplicates)),
		json_member('syntax_invalid', json_optional_int(j.syntax_invalid)),
		json_member('local_answered', json_optional_int(j.local_answered)),
		json_member('processed', j.processed.str()),
		json_member('credits_reserved', j.credits_reserved.str()),
		json_member('credits_charged', j.credits_charged.str()),
		json_member('counts', json_counts(j.counts)),
		json_member('error_code', json_optional_text(j.error_code)),
		json_member('webhook_endpoint_id', json_optional_text(j.webhook_endpoint_id)),
		json_member('created_at', json_text(j.created_at)),
		json_member('started_at', json_optional_text(j.started_at)),
		json_member('finished_at', json_optional_text(j.finished_at)),
		json_member('expires_at', json_optional_text(j.expires_at)),
	])
}
