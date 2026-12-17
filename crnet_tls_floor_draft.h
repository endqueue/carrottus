/*
 * crnet_tls_floor_draft.h - Carrottus Net: a TLS floor, the lowest TLS
 * version an HTTP client's or a WebSocket's connections may use, in a
 * struct chained onto their descs (card S107, a', part 1, decided
 * 2026-12-16 with the user).
 *
 * DRAFT, not approved. Not built, not in any target.
 *   Version 1: the first. Version 2, lens 1 (each stack); 3, lens 2
 *   (security); 4, lens 3 (the tests); 5, lens 4 (Carrottus' rules); 6,
 *   lens 5 (ABI and versions); 7, lens 6 (a caller's own floor policy);
 *   8, lens 7 (the whole, against the card).
 *   Findings: the workspace's prompts/owed_drafts_02_s107_record.md.
 * No version raise while carrottus' 0.7.0 is untagged (card X2): every
 * "Since 0.7.0" below is what CARROTTUS_VERSION reads when it is built,
 * 0.8.0 if v0.7.0 is tagged first; the build writes it.
 *
 * Written against include/crnet.h and include/crcore.h as read on
 * 2026-12-16 (carrottus 0.7.0, untagged; commit e9a0ffd), the three
 * stacks' TLS setup (src/net/backends/linux/crnetcurl.c,
 * windows/crnetwinhttp.c, apple/crneturlsession.m), the chain walk
 * (src/net/crnetaddressclass.c, crnet_address_policy_find), the test
 * server (tests/crnet_test_server.py) and abi.txt; the stacks' own
 * documentation as listed under "Each stack" below.
 *
 * Every declaration below is marked [ADDED], [CHANGED] or [REMOVED];
 * nothing unmarked changes. It compiles after today's crnet.h: an [ADDED]
 * struct type is a macro here only so the file compiles (the form of
 * drafts/built/crnet_http_address_policy_draft.h); the [ADDED] enum and
 * struct are declared here, which crnet.h doesn't; text that changes
 * without a declaration is a comment marked [CHANGED]. Checked with
 *   clang and gcc -fsyntax-only -std=c11 -Wall -Wextra -Werror -pedantic -I include -x c
 *   clang and gcc -fsyntax-only -std=c++17 -Wall -Wextra -Werror -pedantic -I include -x c++
 * after crnet.h, with -DCARROTTUS_PLATFORM_APPLE=1 (a stub
 * TargetConditionals.h), with that and -DCARROTTUS_PLATFORM_WATCHOS=1,
 * with -DCARROTTUS_PLATFORM_WIN32=1 and with -DCARROTTUS_PLATFORM_LINUX=1.
 *
 * ---------------------------------------------------------------------------
 * Why
 * ---------------------------------------------------------------------------
 *
 * Which TLS versions a connection may use is today the stack's alone
 * (crnet.h, "TLS": "no minimum TLS version" is a known problem). A caller
 * whose protocol or policy says "nothing below TLS 1.2" (or 1.3) can't
 * say so, nor test that a server offering less is turned away: what is
 * refused differs by stack and machine (a crypto policy, Schannel's
 * defaults, App Transport Security).
 *
 * Each stack has a switch for it ("Each stack", below); handing it the
 * caller's floor translates a choice the caller made. crnet_tls_desc is
 * frozen (held by value in both descs), so the floor is a struct of its
 * own chained onto the HTTP client and WebSocket connect descs, beside
 * the address policy.
 *
 * Left out (outside the card's "1.2 or 1.3"): a ceiling (a highest version), cipher
 * suites, a version below 1.2 (every stack's own reaches 1.2 and up, and
 * naming a lower one would only let a caller lower a stack), and
 * a TLS server in Carrottus Net (the tests' server is Python's).
 *
 * ---------------------------------------------------------------------------
 * The rule
 * ---------------------------------------------------------------------------
 *
 * - Chained on, the floor says the lowest TLS version every TLS
 *   connection of the object may use: an HTTP client's every https://
 *   connection, a redirect's hop included, and a wss:// WebSocket's
 *   opening, a redirect's hop included. A server below it is refused as
 *   the struct's comment says (CR_RESULT_NET_TLS_FAILED).
 * - No new result code: a caller does nothing different for "the server's
 *   TLS is too old" than for any other failed handshake (CONVENTIONS.md,
 *   "Codes"); the platform's error says which, for logs.
 * - The chain absent is the stack's own behaviour, exactly as today.
 * - The floor raises and never lowers: each backend narrows the range the
 *   stack would take on its own (a system's policy, a registry's setting)
 *   to what is at or above the floor, and never sets a range of its own
 *   in its place. Where that leaves nothing (a system that offers no
 *   version at or above it), the create or connect is
 *   CR_RESULT_NET_UNSUPPORTED, as is a stack that can't keep the floor
 *   without lowering (libcurl over a TLS library other than OpenSSL; the
 *   record's "For the user", Q1), whatever the URL's scheme. Each is found
 *   there, never later, so one condition is one code at one call on every
 *   stack (WinHTTP: a known problem, the struct's comment); the
 *   per-connection checks below are guards that can't fire unless that
 *   finding was wrong, and refuse then.
 * - It applies to the TLS with the server. Through an explicit proxy the
 *   proxy is reached in plain HTTP and the server's TLS tunnelled through
 *   it (crnet_proxy_desc), so the floor is the server's, as the
 *   crnet_tls_desc is. A proxy's own TLS, where the platform's settings
 *   name an https:// proxy (CRNET_PROXY_SYSTEM), may be held to it or
 *   not, by stack: libcurl holds it (one SSL_CTX callback for all), the
 *   others not verified yet.
 * - On an http:// or ws:// URL it has nothing to act on and is still
 *   checked for sense, as the crnet_tls_desc is.
 * - Under a floor an object shares no connection with another (WinHTTP:
 *   its session out of the process-wide pool; libcurl and NSURLSession
 *   keep a pool per object already).
 * - Copied at the create or connect; nothing from the caller's allocator
 *   (libcurl's loader handle and throwaway SSL_CTX, WinHTTP's Schannel
 *   credential, are the loader's, OpenSSL's and Schannel's, named apart).
 *
 * ---------------------------------------------------------------------------
 * Each stack
 * ---------------------------------------------------------------------------
 *
 * libcurl (Linux), seen on this machine with curl 8.15.0 over OpenSSL
 * 3.5.9 (the record's "Probe" and lens 1):
 * - A floor is taken only from a libcurl built with one TLS library
 *   (no CURL_VERSION_MULTI_SSL) that is OpenSSL (`ssl_version` begins
 *   "OpenSSL/" or "quictls/"); any other, CR_RESULT_NET_UNSUPPORTED at the
 *   create or connect. CURLOPT_SSLVERSION would keep the floor there but
 *   replaces the library's configured minimum, lowering a system set
 *   higher (the record's "Probe"): Q1.
 * - CURLOPT_SSLVERSION stays at its default, so libcurl leaves the
 *   SSL_CTX at OpenSSL's configured minimum (curl 8.15.0 openssl.c
 *   2900-2911); a CURLOPT_SSL_CTX_FUNCTION callback, run after that
 *   (4283-4295) for every SSL_CTX libcurl makes, one per connection
 *   (4024), reads the minimum (SSL_CTX_ctrl, SSL_CTRL_GET_MIN_PROTO_VERSION,
 *   130; 0 is "the lowest"), raises it where lower (_SET_, 123), and
 *   checks the set returned 1 and a second read is at or above the floor;
 *   a miss fails the handshake (CURLE_SSL_CONNECT_ERROR, TLS_FAILED). The
 *   setopt, made per transfer (the client holds no easy handle), can't
 *   refuse over OpenSSL (setopt.c 2787-2798: only a TLS library without
 *   SSLSUPP_SSL_CTX), so its return is a guard too: TLS_FAILED.
 * - Whether the floor can be met is decided at the create or connect: a
 *   throwaway SSL_CTX (SSL_CTX_new(TLS_client_method()), which takes the
 *   system's configuration as libcurl's will) is read for its options
 *   (SSL_CTX_get_options: SSL_OP_NO_TLSv1_2, _NO_TLSv1_3) and freed with
 *   SSL_CTX_free (OpenSSL's memory, freed its way); a floor no version at
 *   or above which is left (1.3 before OpenSSL 1.1.1, by
 *   OpenSSL_version_num, or removed by the options; 1.2 with both
 *   removed) is CR_RESULT_NET_UNSUPPORTED there. The configuration's
 *   maximum isn't read: libcurl replaces it with OpenSSL's highest
 *   (openssl.c 2932-2944; lens 3's probe reached 1.3 under MaxProtocol
 *   TLSv1.2), so it never stops a floor.
 * - The functions are found in libcurl's own scope, never the process's:
 *   dladdr(curl_easy_init) names libcurl's file, dlopen(it,
 *   RTLD_NOW | RTLD_NOLOAD) its handle, dlsym(handle, ...) SSL_CTX_ctrl,
 *   SSL_version, TLS_client_method, SSL_CTX_new, SSL_CTX_get_options,
 *   SSL_CTX_free and OpenSSL_version_num in its dependencies; the last
 *   must match the version in `ssl_version`. Anything not found or not
 *   matching (a static libcurl and OpenSSL, another libssl first in the
 *   process) is CR_RESULT_NET_UNSUPPORTED at the create or connect. Kept
 *   in the object, never in a global. Carrottus links no TLS library.
 * - Checked again on every connection, new or reused, in the PREREQ
 *   callback both paths already set (after TLS, before the request),
 *   for a connection that uses TLS (a hop whose scheme, CURLINFO_SCHEME,
 *   is https or wss; a plain one passes):
 *   CURLINFO_TLS_SSL_PTR's backend is CURLSSLBACKEND_OPENSSL and
 *   SSL_version() of its SSL is at or above the floor, or the request is
 *   aborted (CURL_PREREQFUNC_ABORT): CR_RESULT_NET_TLS_FAILED, recording
 *   nothing, as the policy's refusal records nothing. So no success below
 *   the floor rests on the callback alone.
 * - The ceiling is unchanged (openssl.c 2932-2944).
 * - A server below it: CURLE_SSL_CONNECT_ERROR (35), TLS_FAILED already.
 *
 * WinHTTP (Windows), written, not compiled:
 * - WINHTTP_OPTION_SECURE_PROTOCOLS is a set, not a minimum, and replaces
 *   WinHTTP's own (the DefaultSecureProtocols registry entry, else the
 *   system's default: Windows 10 and 8.1 offer SSL 3 to TLS 1.2, Windows
 *   11 TLS 1.2 and 1.3; Microsoft Learn, "Option Flags"). So where the
 *   session is opened (crnet_win_open_session's callers) the backend asks
 *   the stack's own set first: the documented DefaultSecureProtocols value
 *   (HKLM ...\Internet Settings\WinHttp, Wow6432Node for a 32-bit
 *   process) where present, else the session's (WinHttpQueryOption); it
 *   keeps the part at or above the floor (for 1.2, _TLS1_2 | _TLS1_3; for
 *   1.3, _TLS1_3) and sets that. Nothing left (a floor of 1.3 on Windows
 *   10, whose set has no TLS 1.3), or a set refused for the protocol
 *   (ERROR_INVALID_PARAMETER, ERROR_NOT_SUPPORTED), is
 *   CR_RESULT_NET_UNSUPPORTED; any other failed query or set is the
 *   session's failure code, as today's session failures are. Never an
 *   assumed default set. Not verified yet, the whole.
 * - Schannel's registry settings are enforced under WinHTTP's choice: a
 *   protocol disabled there stays off whatever is asked (Microsoft Learn,
 *   "TLS registry settings": "can be restricted (but not expanded) by SSPI
 *   callers"). So the set kept is also narrowed by what Schannel can do
 *   for a client: QueryCredentialsAttributes(SECPKG_ATTR_SUPPORTED_PROTOCOLS)
 *   on a credential acquired and freed at the create or connect (it
 *   answers with the registry's disabling and Windows 10's lack of 1.3
 *   both); nothing left is UNSUPPORTED there.
 * - Under a floor the session is kept out of WinHTTP's process-wide
 *   connection pool (WINHTTP_OPTION_DISABLE_GLOBAL_POOLING, as the address
 *   policy does); a WinHTTP that refuses it is CR_RESULT_NET_UNSUPPORTED
 *   whenever a floor is chained, a policy or not.
 * - Under a floor, the WebSocket's session, its floor and pool switch are
 *   made before the socket counts as connect-called (crnetwinhttp.c
 *   2109-2145 sets that first today), an abort before then found by the
 *   lock as today, so the floor's refusal leaves the socket as it was;
 *   without a floor, the order as today.
 * - A server below it: 12030 (ERROR_WINHTTP_CONNECTION_ERROR, "... or an
 *   incompatible SSL protocol"), 12157 or 12175, not verified yet which.
 *   [CHANGED] Inside, on an https:// hop before
 *   WINHTTP_CALLBACK_STATUS_SENDING_REQUEST (the backend's guard tells the
 *   hop apart, its stage flag written and read under the guard's lock,
 *   crnetwinhttp.c 534-536), 12030 and 12157 are CR_RESULT_NET_TLS_FAILED
 *   under a floor only; without one, and after the request, as today, so
 *   no caller without a floor sees a code change.
 *
 * NSURLSession (Apple), written, not compiled:
 * - NSURLSessionConfiguration's TLSMinimumSupportedProtocolVersion
 *   (tls_protocol_version_TLSv12 or _TLSv13; macOS 10.15, iOS 13,
 *   watchOS 6, all below the deployment targets), set in
 *   crnet_apple_configuration(). Its numbers are the wire's, as
 *   CRNET_TLS_VERSION's are.
 * - App Transport Security stays a further gate (crnet.h, "TLS"): ATS
 *   already asks for 1.2 unless the application's Info.plist lowers it,
 *   and the floor doesn't lower it.
 * - A server below it: NSURLErrorSecureConnectionFailed, already
 *   CR_RESULT_NET_TLS_FAILED (crneturlsession.m).
 * - On watchOS the HTTP client takes the floor; the WebSocket connect desc
 *   isn't there (CRNET_EXT_WEBSOCKET 0).
 *
 * Android: Carrottus Net's Android backends are not written (card S47);
 * whichever stack they translate has the same duty.
 */

#ifndef CRNET_TLS_FLOOR_DRAFT_H
#define CRNET_TLS_FLOOR_DRAFT_H

#include "crnet.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * crcore.h, CR_STRUCT_TYPE, Carrottus Net's block:
 *
 * [ADDED] CR_STRUCT_TYPE_NET_TLS_FLOOR_DESC = 3019, after
 * CR_STRUCT_TYPE_NET_ADDRESS_REFUSAL (3018; 3016 is held by the approved
 * wait set draft):
 *
 *	/ ** crnet_tls_floor_desc (CR_STRUCT_BASE). Since 0.7.0. * /
 *	CR_STRUCT_TYPE_NET_TLS_FLOOR_DESC             = 3019,
 *
 * A macro here only so this file compiles beside today's crcore.h.
 */
#define CR_STRUCT_TYPE_NET_TLS_FLOOR_DESC ((CR_STRUCT_TYPE)3019)

/*
 * crnet.h, @defgroup crnet_tls, its brief. [CHANGED]: "no minimum TLS
 * version" leaves the known problems; the floor's own known problem joins
 * them:
 *
 *   ... there are no client certificates, no revocation checking and no
 *   way to read back the certificate a server presented; a
 *   crnet_tls_floor_desc is taken on libcurl only over OpenSSL
 *   (CR_RESULT_NET_UNSUPPORTED otherwise); and none of it has been run
 *   against a certificate issued by a public authority.
 *
 * And one paragraph added to the group's text, after "Three questions,
 * answered separately", as a fourth answered apart [CHANGED]:
 *
 *   - The lowest TLS version, in a crnet_tls_floor_desc chained onto the
 *     HTTP client desc or the WebSocket connect desc (crnet_tls_desc
 *     itself is frozen). Without one, the stack's own.
 *
 * And its sentence on CR_RESULT_NET_UNSUPPORTED ("only libcurl can say
 * that, of one built with a TLS library that lacks roots from memory or
 * pinning") [CHANGED]: "... for a crnet_tls_desc only libcurl can say
 * that, of one built with a TLS library that lacks roots from memory or
 * pinning; for a crnet_tls_floor_desc, any stack, as that struct says."
 */

/** @addtogroup crnet_tls
 * @{ */

/**
 * @brief A TLS version, numbered as on the wire (RFC 8446, 4.2.1: 0x0303
 * is TLS 1.2, 0x0304 TLS 1.3). [ADDED]
 *
 * Only the versions a floor may name are listed; a later TLS gets its
 * wire number as a new value. Since 0.7.0.
 */
typedef enum CRNET_TLS_VERSION {
	/** Not chosen; a floor refuses it. */
	CRNET_TLS_VERSION_NONE = 0,
	/** TLS 1.2 (RFC 5246). */
	CRNET_TLS_VERSION_1_2 = 0x0303,
	/** TLS 1.3 (RFC 8446). */
	CRNET_TLS_VERSION_1_3 = 0x0304,
} CRNET_TLS_VERSION;

/**
 * @brief The lowest TLS version the object's TLS with a server may use.
 * [ADDED] Since 0.7.0.
 *
 * Chained onto a crnet_http_client_desc or a crnet_websocket_connect_desc
 * (`base.next`, beside a crnet_address_policy_desc, in either order; one
 * of each). It holds for the TLS with the server the URL or a redirect
 * names; a proxy's own TLS (an https:// proxy the platform's settings
 * name) may be held to it or not, by stack, and where it is, a proxy
 * below it is CR_RESULT_NET_TLS_FAILED. It says nothing about a
 * connection without TLS: an http:// or ws:// URL, or a followed redirect
 * to one, goes in the clear; a caller that wants TLS only keeps
 * `follow_redirects` false and checks each URL's scheme. Without
 * one, which versions are taken is the stack's own, as before.
 *
 * A server that offers nothing at or above `minimum_version` is turned
 * away in the handshake, before anything of the request has gone out:
 * CR_RESULT_NET_TLS_FAILED from crnet_websocket_connect() or its continue,
 * or from the HTTP transfer call that was waiting when the connection came
 * up, as a certificate the crnet_tls_desc turns away is
 * (@ref crnet_tls "TLS"); where the stack refused it, its error is in
 * crnet_http_transfer_get_error() or crnet_websocket_get_error(); a
 * refusal by Carrottus Net's own check records nothing.
 *
 * It raises the stack's floor and never lowers it: where the stack's own
 * (a system's policy, a registry's setting, App Transport Security) is
 * higher, that stays; where the stack's own offers nothing at or above
 * it, or that can't keep it without lowering it (on libcurl, any TLS
 * library but OpenSSL, or an OpenSSL it can't reach: a static libcurl,
 * another libssl loaded first), the create or connect is
 * CR_RESULT_NET_UNSUPPORTED, whatever the URL's scheme. A miss is never a
 * success below the floor. Known problems, on WinHTTP (not verified
 * yet): what the stack can keep is read from its registry value, its
 * session and Schannel, and a floor it can't keep may still show as
 * CR_RESULT_NET_TLS_FAILED on every connection; and under a floor a
 * connection that breaks before the request is sent is
 * CR_RESULT_NET_TLS_FAILED.
 *
 * Under a floor the object shares no connection with any other object;
 * every one it uses was made under its own floor.
 *
 * Copied by the call it is given to; no pointer into it is kept.
 */
typedef struct crnet_tls_floor_desc {
	/** `type` is CR_STRUCT_TYPE_NET_TLS_FLOOR_DESC; `next` continues the
	 * root desc's chain, as that desc's `base` says. Set by the caller.
	 * See CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** CRNET_TLS_VERSION_1_2 or CRNET_TLS_VERSION_1_3; any other value,
	 * CRNET_TLS_VERSION_NONE included, is
	 * CR_RESULT_DESC_INVALID_PARAMETERS. */
	CRNET_TLS_VERSION minimum_version;
} crnet_tls_floor_desc;

/** @} */

/*
 * crnet_http_client_desc::base, its comment [CHANGED]:
 *
 *	/ ** `type` is CR_STRUCT_TYPE_NET_HTTP_CLIENT_DESC; `next` is NULL or a
 *	 * chain of a crnet_address_policy_desc, a crnet_tls_floor_desc, or
 *	 * both, in either order. Set by the caller. See CR_STRUCT_BASE. * /
 *
 * crnet_address_policy_desc::base, its comment [CHANGED] (crnet.h today:
 * "nothing is chained onto this struct yet"): `next` continues the root
 * desc's chain, as that desc's `base` says.
 *
 * crnet_http_client_create(), its @param desc and its failures [CHANGED]
 * (the rest as today):
 *
 *	@param[in]  desc       The TLS and proxy descs, and an address policy
 *	                       and a TLS floor chained on. ...
 *	@retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN A struct chained on whose type
 *	        isn't CR_STRUCT_TYPE_NET_ADDRESS_POLICY_DESC or
 *	        CR_STRUCT_TYPE_NET_TLS_FLOOR_DESC, a zero type included.
 *	@retval CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN Two policies, or two
 *	        floors, chained on. Of these two, the first met walking `next`.
 *	@retval CR_RESULT_DESC_INVALID_PARAMETERS `desc->tls` contradicts
 *	        itself, or a root isn't a certificate; then the floor's
 *	        `minimum_version` isn't one it takes (before any allocation);
 *	        then `desc->proxy` contradicts itself; then the policy breaks
 *	        one of its rules (crnet_address_policy_desc), its proxy rule
 *	        last.
 *	@retval CR_RESULT_NET_UNSUPPORTED The stack can't check the policy by
 *	        its `latest_check` (crnet_instance_get_address_check()); then
 *	        the stack can't keep the floor (crnet_tls_floor_desc); then,
 *	        on libcurl, its TLS library can't do what `desc->tls` asks (as
 *	        today; the record's Q3); or
 *	        the libcurl found at run time looks host names up
 *	        synchronously ...
 *
 * The transfer calls' CR_RESULT_NET_TLS_FAILED already covers a server,
 * or a connection's negotiated version, below the floor: unchanged.
 *
 * crnet_websocket_connect_desc::base, its comment [CHANGED], as the HTTP
 * client desc's above.
 *
 * crnet_websocket_connect(), its @param socket, its failures and the
 * group's "only destroy is left" [CHANGED] (the rest as today), one
 * sentence in each: "A connect refused by a check of its arguments or its
 * chain (CR_RESULT_STRUCT_*, CR_RESULT_NULL_DESC,
 * CR_RESULT_DESC_INVALID_PARAMETERS, CR_RESULT_NET_INVALID_URL, a
 * floor's CR_RESULT_NET_UNSUPPORTED) doesn't count as called: the socket
 * may be connected again." Already true of today's code on every stack
 * for the checks, so a correction for every caller; the policy's
 * UNSUPPORTED on WinHTTP waits on the record's Q2.
 *
 *	@retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN A struct chained on whose type
 *	        isn't CR_STRUCT_TYPE_NET_ADDRESS_POLICY_DESC or
 *	        CR_STRUCT_TYPE_NET_TLS_FLOOR_DESC, a zero type included.
 *	@retval CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN Two policies, or two
 *	        floors, chained on. Of these two, the first met walking `next`.
 *	@retval CR_RESULT_DESC_INVALID_PARAMETERS ... or `desc->tls`
 *	        contradicts itself; then the floor's `minimum_version` isn't
 *	        one it takes; then `desc->proxy` contradicts itself; then the
 *	        chained policy breaks one of its rules, its proxy rule last.
 *	@retval CR_RESULT_NET_UNSUPPORTED The stack can't check the chained
 *	        policy by its `latest_check`; then the stack can't keep the
 *	        floor (as for the HTTP client, whatever the URL's scheme);
 *	        then, libcurl: its TLS library can't do what `desc->tls` asks.
 *	        Found here, before the opening is begun, so never from
 *	        crnet_websocket_connect_continue(); the floor's with the
 *	        socket unchanged, libcurl's `desc->tls` one leaving only
 *	        destroy, as today.
 *
 * Unchanged: crnet_tls_desc, CRNET_TLS_TRUST, every other call and, for
 * an object without a floor, every code.
 * CR_RESULT_NET_TLS_FAILED's one-line comment in crcore.h ("Handshake or
 * certificate check failed.") already covers a floor's refusal.
 */

/*
 * ---------------------------------------------------------------------------
 * Inside (not public; for the build)
 * ---------------------------------------------------------------------------
 *
 * - crnet_address_policy_find() becomes one walk of the chain for both
 *   accepted types (cr_struct_check_chain with two, as today with one),
 *   handing back the policy and the floor; every create and connect calls
 *   it where it does today. The floor's check (the two values) is one
 *   helper in src/net/crnetshared.h, run by every backend immediately
 *   after crnet_tls_desc_check(), before any allocation, so the order is
 *   the same on every stack.
 * - Each backend keeps the value (one CRNET_TLS_VERSION, NONE for no
 *   floor) beside its TLS copy: libcurl's struct crnet_curl_tls, WinHTTP's
 *   struct crnet_win_tls, Apple's CrNetTLS; no allocation.
 * - libcurl: the functions found at the create or connect and kept in
 *   the object with the floor, the dlopen handle closed with it and on
 *   every failure; the feasibility check's throwaway SSL_CTX; the SSL_CTX
 *   callback (its CURLOPT_SSL_CTX_DATA the object's) and the check in the
 *   existing PREREQ callbacks (crnetcurl.c 1246, 2056). On a WebSocket
 *   all of the floor's finding runs before `connect_called` is set
 *   (crnetcurl.c 2023-2026); today's tls_apply refusal after it is as
 *   today.
 * - WinHTTP: the registry read, Schannel's credential
 *   (AcquireCredentialsHandle, QueryCredentialsAttributes: `secur32`
 *   joins `winhttp crypt32 bcrypt iphlpapi` in CMakeLists.txt's Windows
 *   link), the query and set on the session, and the staged mapping
 *   (above). Its WebSocket path's refusal of DISABLE_GLOBAL_POOLING is
 *   CONNECT_FAILED today (crnetwinhttp.c 2139-2151) where crnet.h says
 *   UNSUPPORTED for the policy: UNSUPPORTED whenever a floor is chained;
 *   the policy alone is the record's Q2, not changed here.
 * - The callbacks run inside the multi on the caller's thread and use only
 *   stack memory; NSURLSession reads the floor once, into the
 *   configuration. No new concurrent path but WinHTTP's stage flag.
 *
 * ---------------------------------------------------------------------------
 * ABI (read against abi.txt, 2026-12-16)
 * ---------------------------------------------------------------------------
 *
 * Added only: one CR_STRUCT_TYPE value (3019), one enum (CRNET_TLS_VERSION,
 * three values), one struct (crnet_tls_floor_desc). No layout, value or
 * signature changes, so no ABI break: an existing caller passes no floor
 * and gets today's behaviour, codes included; and a library before the
 * floor refuses one with CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN (CONVENTIONS.md,
 * "Struct bases"), never skipping it. Before 1.0 a minor may add anything
 * (crcore.h, "Version"); CRNET_ADDRESS_CHECK came the same way. Lines
 * `--update-abi` should write: CR_STRUCT_TYPE_NET_TLS_FLOOR_DESC = 3019;
 * CRNET_TLS_VERSION_NONE = 0, _1_2 = 771, _1_3 = 772; struct
 * crnet_tls_floor_desc size=24 align=8 (base @0, minimum_version @16);
 * the two typedefs. Then the misuse generator. What 1.0 freezes: the
 * struct's layout and the enum's values. A later TLS is a new enumerator
 * with its own "Since"; an older library refuses it as
 * CR_RESULT_DESC_INVALID_PARAMETERS (the caller asks cr_get_version()).
 * A ceiling, if ever needed, is a struct chained on of its own.
 * Other pending drafts on crnet.h: crnet_wait_set_draft.h holds 3016;
 * crnet_websocket_protocol_draft.h changes other lines of
 * crnet_websocket_connect()'s comment and the test server, and adds no
 * struct type. Whichever builds second applies its changes onto the
 * other's text.
 *
 * ---------------------------------------------------------------------------
 * Tests (none runs now; each first seen failing at the build)
 * ---------------------------------------------------------------------------
 *
 * The test server (tests/crnet_test_server.py) gains four listeners, each
 * from its own pinned SSLContext, as today's https and wss are two
 * (578-585, 418-430): `tls12_https_port`, `tls12_wss_port` (minimum and
 * maximum 1.2), `tls11_https_port`, `tls11_wss_port` (1.1, ciphers at
 * `@SECLEVEL=0`; a port of 0 where this Python can't set 1.1, the tests
 * using it then skipped). It counts requests (handle_any) and upgrades
 * (ws_connection) per listener, after the handshake. The runner runs
 * crnet_test as today, then three times more with OPENSSL_CONF set on
 * crnet_test's command alone, never the server's (whose default context
 * it would change): parts `tls_floor_min13` (MinProtocol TLSv1.3),
 * `tls_floor_no13` ("Protocol = -TLSv1.3") and `tls_floor_max12`
 * (MaxProtocol TLSv1.2), each reporting itself not run without the
 * variable. Each file replaces Fedora's crypto policy whole.
 * Linux only.
 *
 * First seen failing at run time: the declarations land first with
 * backends that keep the floor and act on nothing; on libcurl (this
 * machine) tests 1, 5 and 10 then fail by their results, 9 by not
 * linking; the rest pass already (2, 3, 4's checks if they land with the
 * declarations, 6, 7, 8, 11: regression checks, 7 catching version 1's
 * design). Then the backends are built. The HTTP client and the
 * WebSocket both, again at the Mac's port pass and a Windows pass (X65):
 * 1. Floor 1.3 against the 1.2 listeners: CR_RESULT_NET_TLS_FAILED from
 *    crnet_http_transfer_start(); from a CRNET_NO_WAIT start, by
 *    _receive_response(); from crnet_websocket_connect(), and after a
 *    CRNET_NO_WAIT connect from its continue. No request or upgrade
 *    counted; `_get_error` holds the stack's code (on Windows, which).
 * 2. Floor 1.2 against the 1.2 listeners, floor 1.3 against today's
 *    (1.3), and floor 1.3 on http:// and ws:// against the plain
 *    listeners: CR_SUCCESS and the answer.
 * 3. Floor 1.2 against the 1.1 listeners: CR_RESULT_NET_TLS_FAILED. The
 *    chain absent against them recorded; the floor's effect asserted
 *    only where that half succeeded (likely only Windows 10).
 * 4. Checks and their order: `minimum_version` 0, 0x0301, 0x0302, 0x0305
 *    and 2 each CR_RESULT_DESC_INVALID_PARAMETERS, on a ws:// URL too;
 *    two floors, one bad, CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN; a type-0
 *    struct beside a floor, _UNKNOWN_IN_CHAIN; a bad floor beside a policy
 *    the stack can't check, DESC_INVALID_PARAMETERS before UNSUPPORTED; a
 *    floor and a policy in both orders, and a floor on http:// and ws://,
 *    accepted. Every refusal leaves the out handle NULL. The order among
 *    the TLS desc, floor and policy (one code) is not observable.
 * 5. Redirects under floor 1.3, follow_redirects true: http:// and ws://
 *    redirected to the 1.2 listeners, CR_RESULT_NET_TLS_FAILED on the hop
 *    (libcurl's ws:// half CR_RESULT_NET_WS_UPGRADE_REFUSED with the 3xx,
 *    as crnet.h says libcurl follows no WebSocket redirect).
 * 6. A client without a floor reaches the 1.2 listener and keeps its
 *    connection; one with floor 1.3 then asks: CR_RESULT_NET_TLS_FAILED.
 *    It discriminates on WinHTTP (the pool); on the others, a regression
 *    check. A resumed 1.2 session can't pass a client offering only 1.3.
 * 7. Part `tls_floor_min13`: the chain absent and floor 1.2 both refuse
 *    the 1.2 listeners (CR_RESULT_NET_TLS_FAILED), the file's 1.3 kept.
 *    It fails an SSLVERSION-based floor (version 1's design).
 * 8. A new sweep, refuse_only = asked + n for each n until CR_SUCCESS,
 *    over crnet_http_client_create with and without a floor and
 *    crnet_websocket_connect against the 1.2 wss listener: refusals equal
 *    in count, the out handle NULL, crtest_allocator_clean. The
 *    dlopen(RTLD_NOLOAD) reference, which the tracker can't see, is
 *    closed on every path: read in the diff. cr_noalloc_tests has no HTTP
 *    scenario; the per-connection callback allocates nothing.
 * 9. Debug seams beside the backends' own (crnet_curl___testing_*,
 *    crnetcurl.c 809-853; crnet_test.c 7395-7413): what a create or
 *    connect finds is forced by a Debug-only field on the instance, set by
 *    crnet_curl___testing_tls_floor_next_create(instance, flags) and
 *    cleared by the next create or connect ("functions not found",
 *    "floor not met": UNSUPPORTED, nothing made); the guards by one on the
 *    object, crnet_curl___testing_tls_floor(object, flags) ("SET returns
 *    0", "PREREQ reads below the floor": TLS_FAILED, no request counted).
 *    WinHTTP's the same, for a refused set (UNSUPPORTED) and a failed
 *    query (the session's failure code). A MultiSSL or non-OpenSSL
 *    libcurl stays untested.
 * 10. Part `tls_floor_no13`: floor 1.3, CR_RESULT_NET_UNSUPPORTED at the
 *    create and the connect, the socket still connectable; without a
 *    floor, CR_SUCCESS at 1.2. Part `tls_floor_max12`: floor 1.3,
 *    CR_SUCCESS at 1.3 (libcurl's own maximum), so the create's finding
 *    reads no maximum.
 * 11. cr_misuse_tests ten times in Debug, a regression run (no new call).
 *
 * ---------------------------------------------------------------------------
 * What was compared
 * ---------------------------------------------------------------------------
 *
 * libcurl's CURLOPT_SSLVERSION and CURLOPT_SSL_CTX_FUNCTION (curl.se;
 * curl 8.15.0's lib/setopt.c, lib/vtls/openssl.c, lib/vtls/gtls.c,
 * lib/vtls/vtls.c) and their behaviour on this machine; WinHTTP's
 * WINHTTP_OPTION_SECURE_PROTOCOLS, DefaultSecureProtocols and its error
 * codes (Microsoft Learn, "Option Flags", "Error Messages", "TLS registry
 * settings"); NSURLSessionConfiguration's
 * TLSMinimumSupportedProtocolVersion and tls_protocol_version_t (Apple
 * Developer); OpenSSL 3's SSL_CTX_ctrl proto-version controls,
 * SSL_CTX_get_options and its configuration's MinProtocol, MaxProtocol
 * and Protocol (openssl.org); glibc's dladdr, dlopen and dlsym;
 * Schannel's QueryCredentialsAttributes and
 * SECPKG_ATTR_SUPPORTED_PROTOCOLS (Microsoft Learn); RFC 8446 4.2.1 for
 * the numbers. In Carrottus: how the
 * address policy is chained onto the same two descs (its draft,
 * drafts/built/crnet_http_address_policy_draft.h), whose check order and
 * duplicate rule the floor follows.
 */

#ifdef __cplusplus
}
#endif

#endif /* CRNET_TLS_FLOOR_DRAFT_H */
