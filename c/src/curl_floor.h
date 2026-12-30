/*
 * The oldest libcurl the built-in transport builds against (private: never installed). libcurl is never bundled:
 * it is the system's, so its version is checked here, at compile time, and an old one stops the build; the libcurl
 * loaded at run time is checked against the same number when the transport is created (see the end of this file).
 *
 * EMAILVAL_CURL_MIN_VERSION_NUM is the first release with no published vulnerability (curl 8.24.0, 2026-12-09):
 * https://curl.se/docs/security.html
 *
 * An operating system's own libcurl (Apple's, a Linux distribution's) often keeps an older version number while its
 * vendor backports the security fixes. Define EMAILVAL_CURL_VENDOR_PATCHED (make CURL_VENDOR_PATCHED=1, CMake
 * -DEMAILVAL_CURL_VENDOR_PATCHED=ON) only for such a libcurl with its vendor's security updates installed: the build
 * then needs only the oldest API the transport uses, 7.66.0 (and at run time what the build chose, see the end).
 */
#ifndef EMAILVAL_CURL_FLOOR_H
#define EMAILVAL_CURL_FLOOR_H

#include <curl/curlver.h>

#define EMAILVAL_CURL_MIN_VERSION_NUM 0x081800 /* 8.24.0 */
#define EMAILVAL_CURL_API_VERSION_NUM 0x074200 /* 7.66.0 */
/* CURLOPT_PROTOCOLS_STR came in 7.85.0 (CURLOPT_PROTOCOLS is deprecated there): src/transport_curl.c sets it when the
 * headers have it, and an older libcurl refuses it (CURLE_UNKNOWN_OPTION), which would fail every request. */
#define EMAILVAL_CURL_PROTOCOLS_STR_NUM 0x075500 /* 7.85.0 */

#if !defined(LIBCURL_VERSION_NUM)
#error "email-validation: <curl/curlver.h> defines no LIBCURL_VERSION_NUM"
#elif LIBCURL_VERSION_NUM < EMAILVAL_CURL_API_VERSION_NUM
#error "email-validation: libcurl 7.66.0 or later is needed (8.24.0 or later without EMAILVAL_CURL_VENDOR_PATCHED)"
#elif LIBCURL_VERSION_NUM < EMAILVAL_CURL_MIN_VERSION_NUM && !defined(EMAILVAL_CURL_VENDOR_PATCHED)
#error "email-validation: libcurl < 8.24.0 has known CVEs: use 8.24.0+ or CURL_VENDOR_PATCHED=1 (src/curl_floor.h)"
#endif

/*
 * The same floor at run time. The check above reads only the headers the build saw: the dynamic loader can still
 * resolve an older libcurl when the program runs (another libcurl earlier on the search path, a library built against
 * new headers and run on an older system). emailval_curl_transport_new (src/transport_curl.c) compares
 * curl_version_info(CURLVERSION_NOW)->version_num with this number and refuses to create the transport below it.
 *
 * Without the opt-in it is 8.24.0, the build's floor. With it, it is the oldest libcurl the transport as built can
 * use: 7.66.0, or 7.85.0 when the headers were 7.85.0 or later (the transport then sets CURLOPT_PROTOCOLS_STR, above).
 * Never lower than the build's own floor, so the opt-in never accepts a libcurl the build itself would stop on.
 */
#if !defined(EMAILVAL_CURL_VENDOR_PATCHED)
#define EMAILVAL_CURL_RUNTIME_MIN_NUM EMAILVAL_CURL_MIN_VERSION_NUM
#elif LIBCURL_VERSION_NUM >= EMAILVAL_CURL_PROTOCOLS_STR_NUM
#define EMAILVAL_CURL_RUNTIME_MIN_NUM EMAILVAL_CURL_PROTOCOLS_STR_NUM
#else
#define EMAILVAL_CURL_RUNTIME_MIN_NUM EMAILVAL_CURL_API_VERSION_NUM
#endif

#endif
