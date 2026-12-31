# Changelog

All notable changes to the V SDK. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and the SDK
uses [Semantic Versioning](https://semver.org/): a new vocabulary value, option or operation is a minor release; a removed
or renamed public symbol is a major one.

## [1.0.2] - 2026-12-31

### Security

- Security fixes. Please update to 1.0.2.

## [1.0.1] - 2026-12-30

### Changed

- The README's bulk example reads all rows, to mail only those whose `ev_action` is `send`, and stops with an error
  when the job did not complete. It also names the build flag for the libcurl that comes with Linux. Only the version
  number changes in the code.

## [1.0.0] - 2026-12-30

The first version. For V 0.5.3 with gcc on Linux, over the C SDK.

### Added

- `new_client`, `validate`, `credits`, `usage` and `service_status`, each call returning `!T`, with options by name.
- Bulk jobs: `bulk_create`, `bulk_create_file`, `bulk_create_data`, `bulk_get`, `bulk_start`, `bulk_cancel`, `bulk_wait`,
  `bulk_results`, `bulk_results_open` (an `io.Reader`) and `bulk_download`, which can go on where it stopped.
- A call that creates a job sends an `Idempotency-Key`; `idempotency_key` sets your own, for a program that may run twice.
- `CancelToken`: another thread stops a call.
- `ApiError` with a kind and the API's own code, `ArgumentError` and `WebhookError`.
- `verify_webhook` and `sign_webhook` (the Standard Webhooks scheme).
- `send`: your own HTTP client, or one for tests that sends nothing.
- The API's words as arrays, and answers to and from JSON.
