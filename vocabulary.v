module email_validation

// The words of the API, in its own order. A newer API may send others: they reach you as they are.

pub const version = '1.0.0'

pub const default_base_url = 'https://api.email-validation.org'

// eu_base_url is the same API, with addresses checked and results stored in the EU.
pub const eu_base_url = 'https://api-eu.email-validation.org'

pub const sandbox_domain = 'sandbox.email-validation.org'

pub const statuses = [
	'valid',
	'invalid',
	'catch_all',
	'unknown',
	'disposable',
]

pub const actions = [
	'send',
	'send_with_caution',
	'remove',
	'retry_later',
]

pub const reasons = [
	'accepted',
	'alias',
	'normalized',
	'low_engagement',
	'high_engagement',
	'trusted_catch_all',
	'ai_agent',
	'role_account',
	'abuse_linked',
	'suppressed',
	'trap_pattern',
	'spamtrap',
	'complainer',
	'no_mailbox',
	'no_inbound_mail',
	'invalid_syntax',
	'likely_typo',
	'no_dns',
	'mailbox_full',
	'unroutable',
	'unspecified',
	'catch_all',
	'role_catch_all',
	'forwarding_domain',
	'disposable',
	'server_unavailable',
	'temporary_error',
	'greylisted',
	'anti_spam_block',
	'timeout',
	'internal_error',
]

pub const reasons_by_status = {
	'valid':      [
		'accepted',
		'alias',
		'normalized',
		'low_engagement',
		'high_engagement',
		'trusted_catch_all',
		'ai_agent',
		'role_account',
		'abuse_linked',
		'suppressed',
		'trap_pattern',
		'spamtrap',
		'complainer',
	]
	'invalid':    [
		'no_mailbox',
		'no_inbound_mail',
		'invalid_syntax',
		'likely_typo',
		'no_dns',
		'mailbox_full',
		'unroutable',
		'unspecified',
	]
	'catch_all':  [
		'catch_all',
		'role_catch_all',
		'forwarding_domain',
	]
	'unknown':    [
		'server_unavailable',
		'temporary_error',
		'greylisted',
		'anti_spam_block',
		'timeout',
		'internal_error',
	]
	'disposable': [
		'disposable',
	]
}

pub const smtp_providers = [
	'google',
	'microsoft',
	'yahoo',
	'apple',
	'zoho',
	'proton',
	'fastmail',
	'gmx',
	'yandex',
	'mailru',
	'amazon',
	'mimecast',
	'proofpoint',
	'barracuda',
	'other',
]

pub const job_statuses = [
	'analyzing',
	'ready',
	'queued',
	'running',
	'cancelling',
	'finalizing',
	'completed',
	'failed',
	'cancelled',
	'expired',
]

// ended_job_statuses: a job with one of these does not change any more.
pub const ended_job_statuses = [
	'completed',
	'failed',
	'cancelled',
	'expired',
]

pub const error_codes = [
	'invalid_request',
	'unauthorized',
	'insufficient_credits',
	'forbidden',
	'forbidden_origin',
	'not_found',
	'conflict',
	'length_required',
	'payload_too_large',
	'rate_limited',
	'abuse_throttled',
	'key_daily_cap',
	'internal_error',
	'service_unavailable',
	'upstream_capacity',
]

// client_error_codes are the SDK's own, for a call without a usable answer.
pub const client_error_codes = [
	'connection_error',
	'timeout',
	'unexpected_response',
	'aborted',
]

pub const webhook_events = [
	'bulk.completed',
	'bulk.failed',
	'credits.low',
	'credits.expiring',
	'webhook.test',
]

// sandbox_address gives the test address that answers `reason`. It is free.
pub fn sandbox_address(reason string) string {
	return '${reason}@${sandbox_domain}'
}
