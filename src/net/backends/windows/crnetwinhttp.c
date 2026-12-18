
#if CARROTTUS_PLATFORM_WIN32

/*
 * Carrottus Net HTTP and WebSocket on WinHTTP.
 *
 * Both use WinHTTP's asynchronous mode. Its synchronous mode can't keep the
 * promises crnet.h makes: it times each stage of a request on its own
 * rather than the whole call, a blocked call can't be cancelled from
 * another thread, and a WebSocket receive that times out leaves the
 * connection unusable.
 *
 * So WinHTTP reports on its own threads through a status callback, the
 * callback records the outcome and sets an event, and the calling thread
 * waits on that event - together with the cancel or abort event - for as
 * long as the caller's time limit allows. That wait is the only timer;
 * WinHTTP's own are all set to "no limit".
 *
 * Two rules follow from WinHTTP still holding pointers after a wait gives
 * up. A buffer WinHTTP may still read or write is never the caller's
 * unless the call stays until WinHTTP has let go of it. And a struct that
 * is a handle's callback context is never freed, or reused for another
 * request, before WinHTTP has reported that handle closing.
 *
 * TLS: WinHTTP checks a server certificate against the system store and
 * has switches to stop checking, but none to check against something else.
 * So what a crnet_tls_desc asks beyond the switches - the caller's own
 * roots, pins - is checked here with CryptoAPI, in the status callback
 * WinHTTP makes once the connection is up and before the request goes out
 * on it (SENDING_REQUEST), where closing the handle still keeps the request
 * from being sent.
 */

#include "../../crnetshared.h"
#include "../../crnetaddressclass.h"
#include "crnet.h"
#include "crnetwinhttphead.h"
#include "../../../crstructbase.h"

/* windows.h without the legacy winsock.h, which conflicts with the
 * winsock2.h crnetwindows.c uses if both land in one translation unit. */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
// winsock2.h first: winhttp.h declares WINHTTP_CONNECTION_INFO (its
// SOCKADDR_STORAGE) only after ws2def.h (card S101).
#include <winsock2.h>
#include <windows.h>
#include <winhttp.h>
// Left out of windows.h by WIN32_LEAN_AND_MEAN.
#include <bcrypt.h>
#include <wincrypt.h>
// Schannel's credential, for what a TLS floor can keep (card S107).
// SCH_CREDENTIALS (Schannel's TLS 1.3 form; SCHANNEL_CRED leaves 1.3 out)
// needs SCHANNEL_USE_BLACKLISTS and UNICODE_STRING (subauth.h).
#ifndef SECURITY_WIN32
#define SECURITY_WIN32
#endif
#ifndef SCHANNEL_USE_BLACKLISTS
#define SCHANNEL_USE_BLACKLISTS
#endif
#include <subauth.h>
#include <security.h>
#include <schannel.h>

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#if __cplusplus
extern "C" {
#endif

// --------------------------------------------------------------------------
// Shared by HTTP and WebSocket
// --------------------------------------------------------------------------

/* What a wait in this file reports when the caller's own time ran out, to
 * the code that turns Win32 errors into results: a value neither WinHTTP
 * nor Windows produces (bit 29 marks a code as an application's own), so
 * that it can never be taken for a time-out of WinHTTP's, nor the other
 * way round. */
#define CRNET_WIN_OWN_TIME_OUT ((DWORD)0xE0000001)

static CR_RESULT crnet_win_result(DWORD error, CR_RESULT otherwise) {
	switch (error) {
	case CRNET_WIN_OWN_TIME_OUT:
		return CR_RESULT_NET_TIMED_OUT;
	case ERROR_WINHTTP_TIMEOUT:
		// WinHTTP's own timers are switched off here, so this is one it
		// was handed from underneath.
		return CR_RESULT_NET_STACK_TIMED_OUT;
	case ERROR_WINHTTP_NAME_NOT_RESOLVED:
		return CR_RESULT_NET_RESOLVE_FAILED;
	case ERROR_WINHTTP_CANNOT_CONNECT:
		return CR_RESULT_NET_CONNECT_FAILED;
	// ERROR_WINHTTP_CONNECTION_ERROR is a connection that was made and then
	// broke, which is the calling part's catch-all, not a failure to connect.
	case ERROR_WINHTTP_SECURE_FAILURE:
	case ERROR_WINHTTP_CLIENT_AUTH_CERT_NEEDED:
	// Always a secure-channel failure (card S113, Q5 a): TLS_FAILED for
	// every caller, with a floor or without.
	case ERROR_WINHTTP_SECURE_CHANNEL_ERROR:
		return CR_RESULT_NET_TLS_FAILED;
	case ERROR_WINHTTP_INVALID_URL:
	case ERROR_WINHTTP_UNRECOGNIZED_SCHEME:
		return CR_RESULT_NET_INVALID_URL;
	case ERROR_NOT_ENOUGH_MEMORY:
	case ERROR_OUTOFMEMORY:
		return CR_RESULT_OUT_OF_MEMORY;
	default:
		return otherwise;
	}
}

/* A failed WinHTTP call as a record, and the CR_RESULT it comes to
 * (`otherwise` where crnet_win_result has nothing closer). */
static CR_RESULT crnet_win_failed(crnet_error *record, DWORD error, CR_RESULT otherwise) {
	return crnet_error_record(record, crnet_win_result(error, otherwise), CR_PLATFORM_ERROR_SOURCE_WIN32, error, NULL);
}

/* UTF-8 to a NUL-terminated wide string made through `allocator`, of
 * `*out_count` wchar_ts (the terminator included), which the caller frees
 * with crnet_win_wide_free and that count. NULL, and a count of 0, when
 * the bytes aren't UTF-8 or memory ran out. */
static wchar_t *crnet_win_wide(const CR_ALLOCATOR *allocator, const char *text, size_t *out_count) {
	*out_count = 0;
	int count  = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, NULL, 0);
	if (count <= 0)
		return NULL;
	wchar_t *wide = CR_NEW_ARRAY(allocator, wchar_t, (size_t)count);
	if (!wide)
		return NULL;
	if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, wide, count) <= 0) {
		CR_DELETE_ARRAY(allocator, wchar_t, wide, (size_t)count);
		return NULL;
	}
	*out_count = (size_t)count;
	return wide;
}

static void crnet_win_wide_free(const CR_ALLOCATOR *allocator, wchar_t *wide, size_t count) {
	CR_DELETE_ARRAY(allocator, wchar_t, wide, count);
}

struct crnet_win_url {
	wchar_t      *host;
	size_t        host_count; // the wchar_ts `host` was allocated with
	wchar_t      *path;       // path and query, never empty
	size_t        path_count; // the wchar_ts `path` was allocated with
	INTERNET_PORT port;
	bool          secure;
};

static void crnet_win_url_free(const CR_ALLOCATOR *allocator, struct crnet_win_url *url) {
	CR_DELETE_ARRAY(allocator, wchar_t, url->host, url->host_count);
	CR_DELETE_ARRAY(allocator, wchar_t, url->path, url->path_count);
	url->host       = NULL;
	url->host_count = 0;
	url->path       = NULL;
	url->path_count = 0;
}

/* Splits `url` into what WinHttpConnect and WinHttpOpenRequest each take,
 * made through `allocator`; the caller frees `out_url` with
 * crnet_win_url_free whatever this returned. WinHttpCrackUrl only knows
 * http and https, so a ws/wss URL is cracked as the http/https one it rides
 * on. */
static CR_RESULT crnet_win_crack(const CR_ALLOCATOR *allocator, const char *url, bool websocket, struct crnet_win_url *out_url) {
	memset(out_url, 0, sizeof(*out_url));

	wchar_t *wide       = NULL;
	size_t   wide_count = 0;
	if (websocket) {
		bool        secure        = crnet_url_has_scheme(url, "wss");
		const char *scheme        = secure ? "https" : "http";
		size_t      scheme_length = strlen(scheme);
		const char *rest          = url + (secure ? 3 : 2); // from "://" on
		size_t      rest_length   = strlen(rest);
		size_t      as_http_size  = scheme_length + rest_length + 1;
		char       *as_http       = (char *)cr_allocate(allocator, as_http_size, 1);
		if (!as_http)
			return CR_RESULT_OUT_OF_MEMORY;
		memcpy(as_http, scheme, scheme_length);
		memcpy(as_http + scheme_length, rest, rest_length + 1);
		wide = crnet_win_wide(allocator, as_http, &wide_count);
		cr_free(allocator, as_http, as_http_size, 1);
	} else {
		wide = crnet_win_wide(allocator, url, &wide_count);
	}
	if (!wide)
		return CR_RESULT_NET_INVALID_URL;

	// Asking for lengths only makes WinHttpCrackUrl point into `wide`
	// rather than copy.
	URL_COMPONENTS parts;
	memset(&parts, 0, sizeof(parts));
	parts.dwStructSize      = sizeof(parts);
	parts.dwSchemeLength    = (DWORD)-1;
	parts.dwHostNameLength  = (DWORD)-1;
	parts.dwUrlPathLength   = (DWORD)-1;
	parts.dwExtraInfoLength = (DWORD)-1;
	if (!WinHttpCrackUrl(wide, 0, 0, &parts) || parts.dwHostNameLength == 0) {
		crnet_win_wide_free(allocator, wide, wide_count);
		return CR_RESULT_NET_INVALID_URL;
	}

	// The query rides with the path; a fragment never goes to a server.
	DWORD extra_length = 0;
	while (extra_length < parts.dwExtraInfoLength && parts.lpszExtraInfo[extra_length] != L'#')
		extra_length++;

	size_t path_length = (size_t)parts.dwUrlPathLength + extra_length;
	out_url->host      = CR_NEW_ARRAY(allocator, wchar_t, (size_t)parts.dwHostNameLength + 1);
	if (out_url->host)
		out_url->host_count = (size_t)parts.dwHostNameLength + 1;
	out_url->path = CR_NEW_ARRAY(allocator, wchar_t, path_length + 2);
	if (out_url->path)
		out_url->path_count = path_length + 2;
	if (!out_url->host || !out_url->path) {
		crnet_win_url_free(allocator, out_url);
		crnet_win_wide_free(allocator, wide, wide_count);
		return CR_RESULT_OUT_OF_MEMORY;
	}
	memcpy(out_url->host, parts.lpszHostName, parts.dwHostNameLength * sizeof(wchar_t));
	out_url->host[parts.dwHostNameLength] = L'\0';

	size_t at = 0;
	if (parts.dwUrlPathLength == 0)
		out_url->path[at++] = L'/';
	else {
		memcpy(out_url->path, parts.lpszUrlPath, parts.dwUrlPathLength * sizeof(wchar_t));
		at = parts.dwUrlPathLength;
	}
	if (extra_length > 0) {
		memcpy(out_url->path + at, parts.lpszExtraInfo, extra_length * sizeof(wchar_t));
		at += extra_length;
	}
	out_url->path[at] = L'\0';

	out_url->port   = parts.nPort;
	out_url->secure = parts.nScheme == INTERNET_SCHEME_HTTPS;
	crnet_win_wide_free(allocator, wide, wide_count);
	return CR_SUCCESS;
}

/* Adds the caller's headers to a request. What is put together on the way
 * is made and freed through `allocator`. */
static CR_RESULT crnet_win_add_headers(const CR_ALLOCATOR *allocator, HINTERNET request, const crnet_header *headers, uint32_t header_count) {
	if (header_count == 0)
		return CR_SUCCESS;

	size_t length = 0;
	for (uint32_t i = 0; i < header_count; ++i) {
		if (!headers[i].name || !headers[i].value)
			return CR_RESULT_DESC_INVALID_PARAMETERS;
		length += strlen(headers[i].name) + 2 + strlen(headers[i].value) + 2;
	}
	char *block = (char *)cr_allocate(allocator, length + 1, 1);
	if (!block)
		return CR_RESULT_OUT_OF_MEMORY;
	size_t at = 0;
	for (uint32_t i = 0; i < header_count; ++i) {
		size_t name_length  = strlen(headers[i].name);
		size_t value_length = strlen(headers[i].value);
		memcpy(block + at, headers[i].name, name_length);
		at += name_length;
		memcpy(block + at, ": ", 2);
		at += 2;
		memcpy(block + at, headers[i].value, value_length);
		at += value_length;
		memcpy(block + at, "\r\n", 2);
		at += 2;
	}
	block[at]         = '\0';
	size_t   wide_count = 0;
	wchar_t *wide       = crnet_win_wide(allocator, block, &wide_count);
	cr_free(allocator, block, length + 1, 1);
	if (!wide)
		return CR_RESULT_DESC_INVALID_PARAMETERS;

	BOOL added = WinHttpAddRequestHeaders(request, wide, (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD);
	crnet_win_wide_free(allocator, wide, wide_count);
	return added ? CR_SUCCESS : CR_RESULT_DESC_INVALID_PARAMETERS;
}

/* Opens a session that reaches servers the way `proxy` says. NULL on
 * failure. The proxy's name is put together through `allocator`. */
static HINTERNET crnet_win_open_session(const CR_ALLOCATOR *allocator, const struct crnet_proxy *proxy) {
	// No agent string: User-Agent is the caller's header to send or not.
	if (proxy->mode == CRNET_PROXY_NONE)
		return WinHttpOpen(NULL, WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC);
	if (proxy->mode != CRNET_PROXY_EXPLICIT)
		return WinHttpOpen(NULL, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC);

	// WinHTTP takes a named proxy as "host:port", an IPv6 host in brackets.
	size_t size = strlen(proxy->host) + 16;
	char  *name = (char *)cr_allocate(allocator, size, 1);
	if (!name)
		return NULL;
	snprintf(name, size, proxy->host_is_ipv6 ? "[%s]:%u" : "%s:%u", proxy->host, (unsigned)proxy->port);
	size_t   wide_count = 0;
	wchar_t *wide       = crnet_win_wide(allocator, name, &wide_count);
	cr_free(allocator, name, size, 1);
	if (!wide)
		return NULL;
	HINTERNET session = WinHttpOpen(NULL, WINHTTP_ACCESS_TYPE_NAMED_PROXY, wide, WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC);
	crnet_win_wide_free(allocator, wide, wide_count);
	return session;
}

/* What WinHTTP would otherwise keep or decide between requests, switched
 * off: its cookie jar and its automatic answers to authentication
 * challenges. */
static void crnet_win_disable_features(HINTERNET request) {
	DWORD features = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
	WinHttpSetOption(request, WINHTTP_OPTION_DISABLE_FEATURE, &features, sizeof(features));
}

// --------------------------------------------------------------------------
// TLS
// --------------------------------------------------------------------------

/* A crnet_tls_desc in the forms WinHTTP and CryptoAPI take it. Not
 * changed after it is made, so WinHTTP's threads read it without a lock. */
struct crnet_win_tls {
	CRNET_TLS_TRUST trust;
	bool              skip_host_name_check;
	HCERTSTORE        roots;  // the caller's roots, in memory; or NULL
	HCERTCHAINENGINE  engine; // builds chains that may only end in `roots`
	crnet_tls_pin  *pins;
	uint32_t          pin_count;
	// The TLS floor (card S107), NONE for none: kept beside the copy, set
	// on the session (crnet_win_floor_apply).
	CRNET_TLS_VERSION floor;
};

/* `pins` was allocated with `pin_count` entries, through the allocator both
 * of these are given. */
static void crnet_win_tls_free(const CR_ALLOCATOR *allocator, struct crnet_win_tls *tls) {
	if (tls->engine)
		CertFreeCertificateChainEngine(tls->engine);
	if (tls->roots)
		CertCloseStore(tls->roots, 0);
	CR_DELETE_ARRAY(allocator, crnet_tls_pin, tls->pins, tls->pin_count);
	memset(tls, 0, sizeof(*tls));
}

/* Fills `out_tls`, which the caller frees with crnet_win_tls_free and the
 * same allocator. */
static CR_RESULT crnet_win_tls_create(const CR_ALLOCATOR *allocator, const crnet_tls_desc *desc, struct crnet_win_tls *out_tls) {
	memset(out_tls, 0, sizeof(*out_tls));
	CR_RESULT result = crnet_tls_desc_check(desc);
	if (CR_FAILED(result))
		return result;
	out_tls->trust                = desc->trust;
	out_tls->skip_host_name_check = desc->skip_host_name_check;

	if (desc->root_count > 0) {
		out_tls->roots = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, 0, NULL);
		if (!out_tls->roots)
			return CR_RESULT_OUT_OF_MEMORY;
		for (uint32_t i = 0; i < desc->root_count; ++i) {
			// Fails for bytes that aren't a DER certificate.
			const BYTE *der      = (const BYTE *)desc->roots[i].data;
			uint64_t    der_size = desc->roots[i].size;
			if (der_size > MAXDWORD ||
			    !CertAddEncodedCertificateToStore(out_tls->roots, X509_ASN_ENCODING, der, (DWORD)der_size, CERT_STORE_ADD_USE_EXISTING, NULL)) {
				crnet_win_tls_free(allocator, out_tls);
				return CR_RESULT_DESC_INVALID_PARAMETERS;
			}
		}
		CERT_CHAIN_ENGINE_CONFIG config;
		memset(&config, 0, sizeof(config));
		config.cbSize         = sizeof(config);
		config.hExclusiveRoot = out_tls->roots;
		if (!CertCreateCertificateChainEngine(&config, &out_tls->engine)) {
			crnet_win_tls_free(allocator, out_tls);
			return CR_RESULT_GENERAL_FAILURE;
		}
	}

	if (desc->pin_count > 0) {
		out_tls->pins = CR_NEW_ARRAY(allocator, crnet_tls_pin, desc->pin_count);
		if (!out_tls->pins) {
			crnet_win_tls_free(allocator, out_tls);
			return CR_RESULT_OUT_OF_MEMORY;
		}
		out_tls->pin_count = desc->pin_count; // also the count it is freed with
		memcpy(out_tls->pins, desc->pins, (size_t)desc->pin_count * sizeof(crnet_tls_pin));
	}
	return CR_SUCCESS;
}

/* The part of `tls` WinHTTP has a switch for, set on a request before it is
 * sent. With the caller's own roots in play WinHTTP is told not to mind a
 * root it doesn't know, and crnet_win_tls_accepts does the minding.
 * False when a switch that was needed couldn't be set. */
static bool crnet_win_tls_apply(HINTERNET request, const struct crnet_win_tls *tls, bool secure) {
	DWORD flags = 0;
	if (tls->skip_host_name_check)
		flags |= SECURITY_FLAG_IGNORE_CERT_CN_INVALID;
	if (tls->roots)
		flags |= SECURITY_FLAG_IGNORE_UNKNOWN_CA;
	if (tls->trust == CRNET_TLS_TRUST_ANY)
		flags |= SECURITY_FLAG_IGNORE_UNKNOWN_CA | SECURITY_FLAG_IGNORE_CERT_DATE_INVALID | SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE;
	if (flags == 0)
		return true;
	// A request that starts as plain http may not take them; it then has
	// WinHTTP's full checks if a redirect ever turns it into https.
	return WinHttpSetOption(request, WINHTTP_OPTION_SECURITY_FLAGS, &flags, sizeof(flags)) || !secure;
}

/* Whether a chain can be built from `certificate` to a root `engine`
 * accepts (NULL for the system's own engine and roots) that is fit for a
 * TLS server: ERROR_SUCCESS, or what CryptoAPI had against it (a CERT_E_*
 * or TRUST_E_* code). The name is left out: WinHTTP checks it itself unless
 * told not to, and knows which host a redirect has moved the request to. */
static DWORD crnet_win_chain_error(HCERTCHAINENGINE engine, PCCERT_CONTEXT certificate) {
	char            server_usage[] = szOID_PKIX_KP_SERVER_AUTH;
	LPSTR           usages[1]      = {server_usage};
	CERT_CHAIN_PARA parameters;
	memset(&parameters, 0, sizeof(parameters));
	parameters.cbSize                                    = sizeof(parameters);
	parameters.RequestedUsage.dwType                     = USAGE_MATCH_TYPE_OR;
	parameters.RequestedUsage.Usage.cUsageIdentifier     = 1;
	parameters.RequestedUsage.Usage.rgpszUsageIdentifier = usages;

	// The certificate's own store holds the intermediates the server sent.
	PCCERT_CHAIN_CONTEXT chain = NULL;
	if (!CertGetCertificateChain(engine, certificate, NULL, certificate->hCertStore, &parameters, 0, NULL, &chain))
		return GetLastError() ? GetLastError() : (DWORD)CERT_E_CHAINING;

	SSL_EXTRA_CERT_CHAIN_POLICY_PARA ssl;
	memset(&ssl, 0, sizeof(ssl));
	ssl.cbSize     = sizeof(ssl);
	ssl.dwAuthType = AUTHTYPE_SERVER;
	ssl.fdwChecks  = SECURITY_FLAG_IGNORE_CERT_CN_INVALID;
	CERT_CHAIN_POLICY_PARA policy;
	memset(&policy, 0, sizeof(policy));
	policy.cbSize            = sizeof(policy);
	policy.pvExtraPolicyPara = &ssl;
	CERT_CHAIN_POLICY_STATUS status;
	memset(&status, 0, sizeof(status));
	status.cbSize = sizeof(status);

	// FALSE only when the policy itself couldn't be run.
	DWORD error = CertVerifyCertificateChainPolicy(CERT_CHAIN_POLICY_SSL, chain, &policy, &status) ? status.dwError : (DWORD)CERT_E_CHAINING;
	CertFreeCertificateChain(chain);
	return error;
}

static bool crnet_win_pin_matches(const struct crnet_win_tls *tls, PCCERT_CONTEXT certificate) {
	const uint8_t *info      = NULL;
	size_t         info_size = 0;
	if (!crnet_certificate_public_key_info(certificate->pbCertEncoded, certificate->cbCertEncoded, &info, &info_size))
		return false;

	// Despite its name this hashes whatever bytes it is given.
	BYTE  digest[CRNET_TLS_PIN_SIZE];
	DWORD digest_size = sizeof(digest);
	if (!CryptHashCertificate2(BCRYPT_SHA256_ALGORITHM, 0, NULL, info, (DWORD)info_size, digest, &digest_size) || digest_size != sizeof(digest))
		return false;
	for (uint32_t i = 0; i < tls->pin_count; ++i) {
		if (memcmp(digest, tls->pins[i].sha256, sizeof(digest)) == 0)
			return true;
	}
	return false;
}

/* Called from the status callback when `request` is about to be sent on a
 * connection that is up: whether the certificate the server presented
 * passes what `tls` asks beyond WinHTTP's own switches. A request that
 * isn't going over TLS has no certificate and nothing to check. When the
 * answer is no, `out_reason` is the record of why. */
static bool crnet_win_tls_accepts(HINTERNET request, const struct crnet_win_tls *tls, crnet_error *out_reason) {
	if (!tls->roots && tls->pin_count == 0)
		return true;

	PCCERT_CONTEXT certificate = NULL;
	DWORD          size        = sizeof(certificate);
	if (!WinHttpQueryOption(request, WINHTTP_OPTION_SERVER_CERT_CONTEXT, &certificate, &size) || !certificate) {
		DWORD error = GetLastError();
		if (error == ERROR_WINHTTP_INCORRECT_HANDLE_STATE)
			return true; // what a plain connection answers
		crnet_error_record(out_reason, CR_RESULT_NET_TLS_FAILED, CR_PLATFORM_ERROR_SOURCE_WIN32, error, NULL);
		return false;
	}

	bool accepted = true;
	if (tls->roots) {
		DWORD error = crnet_win_chain_error(tls->engine, certificate);
		if (error != ERROR_SUCCESS && tls->trust == CRNET_TLS_TRUST_SYSTEM_AND_ROOTS)
			error = crnet_win_chain_error(NULL, certificate);
		if (error != ERROR_SUCCESS) {
			crnet_error_record(out_reason, CR_RESULT_NET_TLS_FAILED, CR_PLATFORM_ERROR_SOURCE_WIN32, error, NULL);
			accepted = false;
		}
	}
	if (accepted && tls->pin_count > 0 && !crnet_win_pin_matches(tls, certificate)) {
		crnet_error_record(out_reason, CR_RESULT_NET_TLS_FAILED, CR_PLATFORM_ERROR_SOURCE_TLS_PIN, 0, NULL);
		accepted = false;
	}
	CertFreeCertificateContext(certificate);
	return accepted;
}

// --------------------------------------------------------------------------
// HTTP
// --------------------------------------------------------------------------

/* WinHTTP already moves a request the way crnet.h asks: send the request
 * line and headers, write the body in pieces, ask for the response, read
 * its body in pieces. Each of those is started here and completes in the
 * status callback, on one of WinHTTP's threads, which sets an event the
 * calling thread waits on beside the abort event.
 *
 * One operation is in flight on a request at a time, and a call that runs
 * out of time leaves its operation in flight for the next call to pick up.
 * That is why no buffer WinHTTP is given is ever the caller's: request body
 * is copied into the transfer's own buffer before it is written, and
 * response body is read into the transfer's own and copied out. */

// How much request body is handed to WinHTTP at a time, and how much
// response body it is asked for at a time.
#define CRNET_WIN_HTTP_BUFFER_SIZE (64 * 1024)
// Room for what goes round a piece of an unsized body: its length in hex
// and a line ending before it, a line ending after.
#define CRNET_WIN_HTTP_CHUNK_FRAME 32

// --------------------------------------------------------------------------
// The address policy (card S101)
// --------------------------------------------------------------------------

/* WinHTTP names a connection's address at CONNECTING_TO_SERVER (text, no
 * port) and, at SENDING_REQUEST, through WINHTTP_OPTION_CONNECTION_INFO
 * (RemoteAddress, a SOCKADDR_STORAGE with its scope): the request handle
 * closed there keeps the request from going out. So WinHTTP's earliest
 * check is BEFORE_REQUEST; BEFORE_CONNECT waits on W1 showing that a
 * close inside CONNECTING_TO_SERVER stops the connection. A per-hop flag,
 * set by a SENDING_REQUEST whose check passed and cleared at each
 * REDIRECT, makes a REDIRECT or HEADERS_AVAILABLE that finds it clear
 * UNVERIFIED: a hop sent unchecked is never passed. Not run: Windows'
 * build is its own prompt's (W1). */

#ifndef WINHTTP_OPTION_DISABLE_GLOBAL_POOLING
#define WINHTTP_OPTION_DISABLE_GLOBAL_POOLING 195
#endif

/* The policy on one request handle, and what it found. Every member is
 * read and written under the owner's lock: the callbacks run on WinHTTP's
 * threads, the getters on the caller's. */
struct crnet_win_guard {
	const struct crnet_address_policy *policy; // NULL: none
	bool                               hop_checked;
	bool                               failed; // the policy closed the request
	bool                               redirect_refused;
	// An address CONNECTING_TO_SERVER named that the policy refuses: a
	// connection failure after it is the policy's, closing the port oracle.
	bool                         attempt_failed;
	struct crnet_address_verdict attempt_verdict;
	crnet_address                attempt_address;
	struct crnet_peer_record     record;
	// The hop under way is https:// or wss:// (from the URL, then each
	// REDIRECT's), and has reached SENDING_REQUEST: a broken connection
	// (12030) before then is a TLS failure under a floor (card S107).
	bool hop_secure;
	bool hop_sent;
	// The Debug seams: skip the next SENDING_REQUEST check, and the
	// owner's count of checks made.
	bool              testing_skip;
	volatile int32_t *testing_checks;
};

/* A WinHTTP address string ("127.0.0.1", "fe80::1%12") as a crnet_address
 * of port 0. */
static bool crnet_win_guard_parse(const wchar_t *text, crnet_address *out) {
	char narrow[96];
	if (!text || WideCharToMultiByte(CP_UTF8, 0, text, -1, narrow, (int)sizeof(narrow), NULL, NULL) <= 0)
		return false;
	uint32_t scope   = 0;
	char    *percent = strchr(narrow, '%');
	if (percent) {
		*percent            = '\0';
		char         *end   = NULL;
		unsigned long value = strtoul(percent + 1, &end, 10);
		if (!end || *end != '\0' || value > UINT32_MAX)
			return false;
		scope = (uint32_t)value;
	}
	if (crnet_address_from_string(narrow, 0, 0, out) != CR_SUCCESS)
		return false;
	if (out->family == CRNET_ADDRESS_FAMILY_IPV6)
		out->scope_id = scope & 0x0FFFFFFFu; // SCOPE_ID's Zone
	return true;
}

static void crnet_win_guard_fail(struct crnet_win_guard *guard, CRNET_ADDRESS_REFUSAL reason, const struct crnet_address_verdict *verdict,
                                 const crnet_address *address) {
	struct crnet_address_verdict made = {reason, 0, UINT32_MAX};
	crnet_peer_record_fail(&guard->record, verdict ? verdict : &made, address);
	guard->failed = true;
}

/* CONNECTING_TO_SERVER: the address recorded, never refused here. */
static void crnet_win_guard_connecting(struct crnet_win_guard *guard, const wchar_t *text) {
	crnet_address                address;
	struct crnet_address_verdict verdict;
	if (guard->policy && crnet_win_guard_parse(text, &address) && crnet_address_policy_judge(guard->policy, &address, &verdict)) {
		guard->attempt_failed  = true;
		guard->attempt_verdict = verdict;
		guard->attempt_address = address;
	}
}

/* SENDING_REQUEST: the connection's address read, recorded as the peer and
 * judged. False when the request is to be closed. */
static bool crnet_win_guard_sending(struct crnet_win_guard *guard, HINTERNET request) {
	WINHTTP_CONNECTION_INFO info;
	DWORD                   size = sizeof(info);
	memset(&info, 0, sizeof(info));
	info.cbSize = sizeof(info);
	crnet_address address;
	bool          embedded = false;
	const bool    read     = WinHttpQueryOption(request, WINHTTP_OPTION_CONNECTION_INFO, &info, &size) &&
	                  crnet_address_from_sockaddr(&info.RemoteAddress, sizeof(info.RemoteAddress), 0, &address, &embedded);
	guard->hop_sent        = true;
	if (read) {
		guard->record.peer_known = true;
		guard->record.peer       = address;
	}
	if (!guard->policy)
		return true;
	// One transfer at a time per client, each under its own lock.
	if (guard->testing_checks)
		crnet_atomic_store32(guard->testing_checks, crnet_atomic_load32(guard->testing_checks) + 1);
	if (guard->testing_skip) {
		guard->testing_skip = false;
		return true; // the hop goes out unchecked: its flag stays clear
	}
	if (!read) {
		crnet_win_guard_fail(guard, CRNET_ADDRESS_REFUSAL_NO_ADDRESS, NULL, NULL);
		return false;
	}
	struct crnet_address_verdict verdict;
	if (crnet_address_policy_judge(guard->policy, &address, &verdict)) {
		crnet_win_guard_fail(guard, verdict.reason, &verdict, &address);
		return false;
	}
	guard->hop_checked    = true;
	guard->attempt_failed = false;
	return true;
}

/* REDIRECT, its new URL: http(s) only on every client; under a policy the
 * hop just ended was checked, and the next starts unchecked. False when
 * the request is to be closed. */
static bool crnet_win_guard_redirect(struct crnet_win_guard *guard, const wchar_t *url, bool websocket) {
	const bool allowed = url && (_wcsnicmp(url, L"http://", 7) == 0 || _wcsnicmp(url, L"https://", 8) == 0 ||
	                             (websocket && (_wcsnicmp(url, L"ws://", 5) == 0 || _wcsnicmp(url, L"wss://", 6) == 0)));
	if (!allowed) {
		guard->redirect_refused = true;
		return false;
	}
	// The next hop, and whether it is TLS, starts unsent.
	guard->hop_secure = _wcsnicmp(url, L"https://", 8) == 0 || _wcsnicmp(url, L"wss://", 6) == 0;
	guard->hop_sent   = false;
	if (!guard->policy)
		return true;
	if (!guard->hop_checked) {
		crnet_win_guard_fail(guard, CRNET_ADDRESS_REFUSAL_HOP_UNCHECKED, NULL, guard->record.peer_known ? &guard->record.peer : NULL);
		return false;
	}
	guard->hop_checked = false;
	return true;
}

/* HEADERS_AVAILABLE: under a policy the last hop was checked. False when
 * the request is to be closed. */
static bool crnet_win_guard_headers(struct crnet_win_guard *guard) {
	if (!guard->policy || guard->hop_checked)
		return true;
	crnet_win_guard_fail(guard, CRNET_ADDRESS_REFUSAL_HOP_UNCHECKED, NULL, guard->record.peer_known ? &guard->record.peer : NULL);
	return false;
}

/* What a call that found `error` returns where the policy or a refused
 * redirect was its cause, recording nothing; CR_SUCCESS where it is
 * WinHTTP's own. */
static CR_RESULT crnet_win_guard_result(struct crnet_win_guard *guard, DWORD error) {
	if (guard->redirect_refused)
		return CR_RESULT_NET_UNSUPPORTED;
	if (guard->failed)
		return guard->record.verdict.reason == CRNET_ADDRESS_REFUSAL_CLASS || guard->record.verdict.reason == CRNET_ADDRESS_REFUSAL_PREFIX
		           ? CR_RESULT_NET_ADDRESS_REFUSED
		           : CR_RESULT_NET_ADDRESS_UNVERIFIED;
	if (guard->attempt_failed && error != ERROR_SUCCESS) {
		crnet_peer_record_fail(&guard->record, &guard->attempt_verdict, &guard->attempt_address);
		guard->failed = true;
		return CR_RESULT_NET_ADDRESS_REFUSED;
	}
	return CR_SUCCESS;
}

/* Under a policy a session keeps its connections to itself (crnet.h: the
 * object shares no connection with any other); false where WinHTTP refuses
 * the option. */
static bool crnet_win_session_private(HINTERNET session) {
	BOOL disable = TRUE;
	return WinHttpSetOption(session, WINHTTP_OPTION_DISABLE_GLOBAL_POOLING, &disable, sizeof(disable)) != FALSE;
}

/* The earliest point held: BEFORE_REQUEST where a session can keep its
 * connections to itself (asked of a session of no use otherwise), NONE
 * where it can't. */
static CRNET_ADDRESS_CHECK crnet_win_address_check(void) {
	HINTERNET session = WinHttpOpen(NULL, WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC);
	if (!session)
		return CRNET_ADDRESS_CHECK_NONE;
	const bool held = crnet_win_session_private(session);
	WinHttpCloseHandle(session);
	return held ? CRNET_ADDRESS_CHECK_BEFORE_REQUEST : CRNET_ADDRESS_CHECK_NONE;
}

CRNET_ADDRESS_CHECK crnet_http_backend_address_check(crnet_instance instance) {
	(void)instance;
	return crnet_win_address_check();
}

// --------------------------------------------------------------------------
// TLS floor (card S107)
// --------------------------------------------------------------------------

/* WINHTTP_OPTION_SECURE_PROTOCOLS is a set, not a minimum, and replaces
 * WinHTTP's own (Microsoft Learn, "Option Flags"). So the floor is the
 * stack's own set narrowed to what is at or above it, never a set of its
 * own: the documented DefaultSecureProtocols value where the registry has
 * it (a 32-bit process reads Wow6432Node's through the registry's own
 * redirection), else the session's; then what Schannel can do as a client
 * (its registry's disabled protocols, and Windows 10's lack of 1.3, both
 * show there; Microsoft Learn, "TLS registry settings": "can be restricted
 * (but not expanded) by SSPI callers"). Nothing left, a set refused for
 * the protocol, or a session that won't keep out of WinHTTP's process-wide
 * pool is CR_RESULT_NET_UNSUPPORTED; any other failed query or set is the
 * session's failure code. Written, not compiled. */

#ifndef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
#define WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3 0x00002000
#endif
#ifndef SP_PROT_TLS1_3_CLIENT
#define SP_PROT_TLS1_3_CLIENT 0x00002000
#endif

/* The seam's bits for this create or connect, cleared by it (Debug; read
 * only when set, so a create on another thread meets no write). */
static uint32_t crnet_win_floor_testing(crnet_instance instance) {
	uint32_t testing = 0;
#if _DEBUG
	if (instance->testing_tls_floor_next) {
		testing                          = instance->testing_tls_floor_next;
		instance->testing_tls_floor_next = 0;
	}
#else
	(void)instance;
#endif
	return testing;
}

/* What Schannel can do as a client, as WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2
 * and _TLS1_3 bits: a credential acquired, asked and freed (Schannel's,
 * freed its way). 0 where it can't be asked. */
static DWORD crnet_win_schannel_protocols(void) {
	SCH_CREDENTIALS credentials;
	memset(&credentials, 0, sizeof(credentials));
	credentials.dwVersion = SCH_CREDENTIALS_VERSION;
	credentials.dwFlags   = SCH_CRED_NO_DEFAULT_CREDS | SCH_CRED_MANUAL_CRED_VALIDATION;
	CredHandle handle;
	TimeStamp  expiry;
	if (AcquireCredentialsHandleW(NULL, (SEC_WCHAR *)UNISP_NAME_W, SECPKG_CRED_OUTBOUND, NULL, &credentials, NULL, NULL, &handle, &expiry) != SEC_E_OK)
		return 0;
	SecPkgCred_SupportedProtocols supported;
	memset(&supported, 0, sizeof(supported));
	const SECURITY_STATUS status = QueryCredentialsAttributesW(&handle, SECPKG_ATTR_SUPPORTED_PROTOCOLS, &supported);
	FreeCredentialsHandle(&handle);
	if (status != SEC_E_OK)
		return 0;
	DWORD flags = 0;
	if (supported.grbitProtocol & SP_PROT_TLS1_2_CLIENT)
		flags |= WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
	if (supported.grbitProtocol & SP_PROT_TLS1_3_CLIENT)
		flags |= WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
	return flags;
}

/* The floor `floor` on `session`, before any handle is made on it:
 * CR_SUCCESS (nothing done for NONE), CR_RESULT_NET_UNSUPPORTED, or
 * `session_failure` with `*out_error` WinHTTP's error for a query or set
 * that failed otherwise. */
static CR_RESULT crnet_win_floor_apply(HINTERNET session, CRNET_TLS_VERSION floor, uint32_t testing, CR_RESULT session_failure, DWORD *out_error) {
	*out_error = ERROR_SUCCESS;
	if (floor == CRNET_TLS_VERSION_NONE)
		return CR_SUCCESS;
	if (testing & CRNET_TLS_FLOOR_TESTING_QUERY_FAILS) {
		*out_error = ERROR_INVALID_OPERATION;
		return session_failure;
	}
	// The stack's own set: the documented registry value, else the
	// session's. Never an assumed default.
	DWORD set  = 0;
	DWORD size = sizeof(set);
	if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Internet Settings\\WinHttp", L"DefaultSecureProtocols", RRF_RT_REG_DWORD,
	                 NULL, &set, &size) != ERROR_SUCCESS) {
		size = sizeof(set);
		if (!WinHttpQueryOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &set, &size)) {
			*out_error = GetLastError();
			return session_failure;
		}
	}
	DWORD keep = set & (floor == CRNET_TLS_VERSION_1_3 ? WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
	                                                    : WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3);
	keep &= crnet_win_schannel_protocols();
	if (keep == 0)
		return CR_RESULT_NET_UNSUPPORTED;
	const bool refused = (testing & CRNET_TLS_FLOOR_TESTING_SET_REFUSED) != 0;
	if (refused || !WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &keep, sizeof(keep))) {
		const DWORD error = refused ? ERROR_NOT_SUPPORTED : GetLastError();
		if (error == ERROR_INVALID_PARAMETER || error == ERROR_NOT_SUPPORTED)
			return CR_RESULT_NET_UNSUPPORTED;
		*out_error = error;
		return session_failure;
	}
	// Under a floor the session shares no connection: one made under
	// another set can't be used.
	if (!crnet_win_session_private(session))
		return CR_RESULT_NET_UNSUPPORTED;
	return CR_SUCCESS;
}

CRNET_ADDRESS_CHECK crnet_websocket_backend_address_check(crnet_instance instance) {
	(void)instance;
	return crnet_win_address_check();
}

#define CRNET_WIN_CALLBACK_FLAGS                                                                                                         \
	(WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS | WINHTTP_CALLBACK_FLAG_HANDLES | WINHTTP_CALLBACK_FLAG_SEND_REQUEST | WINHTTP_CALLBACK_FLAG_REDIRECT | \
	 WINHTTP_CALLBACK_FLAG_CONNECT_TO_SERVER)

struct crnet_http_client_t {
	cr_object_head head; // first: crnethttp.c reaches the allocator through it
	crnet_instance instance; // for a wait set's instance check
	// Holds the connections. Its proxy was settled when it was opened.
	HINTERNET              session;
	struct crnet_win_tls tls;
	// The address policy's copy (card S101), NULL for none; the Debug
	// seams' skip for the next transfer and count of checks.
	struct crnet_address_policy *policy;
	bool                         testing_skip;
	volatile int32_t             testing_checks;
};

#if _DEBUG
/* The test seams (Debug only, in no public header; the test declares
 * them): the client's next transfer's first SENDING_REQUEST goes out
 * unchecked; how many checks the client's transfers have made. */
void     crnet_winhttp___testing_skip_next_check(crnet_http_client client);
uint32_t crnet_winhttp___testing_check_count(crnet_http_client client);
void     crnet_winhttp___testing_skip_next_check(crnet_http_client client) {
	if (client)
		client->testing_skip = true;
}
uint32_t crnet_winhttp___testing_check_count(crnet_http_client client) { return client ? (uint32_t)crnet_atomic_load32(&client->testing_checks) : 0; }

/* The TLS floor's (card S107): what the next create or connect on the
 * instance meets (CRNET_TLS_FLOOR_TESTING_QUERY_FAILS, _SET_REFUSED). */
void crnet_winhttp___testing_tls_floor_next_create(crnet_instance instance, uint32_t flags);
void crnet_winhttp___testing_tls_floor_next_create(crnet_instance instance, uint32_t flags) {
	if (instance)
		instance->testing_tls_floor_next = flags;
}
#endif

/* The backend's side of a crnet_http_transfer_t, and the callback context
 * of its request handle - so it is freed only after WinHTTP has reported
 * that handle closing. */
struct crnet_win_http {
	struct crnet_http_transfer_t *owner;
	struct crnet_http_client_t   *client;

	HINTERNET connect;
	HINTERNET request;
	bool      has_context; // WinHTTP calls back for `request` from here on
	// The request handle is closed by whichever gets there first - the
	// callback turning a certificate away, an abort, or destroy - and this
	// is how the others know not to.
	LONG request_closing;

	HANDLE        abort_event; // set by abort and never reset
	volatile LONG aborted;
	HANDLE        closed_event; // WinHTTP is done with the request handle

	// The operation in flight. The callback writes the outcome and sets
	// the event; the calling thread reads the outcome after the event. The
	// event is reset by hand as each operation begins, so that a wait set
	// can look at it without taking it.
	bool   operation_pending;
	HANDLE step_event;
	DWORD  step_error; // 0 for none
	DWORD  step_bytes; // what a finished read delivered
	// The request line and headers are out. WinHTTP may hold the send's
	// completion back until the response arrives, so start waits for this
	// instead and leaves the completion in flight.
	HANDLE sent_event;
	// Start returned before either event came: send or receive_response
	// carries it on first (crnetshared.h, the HTTP backend contract).
	bool start_pending;

	// Guards `wait_set`: the callback and abort notify the set with it
	// held, so a detach that takes it is followed by no notify.
	CRITICAL_SECTION         lock;
	struct crnet_wait_set_t *wait_set;
	// The callback turned the server's certificate away and closed the
	// request, and why.
	bool          tls_refused;
	crnet_error tls_reason;

	// The client's address policy on this request, and the peer (card
	// S101); under `lock`.
	struct crnet_win_guard guard;

	// The request body goes through here on its way to WinHTTP.
	uint8_t *write_buffer;
	bool     final_chunk_written; // an unsized body's closing chunk
	bool     response_asked;      // WinHttpReceiveResponse has been called

	// The response body comes through here on its way out.
	uint8_t *read_buffer;
	DWORD    read_size;
	DWORD    read_offset;
	bool     read_pending; // the operation in flight is a read
	bool     body_ended;
};

/* Tells the transfer's wait set, if it is in one, that what a call would
 * find may have changed. After the event that says what. */
static void crnet_win_http_notify(struct crnet_win_http *http) {
	EnterCriticalSection(&http->lock);
	crnet_wait_set_notify(http->wait_set);
	LeaveCriticalSection(&http->lock);
}

/* The policy closed the request (card S101), or a redirect it may not
 * follow: the waiting call's ERROR_WINHTTP_OPERATION_CANCELLED is told
 * apart from an abort by the guard (crnet_win_http_failed). */
static void crnet_win_http_close_by_policy(struct crnet_win_http *http, HINTERNET handle) {
	if (crnet_atomic_exchange32((volatile int32_t *)&http->request_closing, 1) == 0)
		WinHttpCloseHandle(handle);
	http->step_error = ERROR_WINHTTP_OPERATION_CANCELLED;
	SetEvent(http->step_event);
	crnet_win_http_notify(http);
}

static void CALLBACK crnet_win_http_callback(
    HINTERNET handle,
    DWORD_PTR context,
    DWORD status,
    LPVOID information,
    DWORD information_length) {
	struct crnet_win_http *http = (struct crnet_win_http *)context;
	if (!http)
		return; // the session and connect handles carry no context

	switch (status) {
	case WINHTTP_CALLBACK_STATUS_CONNECTING_TO_SERVER:
		EnterCriticalSection(&http->lock);
		crnet_win_guard_connecting(&http->guard, (const wchar_t *)information);
		LeaveCriticalSection(&http->lock);
		break;

	case WINHTTP_CALLBACK_STATUS_REDIRECT: {
		EnterCriticalSection(&http->lock);
		const bool go_on = crnet_win_guard_redirect(&http->guard, (const wchar_t *)information, false);
		LeaveCriticalSection(&http->lock);
		if (!go_on) {
		crnet_win_http_close_by_policy(http, handle);
		}
		break;
	}

	case WINHTTP_CALLBACK_STATUS_SENDING_REQUEST: {
		// The address policy first (card S101): closing the handle here
		// keeps the request from going out to a refused address, and a
		// refusal is the result even where the certificate is wrong too.
		EnterCriticalSection(&http->lock);
		const bool sendable = crnet_win_guard_sending(&http->guard, handle);
		LeaveCriticalSection(&http->lock);
		if (!sendable) {
		crnet_win_http_close_by_policy(http, handle);
			break;
		}
		// Closing the handle here, rather than leaving it to the waiting
		// thread, is what keeps the request from going out to a server whose
		// certificate was turned away. A redirect comes through here again
		// for the server it leads to.
		if (!crnet_win_tls_accepts(handle, &http->client->tls, &http->tls_reason)) {
			http->tls_refused = true;
			if (InterlockedExchange(&http->request_closing, 1) == 0)
				WinHttpCloseHandle(handle);
			http->step_error = ERROR_WINHTTP_SECURE_FAILURE;
			SetEvent(http->step_event);
			crnet_win_http_notify(http);
		}
		break;
	}

	case WINHTTP_CALLBACK_STATUS_REQUEST_SENT:
		SetEvent(http->sent_event);
		crnet_win_http_notify(http);
		break;
	case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE: {
		// Under a policy, a hop that went out unchecked is never passed.
		EnterCriticalSection(&http->lock);
		const bool checked = crnet_win_guard_headers(&http->guard);
		LeaveCriticalSection(&http->lock);
		if (!checked) {
		crnet_win_http_close_by_policy(http, handle);
			break;
		}
		http->step_error = ERROR_SUCCESS;
		SetEvent(http->step_event);
		crnet_win_http_notify(http);
		break;
	}
	case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE:
	case WINHTTP_CALLBACK_STATUS_WRITE_COMPLETE:
		http->step_error = ERROR_SUCCESS;
		SetEvent(http->step_event);
		crnet_win_http_notify(http);
		break;

	case WINHTTP_CALLBACK_STATUS_READ_COMPLETE:
		http->step_error = ERROR_SUCCESS;
		http->step_bytes = information_length;
		SetEvent(http->step_event);
		crnet_win_http_notify(http);
		break;

	case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR: {
		const WINHTTP_ASYNC_RESULT *failed = (const WINHTTP_ASYNC_RESULT *)information;
		http->step_error                   = failed->dwError ? failed->dwError : ERROR_WINHTTP_CONNECTION_ERROR;
		SetEvent(http->step_event);
		crnet_win_http_notify(http);
		break;
	}

	case WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING:
		SetEvent(http->closed_event);
		break;

	default:
		break;
	}
}

void crnet_http_client_destroy(crnet_http_client client) {
	if (!client)
		return;
	if (CR_STALE(client, "crnet_http_client_destroy", "client"))
		return;
	if (client->session)
		WinHttpCloseHandle(client->session);
	CR_KILL(client);
	const CR_ALLOCATOR allocator = client->head.allocator;
	crnet_win_tls_free(&allocator, &client->tls);
	crnet_address_policy_free(&allocator, client->policy);
	cr_string_free(&allocator, client->head.debug_name);
	CR_RETIRE(CR_QUARANTINE_OF(client), &allocator, struct crnet_http_client_t, client);
}

CR_RESULT crnet_http_client_create(
    crnet_instance instance,
    const crnet_http_client_desc *desc,
    crnet_http_client *out_client) {
	if (!out_client)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	*out_client = NULL;
	if (!instance)
		return CR_RESULT_NET_INVALID_INSTANCE;
	if (CR_STALE(instance, "crnet_http_client_create", "instance"))
		return CR_RESULT_NET_INVALID_INSTANCE;
	if (!desc)
		return CR_RESULT_NULL_DESC;
	const crnet_address_policy_desc *policy_desc = NULL;
	const crnet_tls_floor_desc      *floor_desc  = NULL;
	const CR_RESULT                  base_sr     = crnet_desc_chain_find(&desc->base, CR_STRUCT_TYPE_NET_HTTP_CLIENT_DESC, &policy_desc, &floor_desc);
	if (base_sr != CR_SUCCESS)
		return base_sr;

	const CR_ALLOCATOR *allocator = &instance->head.allocator;
	struct crnet_proxy  proxy;
	CR_RESULT            result = crnet_tls_desc_check(&desc->tls);
	if (!CR_FAILED(result))
		result = crnet_tls_floor_check(floor_desc);
	if (!CR_FAILED(result))
		result = crnet_proxy_parse(allocator, &desc->proxy, &proxy);
	else
		memset(&proxy, 0, sizeof(proxy));
	if (!CR_FAILED(result) && policy_desc)
		result = crnet_address_policy_check(policy_desc, desc->proxy.mode);
	if (CR_FAILED(result)) {
		crnet_proxy_free(allocator, &proxy);
		return result;
	}
	struct crnet_http_client_t *client = CR_NEW_ZEROED(allocator, struct crnet_http_client_t);
	if (!client) {
		crnet_proxy_free(allocator, &proxy);
		return CR_RESULT_OUT_OF_MEMORY;
	}
	client->head.allocator = *allocator;
	CR_BIRTH_IN(client, &instance->quarantine);
	client->instance       = instance;
	const uint32_t testing = crnet_win_floor_testing(instance);
	// The policy's copy, then whether WinHTTP checks by its latest point
	// (and keeps a session's connections to it).
	result = crnet_address_policy_take(allocator, policy_desc, desc->proxy.mode, crnet_http_backend_address_check(instance), &client->policy);
	if (!CR_FAILED(result))
		result = crnet_win_tls_create(allocator, &desc->tls, &client->tls);
	client->tls.floor = crnet_tls_floor_version(floor_desc);
	if (!CR_FAILED(result)) {
		client->session = crnet_win_open_session(allocator, &proxy);
		// Set on the session before any other handle exists, so each
		// inherits it: the callback, the floor's narrowed set (card S107),
		// and under a policy or a floor no connection shared with another
		// session of the process. A session's failure records nothing, as
		// before.
		DWORD floor_error = ERROR_SUCCESS;
		if (!client->session || WinHttpSetStatusCallback(client->session, crnet_win_http_callback, CRNET_WIN_CALLBACK_FLAGS, 0) == WINHTTP_INVALID_STATUS_CALLBACK)
			result = CR_RESULT_GENERAL_FAILURE;
		else
			result = crnet_win_floor_apply(client->session, client->tls.floor, testing, CR_RESULT_GENERAL_FAILURE, &floor_error);
		if (!CR_FAILED(result) && client->policy && !crnet_win_session_private(client->session))
			result = CR_RESULT_NET_UNSUPPORTED;
	}
	crnet_proxy_free(allocator, &proxy);
	if (CR_FAILED(result)) {
		crnet_http_client_destroy(client);
		return result;
	}

	*out_client = client;
	return CR_SUCCESS;
}

crnet_instance crnet_http_client_instance(crnet_http_client client) { return client ? client->instance : NULL; }

/* Milliseconds left of `timeout_ms` since `start`, for a Win32 wait. */
static DWORD crnet_win_remaining(ULONGLONG start, uint32_t timeout_ms) {
	if (timeout_ms == CRNET_WAIT_FOREVER)
		return INFINITE;
	ULONGLONG elapsed = GetTickCount64() - start;
	if (elapsed >= timeout_ms)
		return 0;
	ULONGLONG left = timeout_ms - elapsed;
	return left >= INFINITE ? INFINITE - 1 : (DWORD)left;
}

/* The record and the result for something WinHTTP reported, `error` being
 * its code. A certificate the callback turned away, and an abort, both
 * close the request under WinHTTP, which then reports whatever it makes of
 * that; they are told apart here by what was done, not by its code. */
static CR_RESULT crnet_win_http_failed(struct crnet_win_http *http, DWORD error, CR_RESULT otherwise) {
	if (InterlockedCompareExchange(&http->aborted, 0, 0) != 0)
		return CR_RESULT_NET_ABORTED;
	// The policy's own doing, or a refused redirect: nothing recorded.
	EnterCriticalSection(&http->lock);
	const CR_RESULT own = crnet_win_guard_result(&http->guard, error);
	LeaveCriticalSection(&http->lock);
	if (CR_FAILED(own))
		return own;
	if (http->tls_refused) {
		http->owner->error = http->tls_reason;
		return CR_RESULT_NET_TLS_FAILED;
	}
	// Under a floor, a TLS hop whose connection broke before its request
	// went out (12030) is the handshake's failure (card S107).
	if (error == ERROR_WINHTTP_CONNECTION_ERROR && http->client->tls.floor != CRNET_TLS_VERSION_NONE) {
		EnterCriticalSection(&http->lock);
		const bool before_request = http->guard.hop_secure && !http->guard.hop_sent;
		LeaveCriticalSection(&http->lock);
		if (before_request)
			return crnet_error_record(&http->owner->error, CR_RESULT_NET_TLS_FAILED, CR_PLATFORM_ERROR_SOURCE_WIN32, error, NULL);
	}
	return crnet_win_failed(&http->owner->error, error, otherwise);
}

/* Waits for the operation in flight, if there is one. CR_SUCCESS when
 * none is left; CR_RESULT_NET_TIMED_OUT with it still in flight, for a
 * later call to wait on again; or how it failed, `otherwise` being the
 * result for a failure WinHTTP's code says nothing closer about. */
static CR_RESULT crnet_win_http_wait(struct crnet_win_http *http, ULONGLONG start, uint32_t timeout_ms, CR_RESULT otherwise) {
	if (!http->operation_pending)
		return CR_SUCCESS;
	// Abort is listed first so it wins when both are set.
	HANDLE waits[2] = {http->abort_event, http->step_event};
	DWORD  waited   = WaitForMultipleObjects(2, waits, FALSE, crnet_win_remaining(start, timeout_ms));
	if (waited == WAIT_OBJECT_0)
		return CR_RESULT_NET_ABORTED;
	if (waited != WAIT_OBJECT_0 + 1)
		return CR_RESULT_NET_TIMED_OUT;
	http->operation_pending = false;
	if (http->step_error == ERROR_SUCCESS)
		return CR_SUCCESS;
	return crnet_win_http_failed(http, http->step_error, otherwise);
}

/* Waits for WinHttpSendRequest to have put the request line and headers on
 * the wire. Its completion is left in flight when it hasn't come yet, for
 * the next call to wait on: WinHTTP may hold that back until the response
 * arrives, and start must not wait for the response. */
static CR_RESULT crnet_win_http_wait_sent(struct crnet_win_http *http, ULONGLONG start, uint32_t timeout_ms) {
	// Abort is listed first so it wins, and the completion before sent so a
	// failure is reported here rather than by the next call.
	HANDLE waits[3] = {http->abort_event, http->step_event, http->sent_event};
	DWORD  waited   = WaitForMultipleObjects(3, waits, FALSE, crnet_win_remaining(start, timeout_ms));
	if (waited == WAIT_OBJECT_0)
		return CR_RESULT_NET_ABORTED;
	if (waited == WAIT_OBJECT_0 + 2)
		return CR_SUCCESS;
	if (waited != WAIT_OBJECT_0 + 1)
		return CR_RESULT_NET_TIMED_OUT;
	http->operation_pending = false;
	if (http->step_error == ERROR_SUCCESS)
		return CR_SUCCESS;
	return crnet_win_http_failed(http, http->step_error, CR_RESULT_NET_HTTP_FAILED);
}

/* Status and headers of a request whose response has started arriving.
 * These are already in WinHTTP's hands, so nothing here waits. Called on
 * the caller's thread, from receive_response; everything is made and freed
 * through `allocator`, the transfer's. */
static CR_RESULT crnet_win_read_headers(const CR_ALLOCATOR *allocator, HINTERNET request, struct crnet_http_head *head) {
	DWORD status      = 0;
	DWORD status_size = sizeof(status);
	if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size,
	                         WINHTTP_NO_HEADER_INDEX))
		return CR_RESULT_NET_HTTP_FAILED;
	head->status = status;

	// The first call only reports the size, by failing.
	DWORD raw_size = 0;
	WinHttpQueryHeaders(request, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, WINHTTP_NO_OUTPUT_BUFFER, &raw_size, WINHTTP_NO_HEADER_INDEX);
	if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || raw_size == 0)
		return CR_RESULT_NET_HTTP_FAILED;
	// The query below rewrites `raw_size` with what it copied, so the size
	// the block is freed with is kept apart.
	const DWORD raw_capacity = raw_size;
	wchar_t    *raw          = (wchar_t *)cr_allocate(allocator, raw_capacity, CR_ALIGNOF(wchar_t));
	if (!raw)
		return CR_RESULT_OUT_OF_MEMORY;
	if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, raw, &raw_size, WINHTTP_NO_HEADER_INDEX)) {
		cr_free(allocator, raw, raw_capacity, CR_ALIGNOF(wchar_t));
		return CR_RESULT_NET_HTTP_FAILED;
	}
	const CR_RESULT added = crnet_win_add_raw_headers(allocator, raw, raw_size / sizeof(wchar_t), head);
	cr_free(allocator, raw, raw_capacity, CR_ALIGNOF(wchar_t));
	return added;
}

CR_RESULT crnet_win_add_raw_headers(const CR_ALLOCATOR *allocator, const wchar_t *raw, size_t wide_count, struct crnet_http_head *head) {
	if (wide_count == 0)
		return CR_SUCCESS;
	if (wide_count > INT_MAX)
		return CR_RESULT_NET_HTTP_FAILED;
	int   utf8_size = WideCharToMultiByte(CP_UTF8, 0, raw, (int)wide_count, NULL, 0, NULL, NULL);
	char *utf8      = utf8_size > 0 ? (char *)cr_allocate(allocator, (size_t)utf8_size, 1) : NULL;
	if (!utf8 || WideCharToMultiByte(CP_UTF8, 0, raw, (int)wide_count, utf8, utf8_size, NULL, NULL) <= 0) {
		if (utf8)
			cr_free(allocator, utf8, (size_t)utf8_size, 1);
		return CR_RESULT_OUT_OF_MEMORY;
	}

	// Line by line, in the order sent; a name that repeats is joined onto
	// its first value as each line is added.
	bool stored = true;
	int  start  = 0;
	for (int i = 0; i < utf8_size && stored; ++i) {
		if (utf8[i] != '\n')
			continue;
		stored = crnet_head_add_header_line(allocator, head, utf8 + start, (size_t)(i - start));
		start  = i + 1;
	}
	cr_free(allocator, utf8, (size_t)utf8_size, 1);
	return stored ? CR_SUCCESS : CR_RESULT_OUT_OF_MEMORY;
}

/* Closes the request handle unless something already has. From any
 * thread. */
static void crnet_win_http_close_request(struct crnet_win_http *http) {
	if (http->request && InterlockedExchange(&http->request_closing, 1) == 0)
		WinHttpCloseHandle(http->request);
}

void crnet_http_backend_peer_record(struct crnet_http_transfer_t *transfer, struct crnet_peer_record *out_record) {
	struct crnet_win_http *http = (struct crnet_win_http *)transfer->backend;
	EnterCriticalSection(&http->lock);
	*out_record = http->guard.record;
	LeaveCriticalSection(&http->lock);
}

CR_RESULT crnet_http_backend_create(struct crnet_http_transfer_t *transfer) {
	const CR_ALLOCATOR    *allocator = &transfer->head.allocator;
	struct crnet_win_http *http      = CR_NEW_ZEROED(allocator, struct crnet_win_http);
	if (!http)
		return CR_RESULT_OUT_OF_MEMORY;
	InitializeCriticalSection(&http->lock);
	http->owner        = transfer;
	http->client       = transfer->client;
	http->guard.policy         = http->client->policy;
	http->guard.testing_skip   = http->client->testing_skip;
	http->guard.testing_checks = &http->client->testing_checks;
	http->client->testing_skip = false;
	http->abort_event  = CreateEventW(NULL, TRUE, FALSE, NULL);
	http->closed_event = CreateEventW(NULL, TRUE, FALSE, NULL);
	http->step_event   = CreateEventW(NULL, TRUE, FALSE, NULL);
	http->sent_event   = CreateEventW(NULL, TRUE, FALSE, NULL);
	http->write_buffer = (uint8_t *)cr_allocate(allocator, CRNET_WIN_HTTP_BUFFER_SIZE + CRNET_WIN_HTTP_CHUNK_FRAME, 1);
	http->read_buffer  = (uint8_t *)cr_allocate(allocator, CRNET_WIN_HTTP_BUFFER_SIZE, 1);
	transfer->backend  = http;
	if (!http->abort_event || !http->closed_event || !http->step_event || !http->sent_event || !http->write_buffer || !http->read_buffer) {
		crnet_http_backend_destroy(transfer);
		return CR_RESULT_OUT_OF_MEMORY;
	}
	return CR_SUCCESS;
}

void crnet_http_backend_destroy(struct crnet_http_transfer_t *transfer) {
	struct crnet_win_http *http = (struct crnet_win_http *)transfer->backend;
	if (!http)
		return;
	// Closing the request is what stops whatever was in flight on it. A
	// response that was read to its end has left its connection with the
	// session; any other takes its connection with it.
	if (http->request) {
		crnet_win_http_close_request(http);
		if (http->has_context)
			WaitForSingleObject(http->closed_event, INFINITE);
	}
	if (http->connect)
		WinHttpCloseHandle(http->connect);
	if (http->abort_event)
		CloseHandle(http->abort_event);
	if (http->closed_event)
		CloseHandle(http->closed_event);
	if (http->step_event)
		CloseHandle(http->step_event);
	if (http->sent_event)
		CloseHandle(http->sent_event);
	// After the request handle has closed: the callback no longer reaches
	// this. Both buffers are of fixed sizes.
	const CR_ALLOCATOR *allocator = &transfer->head.allocator;
	cr_free(allocator, http->write_buffer, CRNET_WIN_HTTP_BUFFER_SIZE + CRNET_WIN_HTTP_CHUNK_FRAME, 1);
	cr_free(allocator, http->read_buffer, CRNET_WIN_HTTP_BUFFER_SIZE, 1);
	DeleteCriticalSection(&http->lock);
	CR_DELETE(allocator, struct crnet_win_http, http);
	transfer->backend = NULL;
}

void crnet_http_backend_abort(struct crnet_http_transfer_t *transfer) {
	struct crnet_win_http *http = (struct crnet_win_http *)transfer->backend;
	InterlockedExchange(&http->aborted, 1);
	SetEvent(http->abort_event);
	// A set it is in names it: every call now returns at once (C7.9).
	crnet_win_http_notify(http);
	// Not needed to end the wait, which the event does; it stops the
	// request going on under a caller that has stopped waiting for it.
	crnet_win_http_close_request(http);
}

/* Marks an operation in flight, before the WinHTTP call that starts it. */
static void crnet_win_http_begin(struct crnet_win_http *http) {
	ResetEvent(http->step_event);
	http->operation_pending = true;
}

/* Carries on a start that returned before the request was out, within
 * this call's limit. CR_SUCCESS once it is out; CR_RESULT_NET_TIMED_OUT
 * while it isn't; otherwise how the start failed. */
static CR_RESULT crnet_win_http_carry_start(struct crnet_win_http *http, ULONGLONG start, uint32_t timeout_ms) {
	if (!http->start_pending)
		return CR_SUCCESS;
	CR_RESULT result = crnet_win_http_wait_sent(http, start, timeout_ms);
	if (result != CR_RESULT_NET_TIMED_OUT)
		http->start_pending = false;
	return result;
}

/* Whether a manual-reset event is set, without waiting or taking it. */
static bool crnet_win_event_is_set(HANDLE event) { return WaitForSingleObject(event, 0) == WAIT_OBJECT_0; }

// For a wait set (see the end of crnetshared.h). WinHTTP reports through
// the status callback, which notifies the set; a wait on the set is a call
// on the transfer, so what the calling thread keeps is read here without a
// lock, and the callback's news through its events.

void crnet_http_backend_wait_attach(struct crnet_http_transfer_t *transfer, struct crnet_wait_set_t *set) {
	struct crnet_win_http *http = (struct crnet_win_http *)transfer->backend;
	EnterCriticalSection(&http->lock);
	http->wait_set = set;
	LeaveCriticalSection(&http->lock);
}

void crnet_http_backend_wait_detach(struct crnet_http_transfer_t *transfer) {
	struct crnet_win_http *http = (struct crnet_win_http *)transfer->backend;
	// Every notification is made with the lock held, so none is under way
	// once this has it.
	EnterCriticalSection(&http->lock);
	http->wait_set = NULL;
	LeaveCriticalSection(&http->lock);
}

uint32_t crnet_http_backend_wait_prepare(struct crnet_http_transfer_t *transfer, uint32_t wait_for, struct crnet_wait_poll *poll) {
	(void)poll;
	struct crnet_win_http *http = (struct crnet_win_http *)transfer->backend;
	// The operation in flight has finished (or there is none); it failed;
	// the request is out.
	const bool step_set = http->operation_pending && crnet_win_event_is_set(http->step_event);
	const bool settled  = !http->operation_pending || step_set;
	if (step_set && http->step_error != ERROR_SUCCESS)
		return wait_for; // the next call reports it
	const bool started = !http->start_pending || step_set || crnet_win_event_is_set(http->sent_event);

	uint32_t ready = 0;
	switch (transfer->phase) {
	case CRNET_HTTP_PHASE_SENDING:
		// send takes bytes once the request is out and the write before has
		// gone; receive_response may begin once a sized body is all in.
		if (started && settled) {
			ready |= CRNET_WAIT_FOR_ROOM;
			if (transfer->body != CRNET_HTTP_BODY_SIZED || transfer->body_sent == transfer->body_size)
				ready |= CRNET_WAIT_FOR_INCOMING;
		}
		break;
	case CRNET_HTTP_PHASE_AWAITING:
		// The response has come, or - the step before it done - the next
		// receive_response has its own step to take: the closing chunk of
		// an unsized body, or asking for the response, which only a call
		// makes.
		if (started && settled)
			ready |= CRNET_WAIT_FOR_INCOMING;
		ready |= CRNET_WAIT_FOR_ROOM; // send returns at once, out of order
		break;
	case CRNET_HTTP_PHASE_RESPONDED:
		if (http->read_offset < http->read_size || http->body_ended || step_set) {
			ready |= CRNET_WAIT_FOR_INCOMING;
		} else if ((wait_for & CRNET_WAIT_FOR_INCOMING) && !http->read_pending) {
			// WinHTTP reads nothing but when asked; the read recv would start
			// is started here, and recv takes it over. One that can't be
			// started names the transfer, and recv's own try says why.
			crnet_win_http_begin(http);
			http->read_pending = true;
			if (!WinHttpReadData(http->request, http->read_buffer, CRNET_WIN_HTTP_BUFFER_SIZE, NULL)) {
				http->operation_pending = false;
				http->read_pending      = false;
				ready |= CRNET_WAIT_FOR_INCOMING;
			}
		}
		ready |= CRNET_WAIT_FOR_ROOM;
		break;
	default:
		break;
	}
	return ready;
}

bool crnet_http_backend_aborted(struct crnet_http_transfer_t *transfer) {
	return InterlockedCompareExchange(&((struct crnet_win_http *)transfer->backend)->aborted, 0, 0) != 0;
}

/* Adds one header line of Carrottus Net's own to a request. */
static bool crnet_win_http_add_line(HINTERNET request, const wchar_t *line) {
	return WinHttpAddRequestHeaders(request, line, (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE) ? true : false;
}

CR_RESULT crnet_http_backend_start(
    struct crnet_http_transfer_t *transfer,
    const crnet_http_transfer_desc *desc,
    enum crnet_accept_encoding encoding) {
	struct crnet_win_http *http  = (struct crnet_win_http *)transfer->backend;
	ULONGLONG                start = GetTickCount64();

	const CR_ALLOCATOR  *allocator = &transfer->head.allocator;
	struct crnet_win_url url;
	CR_RESULT             result = crnet_win_crack(allocator, desc->url, false, &url);
	if (CR_FAILED(result)) {
		crnet_win_url_free(allocator, &url);
		return result;
	}
	size_t    method_count = 0;
	wchar_t  *method       = crnet_win_wide(allocator, desc->method, &method_count);
	DWORD_PTR context      = (DWORD_PTR)http;

	result = CR_RESULT_NET_HTTP_FAILED;
	if (!method) {
		result = CR_RESULT_DESC_INVALID_PARAMETERS; // not UTF-8
		goto done;
	}
	// The first hop's scheme, for the floor's staged mapping (card S107).
	EnterCriticalSection(&http->lock);
	http->guard.hop_secure = url.secure;
	http->guard.hop_sent   = false;
	LeaveCriticalSection(&http->lock);
	http->connect = WinHttpConnect(http->client->session, url.host, url.port, 0);
	if (!http->connect) {
		result = crnet_win_http_failed(http, GetLastError(), CR_RESULT_NET_CONNECT_FAILED);
		goto done;
	}
	// The method goes out as given; WinHTTP takes nothing from it.
	http->request = WinHttpOpenRequest(http->connect, method, url.path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, url.secure ? WINHTTP_FLAG_SECURE : 0);
	if (!http->request) {
		result = crnet_win_http_failed(http, GetLastError(), CR_RESULT_NET_HTTP_FAILED);
		goto done;
	}

	// From here WinHTTP calls back with the transfer until it reports this
	// handle closing, which destroy waits for.
	if (!WinHttpSetOption(http->request, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof(context))) {
		result = crnet_win_http_failed(http, GetLastError(), CR_RESULT_NET_HTTP_FAILED);
		goto done;
	}
	http->has_context = true;

	// WinHTTP's own limits off; the waits here are the only timer.
	WinHttpSetTimeouts(http->request, 0, 0, 0, 0);
	{
		DWORD redirects = desc->follow_redirects ? WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS : WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
		WinHttpSetOption(http->request, WINHTTP_OPTION_REDIRECT_POLICY, &redirects, sizeof(redirects));
	}
	crnet_win_disable_features(http->request);
	if (!crnet_win_tls_apply(http->request, &http->client->tls, url.secure)) {
		result = crnet_win_http_failed(http, GetLastError(), CR_RESULT_NET_TLS_FAILED);
		goto done;
	}
#ifdef WINHTTP_OPTION_DECOMPRESSION
	// The option makes WinHTTP decode, and also has it send an
	// Accept-Encoding of its own over any the caller gave. So for a caller
	// that sent `identity` it is left off: WinHTTP then asks for nothing
	// compressed, and the caller's header is the one that goes out.
	if (encoding == CRNET_ACCEPT_ENCODING_STACK) {
		DWORD decompression = WINHTTP_DECOMPRESSION_FLAG_ALL;
		WinHttpSetOption(http->request, WINHTTP_OPTION_DECOMPRESSION, &decompression, sizeof(decompression));
	}
#else
	(void)encoding;
#endif

	result = crnet_win_add_headers(allocator, http->request, desc->headers, desc->header_count);
	if (CR_FAILED(result))
		goto done;

	// What the request says of its body is written here, from the desc and
	// from nothing about the method. A sized body is announced by header
	// rather than through WinHttpSendRequest's own length, which is 32 bits
	// wide; WinHTTP takes the header's word when that length is left at 0.
	// An unsized body is announced as chunked, and WinHTTP leaves the
	// chunking itself to whoever writes the body, which is done in send.
	if (transfer->body == CRNET_HTTP_BODY_SIZED) {
		wchar_t line[64];
		swprintf(line, sizeof(line) / sizeof(line[0]), L"Content-Length: %llu\r\n", (unsigned long long)transfer->body_size);
		if (!crnet_win_http_add_line(http->request, line)) {
			result = crnet_win_http_failed(http, GetLastError(), CR_RESULT_NET_HTTP_FAILED);
			goto done;
		}
	} else if (transfer->body == CRNET_HTTP_BODY_UNSIZED) {
		if (!crnet_win_http_add_line(http->request, L"Transfer-Encoding: chunked\r\n")) {
			result = crnet_win_http_failed(http, GetLastError(), CR_RESULT_NET_HTTP_FAILED);
			goto done;
		}
	}

	// Connects, does the TLS handshake and sends the request line and
	// headers; the body, if any, follows in pieces.
	// Begun whatever the limit, CRNET_NO_WAIT included (crnet.h, "Steps"):
	// out of time, the request goes on and the next call carries it on.
	crnet_win_http_begin(http);
	if (!WinHttpSendRequest(http->request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, WINHTTP_IGNORE_REQUEST_TOTAL_LENGTH, context)) {
		http->operation_pending = false;
		result                  = crnet_win_http_failed(http, GetLastError(), CR_RESULT_NET_HTTP_FAILED);
		goto done;
	}
	http->start_pending = true;
	result              = crnet_win_http_carry_start(http, start, desc->timeout_ms);

done:
	crnet_win_wide_free(allocator, method, method_count);
	crnet_win_url_free(allocator, &url);
	return result;
}

CR_RESULT crnet_http_backend_send(
    struct crnet_http_transfer_t *transfer,
    const void *data,
    size_t size,
    uint32_t timeout_ms,
    size_t *out_sent) {
	struct crnet_win_http *http  = (struct crnet_win_http *)transfer->backend;
	ULONGLONG                start = GetTickCount64();

	// The start may not have got the request out yet, and the write before
	// this one may still be on its way out of the buffer this one needs.
	// Out of time here means nothing of this call's was taken.
	CR_RESULT result = crnet_win_http_carry_start(http, start, timeout_ms);
	if (CR_FAILED(result))
		return result;
	result = crnet_win_http_wait(http, start, timeout_ms, CR_RESULT_NET_SEND_FAILED);
	if (CR_FAILED(result))
		return result;

	size_t bytes = size < CRNET_WIN_HTTP_BUFFER_SIZE ? size : CRNET_WIN_HTTP_BUFFER_SIZE;
	DWORD  total = 0;
	if (transfer->body == CRNET_HTTP_BODY_UNSIZED) {
		// One chunk: the piece's length in hex, a line ending, the piece,
		// a line ending.
		int prefix = snprintf((char *)http->write_buffer, CRNET_WIN_HTTP_CHUNK_FRAME - 2, "%zX\r\n", bytes);
		memcpy(http->write_buffer + prefix, data, bytes);
		memcpy(http->write_buffer + prefix + bytes, "\r\n", 2);
		total = (DWORD)(prefix + bytes + 2);
	} else {
		memcpy(http->write_buffer, data, bytes);
		total = (DWORD)bytes;
	}

	// Handed over, the bytes count as sent: the write is left to finish by
	// itself, and if it fails the next call is the one that hears of it.
	crnet_win_http_begin(http);
	if (!WinHttpWriteData(http->request, http->write_buffer, total, NULL)) {
		http->operation_pending = false;
		return crnet_win_http_failed(http, GetLastError(), CR_RESULT_NET_SEND_FAILED);
	}
	*out_sent = bytes;
	return CR_SUCCESS;
}

CR_RESULT crnet_http_backend_receive_response(
    struct crnet_http_transfer_t *transfer,
    uint32_t timeout_ms) {
	struct crnet_win_http *http  = (struct crnet_win_http *)transfer->backend;
	ULONGLONG                start = GetTickCount64();

	// Whatever is in flight comes first: the start, a write, the closing
	// chunk, or - on a call made again after running out of time - the
	// wait for the response itself.
	CR_RESULT result = crnet_win_http_carry_start(http, start, timeout_ms);
	if (CR_FAILED(result))
		return result;
	result = crnet_win_http_wait(http, start, timeout_ms, CR_RESULT_NET_HTTP_FAILED);
	if (CR_FAILED(result))
		return result;

	if (!http->response_asked) {
		// An unsized body ends with a chunk of no length.
		if (transfer->body == CRNET_HTTP_BODY_UNSIZED && !http->final_chunk_written) {
			memcpy(http->write_buffer, "0\r\n\r\n", 5);
			crnet_win_http_begin(http);
			if (!WinHttpWriteData(http->request, http->write_buffer, 5, NULL)) {
				http->operation_pending = false;
				return crnet_win_http_failed(http, GetLastError(), CR_RESULT_NET_HTTP_FAILED);
			}
			http->final_chunk_written = true;
			result                    = crnet_win_http_wait(http, start, timeout_ms, CR_RESULT_NET_HTTP_FAILED);
			if (CR_FAILED(result))
				return result;
		}

		// Said once: the request is complete, and the response is wanted.
		crnet_win_http_begin(http);
		if (!WinHttpReceiveResponse(http->request, NULL)) {
			http->operation_pending = false;
			return crnet_win_http_failed(http, GetLastError(), CR_RESULT_NET_HTTP_FAILED);
		}
		http->response_asked = true;
		result               = crnet_win_http_wait(http, start, timeout_ms, CR_RESULT_NET_HTTP_FAILED);
		if (CR_FAILED(result))
			return result;
	}

	return crnet_win_read_headers(&transfer->head.allocator, http->request, &transfer->response);
}

CR_RESULT crnet_http_backend_recv(
    struct crnet_http_transfer_t *transfer,
    void *data,
    size_t size,
    uint32_t timeout_ms,
    size_t *out_received) {
	struct crnet_win_http *http  = (struct crnet_win_http *)transfer->backend;
	ULONGLONG                start = GetTickCount64();

	for (;;) {
		if (http->read_offset < http->read_size) {
			DWORD  left  = http->read_size - http->read_offset;
			size_t bytes = size < left ? size : left;
			memcpy(data, http->read_buffer + http->read_offset, bytes);
			http->read_offset += (DWORD)bytes;
			*out_received      = bytes;
			return CR_SUCCESS;
		}
		if (http->body_ended) {
			*out_received = 0;
			return CR_SUCCESS;
		}

		// Nothing is read from the server but when the caller asks: one
		// read is started, and a call that runs out of time leaves it in
		// flight for the next to wait on.
		if (!http->read_pending) {
			crnet_win_http_begin(http);
			http->read_pending = true;
			if (!WinHttpReadData(http->request, http->read_buffer, CRNET_WIN_HTTP_BUFFER_SIZE, NULL)) {
				http->operation_pending = false;
				http->read_pending      = false;
				return crnet_win_http_failed(http, GetLastError(), CR_RESULT_NET_RECV_FAILED);
			}
		}
		CR_RESULT result = crnet_win_http_wait(http, start, timeout_ms, CR_RESULT_NET_RECV_FAILED);
		if (CR_FAILED(result))
			return result;
		// WinHTTP hands the body over already decoded. A read of 0 bytes is
		// its end.
		http->read_pending = false;
		http->read_size    = http->step_bytes;
		http->read_offset  = 0;
		if (http->read_size == 0)
			http->body_ended = true;
	}
}

// --------------------------------------------------------------------------
// WebSocket
// --------------------------------------------------------------------------

// How much of a message WinHTTP is asked for at a time. A bigger message
// simply arrives in more parts.
#define CRNET_WIN_RECEIVE_BUFFER_SIZE (16 * 1024)

// Where the opening request has got to.
#define CRNET_WIN_OPEN_GOING    0 // no outcome yet
#define CRNET_WIN_OPEN_RESPONSE 1 // the response's headers are in
#define CRNET_WIN_OPEN_FAILED   2 // `request_error`, or a certificate turned away

struct crnet_websocket_t {
	cr_object_head head;
	// Set by create and only read after.
	crnet_instance instance;
	// Guards everything below that more than one thread touches, and every
	// WinHTTP call that takes the request or websocket handle: none of
	// those block in asynchronous mode, and holding the lock across them is
	// what keeps a handle from being closed by one thread while another is
	// about to pass it in.
	CRITICAL_SECTION lock;

	HINTERNET session;
	HINTERNET connect;
	HINTERNET request;   // the opening request
	HINTERNET websocket;
	// The handle values stay after closing - the callback tells the two
	// apart by them - so these say whether each may still be used.
	bool request_closed;
	bool websocket_closed;

	// The request and websocket handles carry this struct as their context,
	// and WinHTTP may call back for a handle until it reports that handle
	// closing. The struct is freed only after the last of them has.
	bool   has_context_handles;
	LONG   context_handles;
	HANDLE handles_closed_event;

	// Set by crnet_websocket_abort and never reset.
	HANDLE abort_event;
	bool   aborted;

	// The opening request, carried on by the callback (C7.3): where it has
	// got to, written under the lock; `request_event` is set once it has an
	// outcome and never reset. connect or connect_continue returns that
	// outcome once (`outcome_taken`), and only then is the socket `open`.
	bool   connect_called;
	int    open_stage; // CRNET_WIN_OPEN_*
	bool   outcome_taken;
	bool   open;
	HANDLE request_event;
	DWORD  request_error; // for CRNET_WIN_OPEN_FAILED

	// Receive. `buffer` is what WinHTTP writes into, never the caller's
	// memory: a receive can outlive the call that started it.
	HANDLE                         receive_event;
	bool                           receive_pending;
	bool                           has_chunk;
	uint8_t                        buffer[CRNET_WIN_RECEIVE_BUFFER_SIZE];
	DWORD                          chunk_size;
	DWORD                          chunk_offset;
	WINHTTP_WEB_SOCKET_BUFFER_TYPE chunk_type;
	uint64_t                       max_message_size;
	uint64_t                       message_size;

	// Nothing more will arrive, and why.
	bool     finished;
	bool     too_big;
	bool     peer_closed;
	uint16_t close_code;
	bool     close_requested;

	// Send: one message in flight (crnet.h, crnet_websocket_send). The
	// flags are written under the lock by the completion, which then sets
	// `send_event` (reset when a message is taken) and notifies the set.
	// `send_buffer` is WinHTTP's to read while a message is in flight, sized
	// to exactly the largest message so far, through the instance's
	// allocator, and freed by destroy only after every handle has closed.
	HANDLE   send_event;
	bool     send_in_flight;
	bool     send_failed; // a message failed on its way; `send_failure` says how
	DWORD    send_failure;
	uint8_t *send_buffer;
	uint64_t send_capacity;

	// Filled in by connect before the request exists. `tls_refused`: the
	// callback turned the server's certificate away and closed the request.
	struct crnet_win_tls tls;
	bool                   tls_refused;

	// By CRNET_ERROR_SIDE; each is written only by its side's caller.
	// `tls_reason` and `receive_error` are the callback's: why it turned a
	// certificate away, and what a receive failed with (under the lock).
	crnet_error errors[CRNET_ERROR_SIDE_COUNT];
	crnet_error tls_reason;
	DWORD         receive_error;

	// The wait set this socket is in, or NULL. Told, with the lock held,
	// whenever what a receive would find has changed.
	struct crnet_wait_set_t *wait_set;

	// The address policy's copy (card S101), set by connect, NULL for none,
	// and its checks on the opening request; under the lock.
	struct crnet_address_policy *policy;
	struct crnet_win_guard       guard;

	// The subprotocol the server chose (card S111): copied from the 101
	// before the upgrade is completed, and `protocol_ready` set once it
	// has been, both inside connect or continue, before they return the
	// success; only read after, with no lock (crnet.h,
	// crnet_websocket_get_protocol()). A copy may exist without
	// `protocol_ready`, after an upgrade that failed: destroy frees it.
	bool     protocol_ready;
	char    *protocol;
	uint32_t protocol_length;
	size_t   protocol_capacity;
};

/* The opening has failed, with `error`, unless it already had an outcome:
 * recorded, its waiter woken and its set told. Called with the lock held. */
static void crnet_win_websocket_open_ended(struct crnet_websocket_t *socket, DWORD error) {
	if (socket->open_stage != CRNET_WIN_OPEN_GOING)
		return;
	socket->open_stage    = CRNET_WIN_OPEN_FAILED;
	socket->request_error = error;
	SetEvent(socket->request_event);
	crnet_wait_set_notify(socket->wait_set);
}

static void CALLBACK crnet_win_websocket_callback(
    HINTERNET handle,
    DWORD_PTR context,
    DWORD status,
    LPVOID information,
    DWORD information_length) {
	(void)information_length;
	struct crnet_websocket_t *socket = (struct crnet_websocket_t *)context;
	if (!socket)
		return; // the session and connect handles carry no context

	switch (status) {
	case WINHTTP_CALLBACK_STATUS_CONNECTING_TO_SERVER:
		EnterCriticalSection(&socket->lock);
		crnet_win_guard_connecting(&socket->guard, (const wchar_t *)information);
		LeaveCriticalSection(&socket->lock);
		break;

	case WINHTTP_CALLBACK_STATUS_REDIRECT:
		if (handle == socket->request) {
			EnterCriticalSection(&socket->lock);
			const bool go_on = crnet_win_guard_redirect(&socket->guard, (const wchar_t *)information, true);
			LeaveCriticalSection(&socket->lock);
			if (!go_on) {
			EnterCriticalSection(&socket->lock);
			if (!socket->request_closed) {
				socket->request_closed = true;
				WinHttpCloseHandle(socket->request);
			}
			crnet_win_websocket_open_ended(socket, ERROR_WINHTTP_OPERATION_CANCELLED);
			LeaveCriticalSection(&socket->lock);
			}
		}
		break;

	case WINHTTP_CALLBACK_STATUS_SENDING_REQUEST:
		// The address policy first (card S101): the opening request goes
		// out to no refused address.
		if (handle == socket->request) {
			EnterCriticalSection(&socket->lock);
			const bool sendable = crnet_win_guard_sending(&socket->guard, handle);
			LeaveCriticalSection(&socket->lock);
			if (!sendable) {
			EnterCriticalSection(&socket->lock);
			if (!socket->request_closed) {
				socket->request_closed = true;
				WinHttpCloseHandle(socket->request);
			}
			crnet_win_websocket_open_ended(socket, ERROR_WINHTTP_OPERATION_CANCELLED);
			LeaveCriticalSection(&socket->lock);
				break;
			}
		}
		// Closing the handle here, rather than leaving it to the waiting
		// thread, is what keeps the opening request from going out to a
		// server whose certificate was turned away.
		if (handle == socket->request && !crnet_win_tls_accepts(handle, &socket->tls, &socket->tls_reason)) {
			EnterCriticalSection(&socket->lock);
			socket->tls_refused = true;
			if (!socket->request_closed) {
				socket->request_closed = true;
				WinHttpCloseHandle(socket->request);
			}
			crnet_win_websocket_open_ended(socket, ERROR_WINHTTP_SECURE_FAILURE);
			LeaveCriticalSection(&socket->lock);
		}
		break;

	case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE:
		// The opening goes on without a call (C7.3): the response is asked
		// for here, under the lock, on a request no abort has closed.
		EnterCriticalSection(&socket->lock);
		if (socket->open_stage == CRNET_WIN_OPEN_GOING) {
			if (socket->request_closed)
				crnet_win_websocket_open_ended(socket, ERROR_OPERATION_ABORTED);
			else if (!WinHttpReceiveResponse(socket->request, NULL))
				crnet_win_websocket_open_ended(socket, GetLastError());
		}
		LeaveCriticalSection(&socket->lock);
		break;

	case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE:
		EnterCriticalSection(&socket->lock);
		if (socket->open_stage == CRNET_WIN_OPEN_GOING && !crnet_win_guard_headers(&socket->guard)) {
			// A hop that went out unchecked is never passed.
			if (!socket->request_closed) {
				socket->request_closed = true;
				WinHttpCloseHandle(socket->request);
			}
			crnet_win_websocket_open_ended(socket, ERROR_WINHTTP_OPERATION_CANCELLED);
		} else if (socket->open_stage == CRNET_WIN_OPEN_GOING) {
			socket->open_stage = CRNET_WIN_OPEN_RESPONSE;
			SetEvent(socket->request_event);
			crnet_wait_set_notify(socket->wait_set);
		}
		LeaveCriticalSection(&socket->lock);
		break;

	case WINHTTP_CALLBACK_STATUS_READ_COMPLETE: {
		const WINHTTP_WEB_SOCKET_STATUS *received = (const WINHTTP_WEB_SOCKET_STATUS *)information;
		EnterCriticalSection(&socket->lock);
		socket->receive_pending = false;
		socket->has_chunk       = true;
		socket->chunk_size      = received->dwBytesTransferred;
		socket->chunk_offset    = 0;
		socket->chunk_type      = received->eBufferType;
		crnet_wait_set_notify(socket->wait_set);
		LeaveCriticalSection(&socket->lock);
		SetEvent(socket->receive_event);
		break;
	}

	case WINHTTP_CALLBACK_STATUS_WRITE_COMPLETE:
		// Written under the lock (C4.7), so send, flush and close see a
		// completion whole.
		EnterCriticalSection(&socket->lock);
		socket->send_in_flight = false;
		SetEvent(socket->send_event);
		crnet_wait_set_notify(socket->wait_set);
		LeaveCriticalSection(&socket->lock);
		break;

	case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR:
		if (handle == socket->websocket) {
			const WINHTTP_WEB_SOCKET_ASYNC_RESULT *failed = (const WINHTTP_WEB_SOCKET_ASYNC_RESULT *)information;
			if (failed->Operation == WINHTTP_WEB_SOCKET_SEND_OPERATION) {
				EnterCriticalSection(&socket->lock);
				socket->send_in_flight = false;
				if (!socket->send_failed) {
					socket->send_failed  = true;
					socket->send_failure = failed->AsyncResult.dwError ? failed->AsyncResult.dwError : ERROR_WINHTTP_CONNECTION_ERROR;
				}
				SetEvent(socket->send_event);
				crnet_wait_set_notify(socket->wait_set);
				LeaveCriticalSection(&socket->lock);
			} else if (failed->Operation == WINHTTP_WEB_SOCKET_RECEIVE_OPERATION) {
				EnterCriticalSection(&socket->lock);
				socket->receive_pending = false;
				socket->finished        = true;
				socket->receive_error   = failed->AsyncResult.dwError;
				crnet_wait_set_notify(socket->wait_set);
				LeaveCriticalSection(&socket->lock);
				SetEvent(socket->receive_event);
			}
			// A failed close or shutdown has nobody waiting on it.
		} else {
			const WINHTTP_ASYNC_RESULT *failed = (const WINHTTP_ASYNC_RESULT *)information;
			EnterCriticalSection(&socket->lock);
			crnet_win_websocket_open_ended(socket, failed->dwError ? failed->dwError : ERROR_WINHTTP_CONNECTION_ERROR);
			LeaveCriticalSection(&socket->lock);
		}
		break;

	case WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING:
		// WinHTTP has let go of everything this handle was given, a message
		// in flight included: it was dropped with the connection, which only
		// kill closes, so every sending call reports the ending.
		if (handle == socket->websocket) {
			EnterCriticalSection(&socket->lock);
			socket->send_in_flight = false;
			SetEvent(socket->send_event);
			crnet_wait_set_notify(socket->wait_set);
			LeaveCriticalSection(&socket->lock);
		}
		if (InterlockedDecrement(&socket->context_handles) == 0)
			SetEvent(socket->handles_closed_event);
		break;

	default:
		break;
	}
}

/* Drops the connection: closes the request and websocket handles, which
 * fails whatever WinHTTP had outstanding on them and so wakes its waiter.
 * Safe to call more than once and from any thread. */
static void crnet_win_websocket_kill(struct crnet_websocket_t *socket) {
	EnterCriticalSection(&socket->lock);
	socket->finished = true;
	crnet_wait_set_notify(socket->wait_set);
	if (socket->websocket && !socket->websocket_closed) {
		socket->websocket_closed = true;
		WinHttpCloseHandle(socket->websocket);
	}
	if (socket->request && !socket->request_closed) {
		socket->request_closed = true;
		WinHttpCloseHandle(socket->request);
	}
	LeaveCriticalSection(&socket->lock);
}

void crnet_websocket_destroy(crnet_websocket socket) {
	if (!socket)
		return;
	if (CR_STALE(socket, "crnet_websocket_destroy", "socket"))
		return;
	crnet_win_websocket_kill(socket);
	if (socket->has_context_handles)
		WaitForSingleObject(socket->handles_closed_event, INFINITE);
	if (socket->connect)
		WinHttpCloseHandle(socket->connect);
	if (socket->session)
		WinHttpCloseHandle(socket->session);

	if (socket->handles_closed_event)
		CloseHandle(socket->handles_closed_event);
	if (socket->abort_event)
		CloseHandle(socket->abort_event);
	if (socket->request_event)
		CloseHandle(socket->request_event);
	if (socket->receive_event)
		CloseHandle(socket->receive_event);
	if (socket->send_event)
		CloseHandle(socket->send_event);
	// After every handle with this as its context has closed: no callback
	// reaches it now, and WinHTTP reads the message buffer no more.
	CR_KILL(socket);
	const CR_ALLOCATOR allocator = socket->head.allocator;
	if (socket->send_buffer)
		cr_free(&allocator, socket->send_buffer, (size_t)socket->send_capacity, 1);
	if (socket->protocol)
		cr_free(&allocator, socket->protocol, socket->protocol_capacity, 1);
	crnet_win_tls_free(&allocator, &socket->tls);
	crnet_address_policy_free(&allocator, socket->policy);
	DeleteCriticalSection(&socket->lock);
	cr_string_free(&allocator, socket->head.debug_name);
	CR_RETIRE(CR_QUARANTINE_OF(socket), &allocator, struct crnet_websocket_t, socket);
}

crnet_instance crnet_websocket_instance(crnet_websocket socket) { return socket ? socket->instance : NULL; }

CR_RESULT crnet_websocket_create(
    crnet_instance instance,
    crnet_websocket *out_socket) {
	if (!out_socket)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	*out_socket = NULL;
	if (!instance)
		return CR_RESULT_NET_INVALID_INSTANCE;
	if (CR_STALE(instance, "crnet_websocket_create", "instance"))
		return CR_RESULT_NET_INVALID_INSTANCE;

	struct crnet_websocket_t *socket = CR_NEW_ZEROED(&instance->head.allocator, struct crnet_websocket_t);
	if (!socket)
		return CR_RESULT_OUT_OF_MEMORY;
	socket->head.allocator = instance->head.allocator;
	CR_BIRTH_IN(socket, &instance->quarantine);
	socket->instance       = instance;
	InitializeCriticalSection(&socket->lock);
	socket->handles_closed_event = CreateEventW(NULL, TRUE, FALSE, NULL);
	socket->abort_event          = CreateEventW(NULL, TRUE, FALSE, NULL);
	socket->request_event        = CreateEventW(NULL, TRUE, FALSE, NULL);
	socket->receive_event        = CreateEventW(NULL, TRUE, FALSE, NULL);
	socket->send_event           = CreateEventW(NULL, TRUE, FALSE, NULL);
	if (!socket->handles_closed_event || !socket->abort_event || !socket->request_event || !socket->receive_event || !socket->send_event) {
		crnet_websocket_destroy(socket);
		return CR_RESULT_OUT_OF_MEMORY;
	}

	*out_socket = socket;
	return CR_SUCCESS;
}

void crnet_websocket_get_error(
    crnet_websocket socket,
    CRNET_ERROR_SIDE side,
    crnet_error *out_error) {
	if (!socket) {
		crnet_error_get(NULL, out_error);
		return;
	}
	if (CR_STALE(socket, "crnet_websocket_get_error", "socket")) {
		crnet_error_get(NULL, out_error);
		return;
	}
	bool known = side == CRNET_ERROR_SIDE_RECEIVING || side == CRNET_ERROR_SIDE_SENDING;
	crnet_error_get(known ? &socket->errors[side] : NULL, out_error);
}

void crnet_websocket_abort(crnet_websocket socket) {
	if (!socket)
		return;
	if (CR_STALE(socket, "crnet_websocket_abort", "socket"))
		return;
	EnterCriticalSection(&socket->lock);
	socket->aborted = true;
	LeaveCriticalSection(&socket->lock);
	SetEvent(socket->abort_event);
	crnet_win_websocket_kill(socket);
}

/* Waits up to `timeout_ms` from `start` for the opening under way to have
 * an outcome, and returns what connect returns. CR_RESULT_NET_TIMED_OUT
 * leaves the opening going; an outcome is returned once: a response of 101
 * has the upgrade completed here, on the caller's thread, and anything else
 * ends the socket. */
/* The 101's Sec-WebSocket-Protocol lines, by WINHTTP_QUERY_CUSTOM and the
 * index of each (card S111). WinHTTP hands each over as UTF-16, through
 * `wide`, a scratch buffer of the instance's allocator grown to the
 * longest line and freed once the copy is made. */
struct crnet_win_protocol_lines {
	HINTERNET           request;
	const CR_ALLOCATOR *allocator;
	wchar_t            *wide;
	DWORD               wide_size; // bytes
};

static const wchar_t crnet_win_protocol_name[] = L"Sec-WebSocket-Protocol";

/* How many lines of it the 101 has: each index asked in turn until
 * ERROR_WINHTTP_HEADER_NOT_FOUND. */
static CR_RESULT crnet_win_protocol_count(HINTERNET request, uint32_t *out_count) {
	*out_count = 0;
	for (;;) {
		DWORD index = *out_count;
		DWORD size  = 0;
		if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_CUSTOM, crnet_win_protocol_name, WINHTTP_NO_OUTPUT_BUFFER, &size, &index)) {
			DWORD error = GetLastError();
			if (error == ERROR_WINHTTP_HEADER_NOT_FOUND)
				return CR_SUCCESS;
			if (error != ERROR_INSUFFICIENT_BUFFER)
				return CR_RESULT_GENERAL_FAILURE;
		}
		if (*out_count == UINT32_MAX)
			return CR_RESULT_OUT_OF_MEMORY; // unreachable under WinHTTP's own limit
		++*out_count;
	}
}

/* Line `index` into `lines->wide`, its length in UTF-16 units. */
static CR_RESULT crnet_win_protocol_query(struct crnet_win_protocol_lines *lines, uint32_t index, DWORD *out_units) {
	*out_units  = 0;
	DWORD at    = index;
	DWORD size  = 0;
	if (WinHttpQueryHeaders(lines->request, WINHTTP_QUERY_CUSTOM, crnet_win_protocol_name, WINHTTP_NO_OUTPUT_BUFFER, &size, &at))
		return CR_SUCCESS; // an empty line
	if (GetLastError() != ERROR_INSUFFICIENT_BUFFER)
		return CR_RESULT_GENERAL_FAILURE;
	if (size > lines->wide_size) {
		if (lines->wide)
			cr_free(lines->allocator, lines->wide, lines->wide_size, sizeof(wchar_t));
		lines->wide_size = 0;
		lines->wide      = (wchar_t *)cr_allocate(lines->allocator, size, sizeof(wchar_t));
		if (!lines->wide)
			return CR_RESULT_OUT_OF_MEMORY;
		lines->wide_size = size;
	}
	at   = index;
	size = lines->wide_size;
	if (!WinHttpQueryHeaders(lines->request, WINHTTP_QUERY_CUSTOM, crnet_win_protocol_name, lines->wide, &size, &at))
		return CR_RESULT_GENERAL_FAILURE;
	*out_units = size / sizeof(wchar_t); // without the null, on success
	return CR_SUCCESS;
}

static CR_RESULT crnet_win_protocol_line(void *user, uint32_t index, char *out, size_t *io_length) {
	struct crnet_win_protocol_lines *lines = (struct crnet_win_protocol_lines *)user;
	DWORD                            units = 0;
	CR_RESULT                        result = crnet_win_protocol_query(lines, index, &units);
	if (CR_FAILED(result))
		return result;
	if (units == 0) {
		*io_length = 0;
		return CR_SUCCESS;
	}
	if (units > INT_MAX)
		return CR_RESULT_OUT_OF_MEMORY;
	if (!out) {
		int length = WideCharToMultiByte(CP_UTF8, 0, lines->wide, (int)units, NULL, 0, NULL, NULL);
		if (length <= 0)
			return CR_RESULT_GENERAL_FAILURE;
		*io_length = (size_t)length;
		return CR_SUCCESS;
	}
	if (*io_length > INT_MAX)
		return CR_RESULT_OUT_OF_MEMORY;
	int written = WideCharToMultiByte(CP_UTF8, 0, lines->wide, (int)units, out, (int)*io_length, NULL, NULL);
	return written == (int)*io_length ? CR_SUCCESS : CR_RESULT_GENERAL_FAILURE;
}

/* Copies the 101's answer into the socket, before the upgrade is completed
 * (whether the 101 can be read after it is undocumented). Called with the
 * lock held, on the caller's thread. */
static CR_RESULT crnet_win_websocket_protocol(struct crnet_websocket_t *socket) {
	uint32_t  count  = 0;
	CR_RESULT result = crnet_win_protocol_count(socket->request, &count);
	if (CR_FAILED(result) || count == 0)
		return result;
	struct crnet_win_protocol_lines lines = {socket->request, &socket->head.allocator, NULL, 0};
	result = crnet_header_join(&socket->head.allocator, count, crnet_win_protocol_line, &lines, &socket->protocol, &socket->protocol_length, &socket->protocol_capacity);
	if (lines.wide)
		cr_free(&socket->head.allocator, lines.wide, lines.wide_size, sizeof(wchar_t));
	return result;
}

static CR_RESULT crnet_win_websocket_await_open(struct crnet_websocket_t *socket, ULONGLONG start, uint32_t timeout_ms, uint32_t *out_http_status) {
	HANDLE waits[2] = {socket->abort_event, socket->request_event};
	WaitForMultipleObjects(2, waits, FALSE, crnet_win_remaining(start, timeout_ms));

	EnterCriticalSection(&socket->lock);
	if (socket->aborted) {
		LeaveCriticalSection(&socket->lock);
		return CR_RESULT_NET_ABORTED;
	}
	if (socket->open_stage == CRNET_WIN_OPEN_GOING) {
		LeaveCriticalSection(&socket->lock);
		return CR_RESULT_NET_TIMED_OUT; // the opening goes on; status stays 0
	}
	socket->outcome_taken = true;

	crnet_error *record = &socket->errors[CRNET_ERROR_SIDE_RECEIVING];
	CR_RESULT    result = CR_RESULT_NET_CONNECT_FAILED;
	if (socket->open_stage == CRNET_WIN_OPEN_FAILED) {
		// The policy's own doing, or a refused redirect: status 0, nothing
		// recorded.
		const CR_RESULT own = crnet_win_guard_result(&socket->guard, socket->request_error);
		if (CR_FAILED(own)) {
			result = own;
			goto failed_locked;
		}
		if (socket->tls_refused) {
			// Whatever WinHTTP made of its handle closing, this is why it closed.
			result  = CR_RESULT_NET_TLS_FAILED;
			*record = socket->tls_reason;
		} else if (socket->request_error == ERROR_WINHTTP_CONNECTION_ERROR && socket->tls.floor != CRNET_TLS_VERSION_NONE && socket->guard.hop_secure &&
		           !socket->guard.hop_sent) {
			// Under a floor, a TLS hop broken before its request went out
			// is the handshake's failure (card S107).
			result = crnet_error_record(record, CR_RESULT_NET_TLS_FAILED, CR_PLATFORM_ERROR_SOURCE_WIN32, socket->request_error, NULL);
		} else {
			result = crnet_win_failed(record, socket->request_error, CR_RESULT_NET_CONNECT_FAILED);
		}
		goto failed_locked;
	}

	DWORD status      = 0;
	DWORD status_size = sizeof(status);
	if (socket->request_closed ||
	    !WinHttpQueryHeaders(socket->request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size,
	                         WINHTTP_NO_HEADER_INDEX)) {
		result = crnet_win_failed(record, socket->request_closed ? ERROR_OPERATION_ABORTED : GetLastError(), CR_RESULT_NET_CONNECT_FAILED);
		goto failed_locked;
	}
	if (out_http_status)
		*out_http_status = status;
	if (status != HTTP_STATUS_SWITCH_PROTOCOLS) {
		result = CR_RESULT_NET_WS_UPGRADE_REFUSED;
		goto failed_locked;
	}
	// The subprotocol's answer, from the request handle before the upgrade
	// closes it (card S111).
	result = crnet_win_websocket_protocol(socket);
	if (CR_FAILED(result)) {
		if (result != CR_RESULT_OUT_OF_MEMORY)
			result = crnet_win_failed(record, GetLastError(), CR_RESULT_NET_CONNECT_FAILED);
		goto failed_locked;
	}

	// Counted before the handle exists: its callbacks can start at once.
	InterlockedIncrement(&socket->context_handles);
	socket->websocket = WinHttpWebSocketCompleteUpgrade(socket->request, (DWORD_PTR)socket);
	if (!socket->websocket) {
		DWORD error = GetLastError();
		InterlockedDecrement(&socket->context_handles);
		result = crnet_win_failed(record, error, CR_RESULT_NET_CONNECT_FAILED);
		goto failed_locked;
	}
	socket->request_closed = true;
	WinHttpCloseHandle(socket->request);
	socket->open           = true;
	socket->protocol_ready = true;
	LeaveCriticalSection(&socket->lock);
	return CR_SUCCESS;

failed_locked:
	// This socket is spent.
	LeaveCriticalSection(&socket->lock);
	crnet_win_websocket_kill(socket);
	return result;
}

CR_RESULT crnet_websocket_connect(
    crnet_websocket socket,
    const crnet_websocket_connect_desc *desc,
    uint32_t *out_http_status) {
	if (out_http_status)
		*out_http_status = 0;
	if (!socket)
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	if (CR_STALE(socket, "crnet_websocket_connect", "socket"))
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	if (!desc)
		return CR_RESULT_NULL_DESC;
	const crnet_address_policy_desc *policy_desc = NULL;
	const crnet_tls_floor_desc      *floor_desc  = NULL;
	const CR_RESULT                  base_sr     = crnet_desc_chain_find(&desc->base, CR_STRUCT_TYPE_NET_WEBSOCKET_CONNECT_DESC, &policy_desc, &floor_desc);
	if (base_sr != CR_SUCCESS)
		return base_sr;
	if (!desc->url || desc->max_message_size == 0 || (desc->header_count > 0 && !desc->headers))
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	if (!crnet_url_has_scheme(desc->url, "ws") && !crnet_url_has_scheme(desc->url, "wss"))
		return CR_RESULT_NET_INVALID_URL;
	if (crnet_tls_desc_check(&desc->tls) != CR_SUCCESS)
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	if (crnet_tls_floor_check(floor_desc) != CR_SUCCESS)
		return CR_RESULT_DESC_INVALID_PARAMETERS;
	if (policy_desc) {
		const CR_RESULT policy_result = crnet_address_policy_check(policy_desc, desc->proxy.mode);
		if (CR_FAILED(policy_result))
			return policy_result;
	}

	const CR_ALLOCATOR  *allocator = &socket->head.allocator;
	ULONGLONG              start     = GetTickCount64();
	const uint32_t       testing   = crnet_win_floor_testing(socket->instance);
	struct crnet_win_url url;
	CR_RESULT             result = crnet_win_crack(allocator, desc->url, true, &url);
	if (CR_FAILED(result)) {
		crnet_win_url_free(allocator, &url);
		return result;
	}
	struct crnet_win_tls tls;
	result    = crnet_win_tls_create(allocator, &desc->tls, &tls);
	tls.floor = crnet_tls_floor_version(floor_desc);
	if (CR_FAILED(result)) {
		crnet_win_url_free(allocator, &url);
		return result;
	}
	// Only needed until the session has been opened with it.
	struct crnet_proxy proxy;
	result = crnet_proxy_parse(allocator, &desc->proxy, &proxy);
	if (CR_FAILED(result)) {
		crnet_proxy_free(allocator, &proxy);
		crnet_win_tls_free(allocator, &tls);
		crnet_win_url_free(allocator, &url);
		return result;
	}

	// The policy's copy, then whether WinHTTP checks by its latest point.
	struct crnet_address_policy *policy = NULL;
	result = crnet_address_policy_take(allocator, policy_desc, desc->proxy.mode, crnet_websocket_backend_address_check(socket->instance), &policy);
	// Under a policy or a floor the session, its floor's set and its pool
	// switch are made before the socket counts as connect-called, so their
	// refusal (CR_RESULT_NET_UNSUPPORTED) leaves the socket as it was (card
	// S107; S113 Q2 a for the policy alone). Without either, the session is
	// opened under the lock below, as before.
	HINTERNET early_session = NULL;
	if (!CR_FAILED(result) && (policy || tls.floor != CRNET_TLS_VERSION_NONE)) {
		DWORD early_error = ERROR_SUCCESS;
		early_session     = crnet_win_open_session(allocator, &proxy);
		if (!early_session || WinHttpSetStatusCallback(early_session, crnet_win_websocket_callback, CRNET_WIN_CALLBACK_FLAGS, 0) == WINHTTP_INVALID_STATUS_CALLBACK) {
			early_error = GetLastError();
			result      = CR_RESULT_NET_CONNECT_FAILED;
		} else {
			result = crnet_win_floor_apply(early_session, tls.floor, testing, CR_RESULT_NET_CONNECT_FAILED, &early_error);
			if (!CR_FAILED(result) && policy && !crnet_win_session_private(early_session))
				result = CR_RESULT_NET_UNSUPPORTED;
		}
		if (result == CR_RESULT_NET_CONNECT_FAILED && early_error != ERROR_SUCCESS)
			crnet_error_record(&socket->errors[CRNET_ERROR_SIDE_RECEIVING], result, CR_PLATFORM_ERROR_SOURCE_WIN32, early_error, NULL);
	}
	if (!CR_FAILED(result)) {
		EnterCriticalSection(&socket->lock);
		if (socket->aborted)
			result = CR_RESULT_NET_ABORTED;
		else if (socket->connect_called)
			result = CR_RESULT_NET_INVALID_WEBSOCKET;
		else
			socket->connect_called = true; // begun whatever the limit (crnet.h, "Steps")
		LeaveCriticalSection(&socket->lock);
	}
	if (CR_FAILED(result)) {
		if (early_session)
			WinHttpCloseHandle(early_session);
		crnet_proxy_free(allocator, &proxy);
		crnet_win_tls_free(allocator, &tls);
		crnet_win_url_free(allocator, &url);
		crnet_address_policy_free(allocator, policy);
		return result;
	}
	socket->policy           = policy; // the socket's from here, freed by destroy
	socket->guard.policy     = policy;
	socket->tls              = tls; // the socket's from here
	socket->max_message_size = desc->max_message_size;

	DWORD     error   = ERROR_SUCCESS;
	DWORD_PTR context = (DWORD_PTR)socket;

	// Everything up to the first wait is under the lock, so an abort either
	// came before it (seen above) or finds a request handle to close.
	EnterCriticalSection(&socket->lock);
	result = CR_RESULT_NET_CONNECT_FAILED;
	// The first hop's scheme, for the floor's staged mapping (card S107).
	socket->guard.hop_secure = url.secure;
	socket->guard.hop_sent   = false;
	if (early_session) {
		// Opened above, its callback, floor's set and pool switch made
		// (card S101's private session among them).
		socket->session = early_session;
		crnet_proxy_free(allocator, &proxy);
	} else {
		socket->session = crnet_win_open_session(allocator, &proxy);
		crnet_proxy_free(allocator, &proxy);
		// Set on the session before any other handle exists, so each inherits it.
		if (!socket->session || WinHttpSetStatusCallback(socket->session, crnet_win_websocket_callback, CRNET_WIN_CALLBACK_FLAGS, 0) == WINHTTP_INVALID_STATUS_CALLBACK) {
			error = GetLastError();
			goto failed_locked;
		}
	}

	socket->connect = WinHttpConnect(socket->session, url.host, url.port, 0);
	if (!socket->connect) {
		error  = GetLastError();
		result = crnet_win_result(error, CR_RESULT_NET_CONNECT_FAILED);
		goto failed_locked;
	}
	socket->request = WinHttpOpenRequest(socket->connect, L"GET", url.path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, url.secure ? WINHTTP_FLAG_SECURE : 0);
	if (!socket->request) {
		error  = GetLastError();
		result = crnet_win_result(error, CR_RESULT_NET_CONNECT_FAILED);
		goto failed_locked;
	}

	// From here WinHTTP calls back for this handle until it reports it
	// closing, so the count is in place before anything can fail.
	if (!WinHttpSetOption(socket->request, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof(context))) {
		error = GetLastError();
		goto failed_locked;
	}
	socket->context_handles     = 1;
	socket->has_context_handles = true;

	// WinHTTP's own limits off; the waits below are the only timer, and a
	// receive limit would carry over to the open socket and end it for
	// going quiet.
	WinHttpSetTimeouts(socket->request, 0, 0, 0, 0);
	{
		// Said either way, so that it is the desc and not WinHTTP's default
		// that decides what becomes of a redirect.
		DWORD redirects = desc->follow_redirects ? WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS : WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
		WinHttpSetOption(socket->request, WINHTTP_OPTION_REDIRECT_POLICY, &redirects, sizeof(redirects));
	}
	crnet_win_disable_features(socket->request);
	if (!crnet_win_tls_apply(socket->request, &socket->tls, url.secure)) {
		error  = GetLastError();
		result = CR_RESULT_NET_TLS_FAILED;
		goto failed_locked;
	}
	if (!WinHttpSetOption(socket->request, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, NULL, 0)) {
		error = GetLastError();
		goto failed_locked;
	}
	result = crnet_win_add_headers(allocator, socket->request, desc->headers, desc->header_count);
	if (CR_FAILED(result))
		goto failed_locked;
	result = CR_RESULT_NET_CONNECT_FAILED;

	// The callback carries the opening on from here, asking for the
	// response once the request is out (C7.3).
	if (!WinHttpSendRequest(socket->request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, context)) {
		error = GetLastError();
		goto failed_locked;
	}
	LeaveCriticalSection(&socket->lock);
	crnet_win_url_free(allocator, &url);
	return crnet_win_websocket_await_open(socket, start, desc->timeout_ms, out_http_status);

failed_locked:
	// This socket is spent, its outcome this failure.
	socket->outcome_taken = true;
	socket->open_stage    = CRNET_WIN_OPEN_FAILED;
	if (socket->aborted) {
		result = CR_RESULT_NET_ABORTED;
	} else if (socket->tls_refused) {
		// Whatever WinHTTP made of its handle closing, this is why it closed.
		result                                       = CR_RESULT_NET_TLS_FAILED;
		socket->errors[CRNET_ERROR_SIDE_RECEIVING] = socket->tls_reason;
	} else if (error != ERROR_SUCCESS && result != CR_RESULT_NET_TIMED_OUT && result != CR_RESULT_NET_WS_UPGRADE_REFUSED) {
		crnet_error_record(&socket->errors[CRNET_ERROR_SIDE_RECEIVING], result, CR_PLATFORM_ERROR_SOURCE_WIN32, error, NULL);
	}
	LeaveCriticalSection(&socket->lock);
	crnet_win_websocket_kill(socket);
	crnet_win_url_free(allocator, &url);
	return result;
}

CR_RESULT crnet_websocket_connect_continue(
    crnet_websocket socket,
    uint32_t timeout_ms,
    uint32_t *out_http_status) {
	if (out_http_status)
		*out_http_status = 0;
	if (!socket)
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	if (CR_STALE(socket, "crnet_websocket_connect_continue", "socket"))
		return CR_RESULT_NET_INVALID_WEBSOCKET;

	ULONGLONG start = GetTickCount64();
	EnterCriticalSection(&socket->lock);
	CR_RESULT result = CR_SUCCESS;
	if (socket->aborted)
		result = CR_RESULT_NET_ABORTED;
	else if (!socket->connect_called || socket->outcome_taken)
		result = CR_RESULT_NET_INVALID_WEBSOCKET;
	LeaveCriticalSection(&socket->lock);
	if (CR_FAILED(result))
		return result;
	return crnet_win_websocket_await_open(socket, start, timeout_ms, out_http_status);
}

/* What a call on a socket that can't carry it returns, or CR_SUCCESS for
 * one that can. Called with the lock held. */
static CR_RESULT crnet_win_websocket_usable(const struct crnet_websocket_t *socket) {
	if (socket->aborted)
		return CR_RESULT_NET_ABORTED;
	if (!socket->open)
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	return CR_SUCCESS;
}

/* What a sending call on a usable socket returns before anything else: the
 * failure of a message that failed on its way, put in the sending side's
 * record, or an ended connection's; CR_SUCCESS where it can go on. Called
 * with the lock held, by the one sending caller. */
static CR_RESULT crnet_win_websocket_sending(struct crnet_websocket_t *socket) {
	if (socket->send_failed)
		return crnet_error_record(&socket->errors[CRNET_ERROR_SIDE_SENDING], CR_RESULT_NET_SEND_FAILED, CR_PLATFORM_ERROR_SOURCE_WIN32, socket->send_failure, NULL);
	if (socket->finished || socket->websocket_closed)
		return CR_RESULT_NET_SEND_FAILED;
	return CR_SUCCESS;
}

/* Waits up to `timeout_ms` from `start` for the message in flight to have
 * gone, and says where it has got to: CR_SUCCESS for none in flight.
 * WinHTTP sends on by itself, so this only waits. Called with the lock
 * held, which it lets go while it waits and holds again on return. An
 * abort ends the wait (its event is waited on beside the completion's). */
static CR_RESULT crnet_win_websocket_carry_on(struct crnet_websocket_t *socket, ULONGLONG start, uint32_t timeout_ms) {
	for (;;) {
		if (socket->aborted)
			return CR_RESULT_NET_ABORTED;
		if (socket->send_failed || !socket->send_in_flight)
			return crnet_win_websocket_sending(socket);
		DWORD remaining = crnet_win_remaining(start, timeout_ms);
		if (remaining == 0)
			return CR_RESULT_NET_TIMED_OUT;
		HANDLE waits[2] = {socket->abort_event, socket->send_event};
		LeaveCriticalSection(&socket->lock);
		DWORD waited = WaitForMultipleObjects(2, waits, FALSE, remaining);
		EnterCriticalSection(&socket->lock);
		if (waited == WAIT_TIMEOUT && socket->send_in_flight && !socket->send_failed && !socket->aborted)
			return CR_RESULT_NET_TIMED_OUT;
	}
}

CR_RESULT crnet_websocket_send(
    crnet_websocket socket,
    CRNET_WEBSOCKET_MESSAGE type,
    const void *data,
    uint64_t size,
    uint32_t timeout_ms) {
	if (!socket)
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	if (CR_STALE(socket, "crnet_websocket_send", "socket"))
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	if ((size > 0 && !data) || size > CR_UINT32_MAX)
		return CR_RESULT_NET_SEND_FAILED;

	ULONGLONG                      start       = GetTickCount64();
	WINHTTP_WEB_SOCKET_BUFFER_TYPE buffer_type =
	    type == CRNET_WEBSOCKET_MESSAGE_TEXT ? WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE : WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE;

	EnterCriticalSection(&socket->lock);
	CR_RESULT result = crnet_win_websocket_usable(socket);
	if (!CR_FAILED(result))
		result = crnet_win_websocket_sending(socket);
	LeaveCriticalSection(&socket->lock);
	if (CR_FAILED(result))
		return result;
	// WinHTTP sends a UTF-8 buffer as it is given. Refused here, before
	// anything is taken or the message in flight waited for (T12): nothing
	// is sent and the connection carries on.
	if (type == CRNET_WEBSOCKET_MESSAGE_TEXT && !crnet_utf8_valid((const uint8_t *)(size > 0 ? data : ""), (size_t)size))
		return CR_RESULT_NET_SEND_FAILED;

	// The message before first, out of this call's limit.
	EnterCriticalSection(&socket->lock);
	result = crnet_win_websocket_carry_on(socket, start, timeout_ms);
	LeaveCriticalSection(&socket->lock);
	if (CR_FAILED(result))
		return result;

	// Nothing is in flight and nothing else sends (one sending call at a
	// time), so WinHTTP holds no pointer into the buffer and the copy is
	// made without the lock. Grown to exactly this message, the old block
	// freed first (C6.1-C6.3); a refusal is the allocator's, not recorded.
	const CR_ALLOCATOR *allocator = &socket->head.allocator;
	if (size > socket->send_capacity) {
		if (socket->send_buffer)
			cr_free(allocator, socket->send_buffer, (size_t)socket->send_capacity, 1);
		socket->send_capacity = 0;
		socket->send_buffer   = (uint8_t *)cr_allocate(allocator, (size_t)size, 1);
		if (!socket->send_buffer)
			return CR_RESULT_OUT_OF_MEMORY;
		socket->send_capacity = size;
	}
	if (size > 0)
		memcpy(socket->send_buffer, data, (size_t)size);

	EnterCriticalSection(&socket->lock);
	if (socket->aborted) {
		result = CR_RESULT_NET_ABORTED;
	} else if (socket->finished || socket->websocket_closed) {
		result = CR_RESULT_NET_SEND_FAILED;
	} else {
		ResetEvent(socket->send_event);
		socket->send_in_flight = true;
		// Returns its error rather than leaving it for GetLastError.
		DWORD started = WinHttpWebSocketSend(socket->websocket, buffer_type, size > 0 ? (PVOID)socket->send_buffer : NULL, (DWORD)size);
		if (started != ERROR_SUCCESS) {
			// Nothing went: the connection is over for sending, as a
			// message that fails on its way leaves it.
			socket->send_in_flight = false;
			socket->send_failed    = true;
			socket->send_failure   = started;
			result                 = crnet_win_websocket_sending(socket);
		}
	}
	LeaveCriticalSection(&socket->lock);
	return result;
}

CR_RESULT crnet_websocket_flush(
    crnet_websocket socket,
    uint32_t timeout_ms) {
	if (!socket)
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	if (CR_STALE(socket, "crnet_websocket_flush", "socket"))
		return CR_RESULT_NET_INVALID_WEBSOCKET;

	ULONGLONG start = GetTickCount64();
	EnterCriticalSection(&socket->lock);
	CR_RESULT result = crnet_win_websocket_usable(socket);
	if (!CR_FAILED(result))
		result = crnet_win_websocket_carry_on(socket, start, timeout_ms);
	LeaveCriticalSection(&socket->lock);
	return result;
}

/* Why a finished socket finished. Called with the lock held. */
static CR_RESULT crnet_win_websocket_end_result(const struct crnet_websocket_t *socket) {
	if (socket->too_big)
		return CR_RESULT_NET_WS_MESSAGE_TOO_BIG;
	if (socket->peer_closed || socket->close_requested)
		return CR_RESULT_NET_WS_CLOSED;
	return CR_RESULT_NET_RECV_FAILED;
}

/* Asks WinHTTP for the next part of a message, into the socket's own
 * buffer. Called with the lock held and no receive in flight. One that
 * can't be started ends the socket, as one that fails later does. */
static void crnet_win_websocket_start_receive(struct crnet_websocket_t *socket) {
	ResetEvent(socket->receive_event);
	socket->receive_pending = true;
	// Returns its error rather than leaving it for GetLastError.
	DWORD started = socket->websocket_closed ? ERROR_SUCCESS : WinHttpWebSocketReceive(socket->websocket, socket->buffer, sizeof(socket->buffer), NULL, NULL);
	if (socket->websocket_closed || started != ERROR_SUCCESS) {
		socket->receive_pending = false;
		socket->finished        = true;
		if (started != ERROR_SUCCESS)
			socket->receive_error = started;
	}
}

// For a wait set (see the end of crnetshared.h). WinHTTP reports through
// callbacks, so there is no socket to poll: the socket keeps its set, tells
// it whenever a receive has an answer or the connection is dropped, and is
// asked here.

CR_RESULT crnet_websocket_wait_attach(crnet_websocket socket, struct crnet_wait_set_t *set) {
	EnterCriticalSection(&socket->lock);
	CR_RESULT result = CR_SUCCESS;
	// Connected or connecting; never connected, failed or aborted is
	// refused.
	if (socket->aborted || !socket->connect_called || (socket->outcome_taken && !socket->open))
		result = CR_RESULT_NET_INVALID_WEBSOCKET;
	else if (socket->wait_set)
		result = CR_RESULT_NET_ALREADY_IN_WAIT_SET;
	else
		socket->wait_set = set;
	LeaveCriticalSection(&socket->lock);
	return result;
}

void crnet_websocket_wait_detach(crnet_websocket socket) {
	// Every notification is made with the lock held, so none is under way
	// once this has it.
	EnterCriticalSection(&socket->lock);
	socket->wait_set = NULL;
	LeaveCriticalSection(&socket->lock);
}

uint32_t crnet_websocket_wait_prepare(crnet_websocket socket, uint32_t wait_for, struct crnet_wait_poll *poll) {
	(void)poll;
	EnterCriticalSection(&socket->lock);
	uint32_t ready = 0;
	if (socket->aborted) {
		ready = wait_for;
	} else if (!socket->outcome_taken) {
		// Opening: named once it has an outcome, for whatever was asked.
		if (socket->open_stage != CRNET_WIN_OPEN_GOING)
			ready = wait_for;
	} else if (!socket->open) {
		ready = wait_for; // its connect failed after it was added
	} else {
		if (wait_for & CRNET_WAIT_FOR_INCOMING) {
			// WinHTTP only says a message has arrived to a receive that was
			// asked for; without one the set would never hear of it. A
			// receive left waiting is the one that will answer.
			if (!socket->has_chunk && !socket->finished && !socket->receive_pending)
				crnet_win_websocket_start_receive(socket);
			if (socket->has_chunk || socket->finished)
				ready |= CRNET_WAIT_FOR_INCOMING;
		}
		if ((wait_for & CRNET_WAIT_FOR_ROOM) && (!socket->send_in_flight || socket->send_failed || socket->finished))
			ready |= CRNET_WAIT_FOR_ROOM;
	}
	LeaveCriticalSection(&socket->lock);
	return ready;
}

CR_RESULT crnet_websocket_recv(
    crnet_websocket socket,
    void *data,
    uint64_t size,
    uint32_t timeout_ms,
    uint64_t *out_received,
    CRNET_WEBSOCKET_MESSAGE *out_type,
    bool *out_message_complete) {
	if (!out_received || !out_type || !out_message_complete)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	*out_received         = 0;
	*out_type             = CRNET_WEBSOCKET_MESSAGE_BINARY;
	*out_message_complete = false;
	if (!socket)
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	if (CR_STALE(socket, "crnet_websocket_recv", "socket"))
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	if (!data || size == 0)
		return CR_RESULT_ZERO_SIZE;

	ULONGLONG  start  = GetTickCount64();
	CR_RESULT result = CR_SUCCESS;

	EnterCriticalSection(&socket->lock);
	for (;;) {
		result = crnet_win_websocket_usable(socket);
		if (CR_FAILED(result))
			break;
		// After this side's close nothing more is handed over, whatever
		// WinHTTP goes on delivering.
		if (socket->close_requested) {
			result = CR_RESULT_NET_WS_CLOSED;
			break;
		}

		if (socket->has_chunk) {
			if (socket->chunk_type == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE) {
				USHORT code          = 0;
				BYTE   reason[123];
				DWORD  reason_length = 0;
				if (!socket->websocket_closed &&
				    WinHttpWebSocketQueryCloseStatus(socket->websocket, &code, reason, sizeof(reason), &reason_length) == ERROR_SUCCESS &&
				    code != WINHTTP_WEB_SOCKET_EMPTY_CLOSE_STATUS)
					socket->close_code = code;
				socket->has_chunk   = false;
				socket->peer_closed = true;
				socket->finished    = true;
				continue;
			}

			DWORD left  = socket->chunk_size - socket->chunk_offset;
			DWORD count = size < left ? (DWORD)size : left;
			if ((uint64_t)count > socket->max_message_size - socket->message_size) {
				// Told why, like the stacks that enforce the limit themselves.
				if (!socket->websocket_closed)
					WinHttpWebSocketShutdown(socket->websocket, WINHTTP_WEB_SOCKET_MESSAGE_TOO_BIG_CLOSE_STATUS, NULL, 0);
				socket->has_chunk = false;
				socket->too_big   = true;
				socket->finished  = true;
				continue;
			}
			if (count > 0)
				memcpy(data, socket->buffer + socket->chunk_offset, count);
			socket->chunk_offset += count;
			socket->message_size += count;

			bool text = socket->chunk_type == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE || socket->chunk_type == WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE;
			bool last = socket->chunk_type == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE || socket->chunk_type == WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE;
			*out_received = count;
			*out_type     = text ? CRNET_WEBSOCKET_MESSAGE_TEXT : CRNET_WEBSOCKET_MESSAGE_BINARY;
			if (socket->chunk_offset == socket->chunk_size) {
				socket->has_chunk = false;
				if (last) {
					*out_message_complete = true;
					socket->message_size  = 0;
				}
			}
			break;
		}

		if (socket->finished) {
			result = crnet_win_websocket_end_result(socket);
			if (result == CR_RESULT_NET_RECV_FAILED && socket->receive_error != ERROR_SUCCESS)
				crnet_error_record(&socket->errors[CRNET_ERROR_SIDE_RECEIVING], result, CR_PLATFORM_ERROR_SOURCE_WIN32, socket->receive_error, NULL);
			break;
		}

		// A receive left in flight by a call that timed out, or started for
		// a wait set, is still the one that will answer; WinHTTP allows only
		// one at a time.
		if (!socket->receive_pending) {
			crnet_win_websocket_start_receive(socket);
			// It may have failed, or WinHTTP may have called back on this
			// thread already.
			if (socket->has_chunk || socket->finished)
				continue;
		}

		// With CRNET_NO_WAIT this returns at once and only looks.
		HANDLE waits[2] = {socket->abort_event, socket->receive_event};
		LeaveCriticalSection(&socket->lock);
		DWORD waited = WaitForMultipleObjects(2, waits, FALSE, crnet_win_remaining(start, timeout_ms));
		EnterCriticalSection(&socket->lock);
		if (waited == WAIT_TIMEOUT && !socket->has_chunk && !socket->finished && !socket->aborted) {
			result = CR_RESULT_NET_TIMED_OUT;
			break;
		}
	}
	LeaveCriticalSection(&socket->lock);
	return result;
}

CR_RESULT crnet_websocket_close(
    crnet_websocket socket,
    uint16_t code,
    const char *reason) {
	if (!socket)
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	if (CR_STALE(socket, "crnet_websocket_close", "socket"))
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	size_t reason_length = reason ? strlen(reason) : 0;
	if (reason_length > 123)
		return CR_RESULT_NET_SEND_FAILED;

	EnterCriticalSection(&socket->lock);
	CR_RESULT result = crnet_win_websocket_usable(socket);
	// A message that failed, or an ended connection: no connection to send
	// a frame on.
	if (!CR_FAILED(result))
		result = crnet_win_websocket_sending(socket);
	// A close frame goes after the message in flight, never into it, and
	// close takes no limit to wait for it with (T5; WinHTTP would refuse it
	// anyway, ERROR_INVALID_OPERATION: "a close or send is pending").
	if (!CR_FAILED(result) && socket->send_in_flight)
		result = CR_RESULT_NET_TIMED_OUT;
	if (!CR_FAILED(result)) {
		// Shutdown starts the close frame on its way and returns
		// (WinHttpWebSocketClose would wait for the peer's answer). It
		// leaves WinHTTP receiving; crnet.h has every stack stop here, as
		// the one that can't go on does, so the socket is marked finished
		// and what WinHTTP delivers from now on is left where it lands.
		// ERROR_IO_PENDING is the shutdown begun, finishing on WinHTTP's
		// side (C4.5).
		DWORD started = WinHttpWebSocketShutdown(socket->websocket, code, reason_length > 0 ? (PVOID)reason : NULL, (DWORD)reason_length);
		if (started != ERROR_SUCCESS && started != ERROR_IO_PENDING) {
			result = crnet_error_record(&socket->errors[CRNET_ERROR_SIDE_SENDING], CR_RESULT_NET_SEND_FAILED, CR_PLATFORM_ERROR_SOURCE_WIN32, started, NULL);
		} else {
			socket->close_requested = true;
			socket->finished        = true;
			socket->has_chunk       = false;
			// A receive that is waiting is woken to find the socket closed.
			SetEvent(socket->receive_event);
			crnet_wait_set_notify(socket->wait_set);
		}
	}
	LeaveCriticalSection(&socket->lock);
	return result;
}

CR_RESULT crnet_websocket_get_peer_address(
    crnet_websocket socket,
    crnet_address *out_address) {
	if (!socket)
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	if (CR_STALE(socket, "crnet_websocket_get_peer_address", "socket"))
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	if (!out_address)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	EnterCriticalSection(&socket->lock);
	struct crnet_peer_record record = socket->guard.record;
	LeaveCriticalSection(&socket->lock);
	return crnet_peer_record_get_address(&record, out_address);
}

CR_RESULT crnet_websocket_get_address_refusal(
    crnet_websocket socket,
    crnet_address_refusal *out_refusal) {
	if (!socket)
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	if (CR_STALE(socket, "crnet_websocket_get_address_refusal", "socket"))
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	if (!out_refusal)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	const CR_RESULT base_sr = cr_struct_out_check(&out_refusal->base, CR_STRUCT_TYPE_NET_ADDRESS_REFUSAL);
	if (base_sr != CR_SUCCESS)
		return base_sr;
	EnterCriticalSection(&socket->lock);
	struct crnet_peer_record record = socket->guard.record;
	LeaveCriticalSection(&socket->lock);
	return crnet_peer_record_get_refusal(&record, out_refusal);
}

CR_RESULT crnet_websocket_get_protocol(
    crnet_websocket socket,
    char *out_protocol,
    uint32_t protocol_size,
    uint32_t *out_length) {
	if (!socket)
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	if (CR_STALE(socket, "crnet_websocket_get_protocol", "socket"))
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	if ((!out_protocol && protocol_size > 0) || !out_length)
		return CR_RESULT_NULL_OUTPUT_PARAMETER;
	*out_length = 0;
	crnet_string_out(NULL, 0, out_protocol, protocol_size);
	// No CR_RESULT_NET_UNSUPPORTED here: WinHTTP always has the 101's
	// headers. No lock: only what the opening wrote before its success.
	if (!socket->protocol_ready)
		return CR_RESULT_NET_INVALID_WEBSOCKET;
	*out_length = socket->protocol_length;
	crnet_string_out(socket->protocol, socket->protocol_length, out_protocol, protocol_size);
	return CR_SUCCESS;
}

uint16_t crnet_websocket_get_close_code(crnet_websocket socket) {
	if (!socket)
		return 0;
	if (CR_STALE(socket, "crnet_websocket_get_close_code", "socket"))
		return 0;
	EnterCriticalSection(&socket->lock);
	// Only a close the peer made has a code to report.
	uint16_t code = (socket->peer_closed && !socket->close_requested) ? socket->close_code : 0;
	LeaveCriticalSection(&socket->lock);
	return code;
}

#if __cplusplus
}
#endif

#endif // CARROTTUS_PLATFORM_WIN32
