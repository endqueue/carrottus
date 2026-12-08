/*
 * crnet_http_address_policy_draft.h - Carrottus Net: an HTTP client's and a
 * WebSocket's address policy, checked against the address the stack
 * connects to on every hop, and the connected address as a getter (card
 * S101, parts K1 and K2).
 *
 * APPROVED by the user 2026-12-05, version 8 (SHA-256 in CRNET_TODO.md,
 * S101's section); Q1 to Q10 each answered a, as recommended (DECISIONS.md,
 * S103). Not built, not in any target.
 * Built on the Mac 2026-12-08 (lines beginning "Built on" are left out of the approved hash).
 * No version raise while carrottus' 0.7.0 is untagged (card X2): every
 * "Since 0.7.0" below is what CARROTTUS_VERSION reads when it is built,
 * 0.8.0 if v0.7.0 is tagged first; the build writes it.
 *   Version 1: the first.
 *   Version 2, lens 1 (security); 3, lens 2 (each stack, a probe on macOS 27
 *   and curl 8.18.0's source); 4, lens 3 (the tests); 5, lens 4 (the
 *   conventions); 6, lens 5 (a caller fetching URLs it didn't write); 7,
 *   lens 6 (ABI and versions); 8, lens 7 (Android and iOS, and the whole).
 *   Findings: the workspace's prompts/crnet_http_address_policy_draft_record.md.
 *
 * Written against include/crnet.h and include/crcore.h as read on
 * 2026-12-05 (carrottus 0.7.0, untagged), the HTTP front end
 * (src/net/crnethttp.c, src/net/crnetshared.h), the three stacks
 * (src/net/backends/linux/crnetcurl.c, windows/crnetwinhttp.c,
 * apple/crneturlsession.m) and abi.txt; the stacks' own documentation as
 * listed under "Each stack" below.
 *
 * Every declaration below is marked [ADDED], [CHANGED] or [REMOVED];
 * nothing unmarked changes. It compiles beside today's crnet.h: an [ADDED]
 * result or struct type is a macro here only so the file compiles (the form
 * of crnet_udp_draft.h); a [CHANGED] declaration that crnet.h already
 * makes is repeated only where crnet.h doesn't make it (#if !CRNET_EXT_TCP),
 * so that it doesn't collide; text that changes without a declaration is a
 * comment marked [CHANGED]. Checked with
 *   clang -fsyntax-only -std=c11 -Wall -Wextra -Werror -pedantic -I include -x c
 *   clang -fsyntax-only -std=c++17 -Wall -Wextra -Werror -pedantic -I include -x c++
 * after crnet.h, with -DCARROTTUS_PLATFORM_APPLE=1, with that and
 * -DCARROTTUS_PLATFORM_WATCHOS=1, with -DCARROTTUS_PLATFORM_WIN32=1 and with
 * -DCARROTTUS_PLATFORM_LINUX=1.
 *
 * ---------------------------------------------------------------------------
 * Why
 * ---------------------------------------------------------------------------
 *
 * The HTTP client and the WebSocket client hand a URL's host name to the
 * stack, which looks it up and connects (crnet.h, "Host names"). A caller
 * fetching URLs it didn't write - from a file, or typed by a person - can
 * refuse a URL whose host is a numeric address it doesn't want reached, but
 * not a name: the name's addresses are the stack's to find, and a name may
 * resolve to 127.0.0.1, to a router at 192.168.1.1 or to fe80::1 at the
 * moment the stack looks it up, whatever it resolved to a moment before
 * (DNS rebinding). A server it did mean to reach may also redirect it there,
 * and the stack follows the redirect without the caller seeing the hop
 * (follow_redirects). So a caller can't keep such URLs away from addresses
 * it names from above; only the layer that sees the address the stack
 * connects to can. What a policy refuses is what it names: classes by
 * prefix, and prefixes the caller gives. A machine's own global addresses
 * and its network's global prefixes (an IPv6 home network is global
 * unicast) are in no class; the caller names them as prefixes, from
 * crnet_interface_enumerate() or its own knowledge.
 *
 * Two parts:
 *
 * - K1, a policy: a struct chained onto crnet_http_client_desc and
 *   crnet_websocket_connect_desc naming classes of addresses (loopback,
 *   private, link-local, ...) and prefixes of the caller's. A connection the stack makes to an address
 *   in one of them, on any hop, fails the transfer or the connect with
 *   CR_RESULT_NET_ADDRESS_REFUSED. Nothing is refused unless the caller
 *   chains one.
 * - K2, the connected address: a getter of the address a transfer or a
 *   WebSocket connected to, for a log, and for the same check after the
 *   fact. An after-the-fact check can't unsend a request: by the time the
 *   address is read, the request (and its body) has reached it.
 *
 * And what both need:
 *
 * - The classes, one bit each, by exact prefixes and RFCs, with every form
 *   of an IPv4 address embedded in an IPv6 one decoded and the inner
 *   address classed, by an internal pure classifier.
 * - crnet_address on every platform. HTTP is on watchOS and TCP isn't, and
 *   crnet_address is declared under CRNET_EXT_TCP today; it moves out
 *   [CHANGED], with its two text functions, which are pure.
 *
 * A caller's own lookup first narrows the window but can't close it (the
 * stack's lookup may answer differently), and a resolve-then-pin inside
 * Carrottus Net can't be had on NSURLSession for https:// nor holds past a
 * redirect: the check has to be on the connection.
 *
 * ---------------------------------------------------------------------------
 * The rule, and where each stack holds it
 * ---------------------------------------------------------------------------
 *
 * The stacks differ in where they let a connection's address be seen, so
 * the policy names the latest point the caller accepts the check at
 * (CRNET_ADDRESS_CHECK), and a stack that can't check by then refuses the
 * policy when it is handed over (CR_RESULT_NET_UNSUPPORTED), never later
 * and never silently:
 *
 * | latest_check   | Promise                                                                                   | libcurl | WinHTTP  | NSURLSession |
 * |----------------|-------------------------------------------------------------------------------------------|---------|----------|--------------|
 * | BEFORE_CONNECT | no connection is opened to a refused address, on any hop                                  | yes     | refused until W1 | refused |
 * | BEFORE_REQUEST | no byte of a request (line, headers, body) reaches one; a TCP connection and over TLS a handshake (its server name, any resumed session) may | yes | yes (W1) | refused |
 * | BEFORE_END     | an HTTP transfer never ends in success, nor a WebSocket connect succeeds, when any hop's connection was to one | yes | yes (W1) | yes (W2) |
 *
 * Under BEFORE_END the request may have reached the refused address and the
 * response's status, headers and body bytes may have been handed over: the
 * caller acts on nothing of the response until the call that reports its
 * end has returned success, and a transfer ended, aborted or destroyed
 * before that has had no check. Under BEFORE_REQUEST and BEFORE_END,
 * whether a refused address answers on its port may show in the result
 * and its time (a refusal after a connection, a connect failure without);
 * BEFORE_CONNECT is the point without that.
 *
 * Each stack (sources in "Each stack" below):
 *
 * - libcurl: CURLOPT_OPENSOCKETFUNCTION is called instead of socket() with
 *   the address libcurl is about to connect to, for every connection, a
 *   redirect's included; CURL_SOCKET_BAD refuses it ("can be used for IP
 *   address block listing", its man page). libcurl 8.x then tries the
 *   name's next address (cf-ip-happy.c) and fails CURLE_COULDNT_CONNECT
 *   when none is left, which the backend makes ADDRESS_REFUSED when any of
 *   the hop's attempts was refused (the flag cleared at each hop's PREREQ).
 *   The callback makes the socket with what libcurl hands it (IPPROTO_TCP).
 *   CURLOPT_PREREQFUNCTION (7.80.0) comes for every request on a new or
 *   reused connection, after TLS, before the request, a CONNECT_ONLY
 *   WebSocket's upgrade included (multi.c): checked again there, and the
 *   address recorded for K2. An address that isn't a crnet_address (another
 *   family or purpose, a primary IP that doesn't parse) is UNVERIFIED.
 *   Every client sets CURLOPT_REDIR_PROTOCOLS_STR "http,https"
 *   (CURLOPT_REDIR_PROTOCOLS before 7.85.0) and none HTTP/3 or Alt-Svc.
 *   All three check points hold (the build needs libcurl 7.84).
 * - WinHTTP: under a policy the session sets
 *   WINHTTP_OPTION_DISABLE_GLOBAL_POOLING (195, "global, cross-session
 *   pooling is legacy behavior") before any handle is made from it, so it
 *   reuses only its own connections (where WinHTTP refuses the option, a
 *   policy is CR_RESULT_NET_UNSUPPORTED); HTTP/3 is never enabled.
 *   BEFORE_CONNECT is UNSUPPORTED until W1 shows that a WinHttpCloseHandle
 *   inside WINHTTP_CALLBACK_STATUS_CONNECTING_TO_SERVER, on its address
 *   string, stops the connection (Microsoft's page is silent on it).
 *   WINHTTP_CALLBACK_STATUS_SENDING_REQUEST comes before a request goes
 *   out; there the backend reads WINHTTP_OPTION_CONNECTION_INFO
 *   (RemoteAddress a SOCKADDR_STORAGE with its scope) and, for a refused
 *   address, closes the request handle (as crnet_http_transfer_abort()
 *   does) before returning. Microsoft documents that option as readable
 *   "when WinHttpReceiveResponse returns", for "the first non-30X
 *   response": that it names each hop's own connection there is W1's to
 *   show. A per-hop flag, set by a SENDING_REQUEST whose check passed and
 *   cleared at each WINHTTP_CALLBACK_STATUS_REDIRECT, makes a REDIRECT or
 *   HEADERS_AVAILABLE that finds it clear CR_RESULT_NET_ADDRESS_UNVERIFIED:
 *   a hop sent unchecked is never passed. Each CONNECTING_TO_SERVER address
 *   is recorded too, so a failure after a refused one is REFUSED, closing
 *   the port oracle for new connections. If W1's SENDING_REQUEST items
 *   fail, WinHTTP's earliest is BEFORE_END, read at each REDIRECT (closing
 *   the handle there cancels, per Microsoft's page) and at
 *   HEADERS_AVAILABLE; if that fails too, WinHTTP holds no policy.
 * - NSURLSession: no delegate call names the address before a request is
 *   sent. The address is in the task's metrics
 *   (NSURLSessionTaskTransactionMetrics' remoteAddress and remotePort,
 *   macOS 10.15, iOS 13, watchOS 6), one transaction per request, handed
 *   over in URLSession:task:didFinishCollectingMetrics:. For a data task
 *   that is at its end, before didCompleteWithError; for a WebSocket task,
 *   before webSocketTask:didOpenWithProtocol:, one transaction with the
 *   101, and not again at the socket's end (both seen on macOS 27, the
 *   delegate queue serial; W2, W3). So BEFORE_CONNECT and BEFORE_REQUEST are
 *   refused, and BEFORE_END is held by the backend keeping the transfer's
 *   end, or the WebSocket connect's success, back until the metrics are in.
 *   The end of a task that completed without error is
 *   CR_RESULT_NET_ADDRESS_REFUSED when any transaction's address is
 *   refused, and CR_RESULT_NET_ADDRESS_UNVERIFIED when a transaction has
 *   isProxyConnection
 *   (iCloud Private Relay: its remoteAddress is the relay's, "and not the
 *   origin server", NSURLSession.h), a nil remoteAddress, or a
 *   resourceFetchType other than NetworkLoad; the NetworkLoad transactions
 *   are fewer than the hops the backend counted (one, and one for each
 *   redirect willPerformHTTPRedirection let through), none included; or
 *   the metrics' redirectCount differs from that count (Q5). A task that
 *   failed keeps its own failure (a closed port's transaction has a nil
 *   address), unless one of its transactions' addresses is refused.
 *   Metrics not in when didCompleteWithError has come are UNVERIFIED; a
 *   call whose limit runs out before either is CR_RESULT_NET_TIMED_OUT. On
 *   iOS multipathServiceType stays None (its default; macOS and watchOS
 *   have none), and a transaction with isMultipath (its address the first
 *   subflow's only) is UNVERIFIED. With iCloud Private Relay on, the system
 *   sends an app's http:// and ws:// through its relay (WWDC21 10096), so
 *   those hops are UNVERIFIED (THROUGH_SYSTEM_PROXY); https:// and wss://
 *   don't go through it. ATS refuses a plain http:// before any connection.
 * - Android (card S47; a stub until then: every create is refused and
 *   crnet_instance_get_address_check() gives NONE): held to this table
 *   like the others, naming its earliest point in crnetshared.h. libcurl as
 *   on Linux (BEFORE_CONNECT; Private DNS and DNS64 behind getaddrinfo);
 *   OkHttp through JNI BEFORE_CONNECT only by a SocketFactory whose sockets
 *   refuse in connect() (EventListener "cannot throw exceptions"), its own
 *   ConnectionPool and Proxy.NO_PROXY (from knowledge); Cronet NONE (no
 *   connect hook, no peer address in UrlResponseInfo). With 464XLAT a
 *   socket's peer is the IPv4 address itself (CLAT's 192.0.0.0/29 is
 *   NOT_GLOBAL).
 *
 * Proxies: through a proxy the address any hook sees is the proxy's, and
 * the proxy looks the server up itself, so a policy needs CRNET_PROXY_NONE
 * (Q2); a zeroed proxy desc is SYSTEM, so the caller sets NONE on purpose.
 * Private Relay is the NSURLSession case above. A VPN or transparent proxy
 * that resolves names itself and hands the stack an address of its own is
 * outside the policy; NOT_GLOBAL refuses its usual range (198.18.0.0/15).
 *
 * ---------------------------------------------------------------------------
 * For the user
 * ---------------------------------------------------------------------------
 *
 * Q1. Three check points, the caller naming the latest it accepts (a,
 *     recommended: Apple keeps a policy at BEFORE_END, libcurl's
 *     before-connect isn't lost); or (b) BEFORE_REQUEST only, Apple left
 *     with K2 alone.
 * Q2. A policy needs CRNET_PROXY_NONE (a, recommended: through a proxy the
 *     server's address is never seen); or (b) it checks the proxy's.
 * Q3. Shared address space (100.64.0.0/10) and unique local addresses
 *     (fc00::/7) each their own class (a, recommended: each is local by its
 *     RFC but neither is RFC 1918's, and the caller says which it refuses);
 *     or (b) both inside PRIVATE.
 * Q4. 64:ff9b:1::/48 decoded at each RFC 6052 length that fits, the u
 *     octet ignored, the union classed (a, recommended: the length is the
 *     network's, and one guess can be steered round); or (b) /96 only.
 * Q5. On NSURLSession a hop through a system proxy (isProxyConnection),
 *     with no remoteAddress, from a cache, or missing from the metrics
 *     is CR_RESULT_NET_ADDRESS_UNVERIFIED under a policy (a, recommended:
 *     never a pass, and told apart from a refusal); or (b) it passes.
 * Q6. The classifier internal (a, recommended: the policy holds at least
 *     BEFORE_END on every stack built today, so a caller's own check after the fact
 *     adds nothing a log needs, and Carrottus translates no RFC table for
 *     its own sake); or (b) public, crnet_address_get_classes() and
 *     crnet_address_policy_check(), pure.
 * Q7. The caller's refused, allowed and NAT64 prefixes in the policy (a,
 *     recommended: what no class names would otherwise be a pass, and a
 *     local service the person chose would mean dropping the policy); or
 *     (b) classes only.
 * Q8. THIS_MACHINE and ON_LINK read from the interface table at each check
 *     (a, recommended: a caller's snapshot goes stale as addresses rotate
 *     and networks change); or (b) the caller's refused_prefixes only.
 * Q9. A query of the earliest check and a refusal's reason (a,
 *     recommended: the caller picks a check point without trying creates,
 *     and tells the person why); or (b) the results alone.
 * Proposed, not drafted (each a card if taken): a system-proxy query per
 * URL, so a caller can say a policy can't be held behind a required proxy;
 * a NAT64 prefix query (RFC 7050, getaddrinfo of ipv4only.arpa, on every
 * platform; Apple declares no public call for it).
 * Q10. watchOS's NAT64 gap (no resolver there to find the prefixes): (a,
 *     recommended) stated as a known problem now, the query its own card;
 *     or (b) the query taken into this card.
 * Also for the review: Android's S47 prompt
 * (prompts/android_02b_carrottus_platform_draft_mac.md) should list "the
 * address policy's earliest check point (S101)" among its choices.
 *
 * ---------------------------------------------------------------------------
 * What isn't classed
 * ---------------------------------------------------------------------------
 *
 * Global unicast IPv4, and IPv6 inside 2000::/3 outside the blocks below:
 * every other special-purpose block RFC 6890's registries mark "Globally
 * Reachable: False" is NOT_GLOBAL. A network-specific NAT64 prefix (RFC
 * 6052 2.2) and a network's global prefixes can't be recognised from the
 * address; the caller names them in the policy (nat64_prefixes,
 * refused_prefixes).
 */

#ifndef CRNET_HTTP_ADDRESS_POLICY_DRAFT_H
#define CRNET_HTTP_ADDRESS_POLICY_DRAFT_H

#include "crnet.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ===========================================================================
 * crcore.h
 * ======================================================================== */

/* [ADDED] A connection the stack made, or was about to make, under the
 * object's crnet_address_policy_desc was to an address the policy refuses:
 * on a redirect's hop as well as the first. Only destroy is left. Since
 * 0.7.0. (In crcore.h: CR_RESULT_NET_ADDRESS_REFUSED = 3050.) */
#define CR_RESULT_NET_ADDRESS_REFUSED ((CR_RESULT)3050)

/* [ADDED] The stack hasn't said which address the object connected to:
 * not yet, or not at all (no connection was made). Since 0.7.0.
 * (In crcore.h: CR_RESULT_NET_ADDRESS_NOT_AVAILABLE = 3051.) */
#define CR_RESULT_NET_ADDRESS_NOT_AVAILABLE ((CR_RESULT)3051)

/* [ADDED] The stack didn't say which address a connection under the
 * object's address policy was to, or said one that isn't an address: a
 * hop through a proxy the object didn't ask for, with no address, from a
 * cache, or missing from what the stack reported. The policy can't be held
 * for it. Only destroy is left. Since 0.7.0.
 * (In crcore.h: CR_RESULT_NET_ADDRESS_UNVERIFIED = 3052.) */
#define CR_RESULT_NET_ADDRESS_UNVERIFIED ((CR_RESULT)3052)

/* [ADDED] crnet_address_policy_desc (CR_STRUCT_BASE). 3016 is held by the
 * approved wait set draft (crnet_wait_set_draft.h). Since 0.7.0.
 * (In crcore.h: CR_STRUCT_TYPE_NET_ADDRESS_POLICY_DESC = 3017.) */
#define CR_STRUCT_TYPE_NET_ADDRESS_POLICY_DESC ((CR_STRUCT_TYPE)3017)

/* [ADDED] crnet_address_refusal (CR_STRUCT_BASE_OUT). Since 0.7.0.
 * (In crcore.h: CR_STRUCT_TYPE_NET_ADDRESS_REFUSAL = 3018.) */
#define CR_STRUCT_TYPE_NET_ADDRESS_REFUSAL ((CR_STRUCT_TYPE)3018)

/* [CHANGED] crcore.h's CR_RESULT brief: "3001-3052 Carrottus Net
 * (`CR_RESULT_NET_*`)" (it read 3001-3048 and CR_RESULT_CRNET_*).
 * [CHANGED] crcore.h's "Version" table, the minor's row: "... enumerators,
 * and an `_ALL` mask macro grown with its enum". */

/* ===========================================================================
 * crnet.h, "Addresses": out of CRNET_EXT_TCP
 * ======================================================================== */

/* [CHANGED] The group "Addresses" (CRNET_MAX_ADDRESS_STRING_LEN,
 * CRNET_ADDRESS_FAMILY, crnet_address, crnet_address_from_string() and
 * crnet_address_to_string()) moves out of `#if CRNET_EXT_TCP`, before it,
 * unchanged but for its brief: "An IP address and a port as a value: what
 * TCP and UDP sockets, the resolver, the interface listing, service
 * discovery and the HTTP and WebSocket clients' peer addresses hand over
 * and take. On watchOS since 0.7.0 (under CRNET_EXT_TCP before)." Why:
 * the HTTP client is on every platform, watchOS included,
 * and its peer address is a crnet_address. The two text functions are
 * inet_pton and inet_ntop, which watchOS has.
 *
 * [CHANGED] CRNET_EXT_TCP's brief loses "and crnet_address": "1 when this
 * build has TCP sockets and listeners, the resolver that finds addresses
 * for them, the interface listing (crnet_interface_enumerate()), and a wait
 * set's calls for them; 0 when it has none of them."
 *
 * [REMOVED] The two #error checks "CRNET_EXT_UDP needs crnet_address" and
 * "CRNET_EXT_DISCOVERY needs crnet_address", and the comments above them:
 * crnet_address is everywhere.
 *
 * Repeated here only where today's crnet.h doesn't declare them, so that
 * this file compiles beside it on every platform. */
#if !CRNET_EXT_TCP

#define CRNET_MAX_ADDRESS_STRING_LEN 46

typedef enum CRNET_ADDRESS_FAMILY {
	CRNET_ADDRESS_FAMILY_ANY  = 0,
	CRNET_ADDRESS_FAMILY_IPV4 = 1,
	CRNET_ADDRESS_FAMILY_IPV6 = 2,
} CRNET_ADDRESS_FAMILY;

/* Frozen: a value type, passed in and filled in alike. It never changes; a new need gets a new type. */
typedef struct crnet_address {
	CRNET_ADDRESS_FAMILY family;
	uint32_t             scope_id;
	uint8_t              bytes[16];
	uint16_t             port;
	uint16_t             reserved;
} crnet_address;

CR_RESULT crnet_address_from_string(
    const char *text,
    uint16_t port,
    uint32_t scope_id,
    crnet_address *out_address);

CR_RESULT crnet_address_to_string(
    const crnet_address *address,
    char out_text[CRNET_MAX_ADDRESS_STRING_LEN]);

#endif /* !CRNET_EXT_TCP */

/* ===========================================================================
 * crnet.h, "HTTP and WebSocket": the address policy
 * ======================================================================== */

/**
 * @brief [ADDED] The classes of address a policy may refuse, one bit each,
 * by the prefixes below and nothing else. Since 0.7.0.
 *
 * An address may be in none (global unicast) or in several (an embedded
 * address's classes are added to its own). New classes are appended as new
 * bits up to bit 30 (bit 31 is never a class), never renumbered; a bit
 * this build doesn't know is
 * CR_RESULT_DESC_INVALID_PARAMETERS where a policy is handed over. Every
 * class is a range the public internet doesn't route to, or this machine
 * and its links.
 *
 * An IPv4 address embedded in an IPv6 one is decoded and classed as that
 * IPv4 address; these forms are classed by their inner addresses alone:
 *
 * | Form                     | Prefix                | IPv4 address at                                     | Source               |
 * |--------------------------|-----------------------|-----------------------------------------------------|----------------------|
 * | IPv4-mapped              | ::ffff:0:0/96         | bytes 12-15                                         | RFC 4291 2.5.5.2     |
 * | IPv4-compatible          | ::/96 but ::/128, ::1/128 | bytes 12-15                                     | RFC 4291 2.5.5.1     |
 * | IPv4-translated          | ::ffff:0:0:0/96       | bytes 12-15                                         | RFC 2765 2.1 (obsoleted by RFC 6145; decoded since a stack may still translate it) |
 * | NAT64, well-known        | 64:ff9b::/96          | bytes 12-15                                         | RFC 6052 2.1         |
 * | NAT64, local use         | 64:ff9b:1::/48        | each length of RFC 6052 2.2 that fits: /48 (bytes 6-7, 9-10), /56 (7, 9-11), /64 (9-12), /96 (12-15); every result classed | RFC 8215, RFC 6052 2.2 |
 * | NAT64, the caller's      | a policy's nat64_prefixes (/32, /40, /48, /56, /64, /96) | RFC 6052 2.2's layout for the length | RFC 6052 2.2 |
 * | 6to4                     | 2002::/16             | bytes 2-5                                           | RFC 3056 2           |
 * | Teredo                   | 2001::/32             | the server, bytes 4-7, and the client, bytes 12-15 with every bit inverted; both classed | RFC 4380 4 |
 * | ISATAP identifier        | any, bytes 8-11 00 00 5e fe or 02 00 5e fe | bytes 12-15 (added to the prefix's own) | RFC 5214 6.1 |
 *
 * Byte 8 of a NAT64 form below /96 is RFC 6052's "u" octet; it is ignored,
 * each length decoded whatever it holds, since a translator need not check
 * it.
 */
typedef enum CRNET_ADDRESS_CLASS {
	/** 127.0.0.0/8 (RFC 1122 3.2.1.3), ::1/128 (RFC 4291 2.5.3); and
	 * 0.0.0.0/32 and ::/128, which a connection on Linux and Apple takes to the
	 * local machine (they are UNSPECIFIED as well). */
	CRNET_ADDRESS_CLASS_LOOPBACK     = 0x001,
	/** 10.0.0.0/8, 172.16.0.0/12, 192.168.0.0/16 (RFC 1918 3). IPv4 only. */
	CRNET_ADDRESS_CLASS_PRIVATE      = 0x002,
	/** 100.64.0.0/10, shared address space, a carrier's NAT (RFC 6598). */
	CRNET_ADDRESS_CLASS_SHARED       = 0x004,
	/** fc00::/7, unique local addresses (RFC 4193). */
	CRNET_ADDRESS_CLASS_UNIQUE_LOCAL = 0x008,
	/** 169.254.0.0/16 (RFC 3927), fe80::/10 (RFC 4291 2.5.6). */
	CRNET_ADDRESS_CLASS_LINK_LOCAL   = 0x010,
	/** fec0::/10, deprecated site-local (RFC 3879). */
	CRNET_ADDRESS_CLASS_SITE_LOCAL   = 0x020,
	/** 0.0.0.0/8, "this network" (RFC 1122 3.2.1.3, RFC 6890), all of it;
	 * ::/128 (RFC 4291 2.5.2). 0.0.0.0/32 and ::/128 are LOOPBACK too. */
	CRNET_ADDRESS_CLASS_UNSPECIFIED  = 0x040,
	/** 224.0.0.0/4 (RFC 5771), ff00::/8 (RFC 4291 2.7). */
	CRNET_ADDRESS_CLASS_MULTICAST    = 0x080,
	/** 255.255.255.255/32, limited broadcast (RFC 919 7, RFC 8190). */
	CRNET_ADDRESS_CLASS_BROADCAST    = 0x100,
	/** 240.0.0.0/4 but 255.255.255.255 (RFC 1112 4, RFC 6890). */
	CRNET_ADDRESS_CLASS_RESERVED     = 0x200,
	/** Every other block RFC 6890's registries mark "Globally Reachable:
	 * False": 192.0.0.0/24 (192.0.0.2 is a DS-Lite home gateway, RFC 6333),
	 * 192.0.2.0/24, 198.18.0.0/15 (handed out locally by tunnelling
	 * proxies), 198.51.100.0/24, 203.0.113.0/24, 2001:db8::/32, 3fff::/20,
	 * 2001:2::/48, 2001:10::/28, 2001:20::/28, 100::/64, 3ffe::/16; and IPv6
	 * outside 2000::/3 in no other class. The embedded forms above are
	 * classed by their inner addresses alone. */
	CRNET_ADDRESS_CLASS_NOT_GLOBAL   = 0x400,
	/** An address one of this machine's interfaces holds at the moment of
	 * the check, read from the system's interface table (getifaddrs,
	 * GetAdaptersAddresses) at most once per connection. */
	CRNET_ADDRESS_CLASS_THIS_MACHINE = 0x800,
	/** Inside the prefix of an address an interface holds, where the system
	 * gives its length, read as THIS_MACHINE is. Not a prefix off the link
	 * (the rest of a delegated /56), nor the public address of a NAT in
	 * front of the machine: no table holds those. */
	CRNET_ADDRESS_CLASS_ON_LINK      = 0x1000,
} CRNET_ADDRESS_CLASS;

/** [ADDED] Every CRNET_ADDRESS_CLASS bit this header defines, for
 * `refused`. It grows when a class is appended, in any minor, from 1.0 too
 * (crcore.h, "Version": the one kind of macro allowed to). A caller
 * compiled against an older header refuses only the classes it knew; a
 * newer header than the library is refused at the create. Since 0.7.0. */
#define CRNET_ADDRESS_CLASS_ALL 0x1FFFu

/**
 * @brief [ADDED] An IPv4 or IPv6 prefix: an address's first `length` bits.
 * Since 0.7.0.
 */
/* Frozen: an array element of crnet_address_policy_desc. It never changes; a new need gets a new type. */
typedef struct crnet_address_prefix {
	/** CRNET_ADDRESS_FAMILY_IPV4 or CRNET_ADDRESS_FAMILY_IPV6. */
	CRNET_ADDRESS_FAMILY family;
	/** In network byte order, as crnet_address::bytes; the bits past
	 * `length` are 0. */
	uint8_t bytes[16];
	/** 0 to 32 for IPv4, 0 to 128 for IPv6. */
	uint8_t length;
	/** Always 0. */
	uint8_t reserved[3];
} crnet_address_prefix;

/**
 * @brief [ADDED] The latest point at which a policy's check is accepted.
 * See crnet_address_policy_desc. Since 0.7.0. The values are its order,
 * earliest first: a new point is appended after BEFORE_END only.
 */
typedef enum CRNET_ADDRESS_CHECK {
	/** Never valid: a desc left zeroed has not chosen, and is refused. */
	CRNET_ADDRESS_CHECK_NONE           = 0,
	/** No connection is opened to a refused address, on any hop. Which
	 * points a build holds: crnet_instance_get_address_check(). */
	CRNET_ADDRESS_CHECK_BEFORE_CONNECT = 1,
	/** No byte of a request - its line, headers or body - reaches a refused
	 * address, on any hop. A TCP connection to it, and over TLS a handshake
	 * with its server name and any resumed session, may have been made; and
	 * whether it answers on its port may show in the result and its time.
	 * See crnet_instance_get_address_check(). */
	CRNET_ADDRESS_CHECK_BEFORE_REQUEST = 2,
	/** An HTTP transfer never ends in success when any of its hops'
	 * connections was to a refused address, and a WebSocket connect never
	 * succeeds. The request may have reached it, and the response's
	 * status, headers and body bytes may have been handed over before the
	 * call that would have reported the end returns
	 * CR_RESULT_NET_ADDRESS_REFUSED instead: the caller acts on nothing of
	 * the response until that call has returned success (holding every
	 * piece until then, within the sizes it accepts), and a transfer
	 * ended, aborted or destroyed before it has had no check. */
	CRNET_ADDRESS_CHECK_BEFORE_END     = 3,
} CRNET_ADDRESS_CHECK;

/**
 * @brief [ADDED] Which addresses an HTTP client's or a WebSocket's
 * connections may not be to. Chained onto crnet_http_client_desc or
 * crnet_websocket_connect_desc (`base.next`); left out, nothing is refused.
 * Since 0.7.0.
 *
 * For a caller fetching URLs it didn't write: the stack looks a URL's
 * name up itself, and a name can resolve to an address the caller doesn't
 * want reached at the moment it is looked up, or a server redirect there.
 * The check is made against the address the stack actually connects to, on
 * every connection and every hop, so a second lookup can't answer
 * differently from the one used. It refuses what it names, and no more: a
 * caller keeping URLs off this machine and its networks refuses
 * CRNET_ADDRESS_CLASS_ALL and names what it does allow in
 * `allowed_prefixes`, never by leaving classes out. What no class can name
 * (a network's global prefixes off the link, the public address of a NAT in
 * front of the machine) goes in `refused_prefixes`.
 *
 * Where the stack's earliest check is BEFORE_END (NSURLSession), the policy
 * keeps a response from being acted on, not a request from being sent: a
 * hop to a local address may raise the system's local network prompt, and
 * one the person denied is believed to fail as a connect failure (not
 * confirmed). A caller that must not
 * send there refuses numeric hosts itself and looks the name up first
 * (crnet_resolver, where CRNET_EXT_TCP is 1), refusing the URL if any
 * address would be refused; that narrows the window to a rebinding between
 * the two lookups, which the policy catches at the end.
 *
 * Rules, on every stack:
 * - `refused` has no bit that isn't a CRNET_ADDRESS_CLASS value, and it or
 *   `refused_prefix_count` is above 0; otherwise
 *   CR_RESULT_DESC_INVALID_PARAMETERS.
 * - Each prefix in `refused_prefixes`, `allowed_prefixes` and
 *   `nat64_prefixes` is a valid
 *   crnet_address_prefix (family, a length the family takes, bits past it
 *   and `reserved` 0); a NAT64 prefix is IPv6 of length 32, 40, 48, 56, 64
 *   or 96; an array is NULL exactly when its count is 0; otherwise CR_RESULT_DESC_INVALID_PARAMETERS. The arrays are copied: they only
 *   have to last until the call that takes the desc returns.
 * - `latest_check` is a CRNET_ADDRESS_CHECK other than NONE; otherwise
 *   CR_RESULT_DESC_INVALID_PARAMETERS. A stack that can't check by then
 *   refuses the policy with CR_RESULT_NET_UNSUPPORTED where it is handed
 *   over: WinHTTP BEFORE_CONNECT; NSURLSession BEFORE_CONNECT and
 *   BEFORE_REQUEST; and WinHTTP any, where it won't keep the object's
 *   connections to itself.
 * - The desc it is chained onto has `proxy.mode` CRNET_PROXY_NONE;
 *   otherwise CR_RESULT_DESC_INVALID_PARAMETERS. Through a proxy the stack
 *   connects to the proxy, which looks the server up itself, and the
 *   server's address is never seen.
 * - Under a policy the object shares no connection with any other object
 *   of the process.
 * - An address is refused when any bit of `refused` is in its classes (the
 *   inner address of a NAT64 prefix in `nat64_prefixes` included), or it is
 *   inside a prefix in `refused_prefixes` (an IPv4 prefix also matching
 *   IPv4 embedded in IPv6 as above); an address inside a prefix in
 *   `allowed_prefixes` is never refused by `refused`'s classes, while
 *   `refused_prefixes` still refuse it. A refusal is
 *   CR_RESULT_NET_ADDRESS_REFUSED from the call that was waiting when the
 *   stack connected or checked (as CR_RESULT_NET_TLS_FAILED is). Where the
 *   stack saw a refused address before a connection failed, any failure on
 *   it, TLS's included, is CR_RESULT_NET_ADDRESS_REFUSED; where it didn't,
 *   the failure is its own. A transfer never succeeds over one.
 * - A connection whose address the stack doesn't give, or gives through a
 *   proxy the object didn't ask for (a system relay), is
 *   CR_RESULT_NET_ADDRESS_UNVERIFIED: the policy can't be held for it.
 * - Either leaves only destroy. A refusal is Carrottus Net's own doing and
 *   records nothing (@ref crnet_error_detail "Error detail"); the result
 *   says which rule, and the object's `_get_address_refusal` says why.
 * - The policy holds for every transfer on the client: a redirect the
 *   caller follows itself on the same client is checked, and a new client
 *   for it takes the policy chained again. Under BEFORE_END a 3xx handed
 *   over is a response like any other: its Location is acted on only after
 *   recv has returned its end.
 *
 * A URL whose host is a numeric address is checked the same way, at the
 * connection. Where the network allows no direct connection, a policy's
 * transfers fail as connect failures or time-outs, which Carrottus Net
 * can't tell from a server that doesn't answer.
 *
 * The caller's still: which schemes and hosts it fetches, whether and where
 * it follows a redirect and what it sends on one, its deadlines, sizes and
 * rate limits, and what it tells the person for each result. The policy
 * refuses addresses at the connection and nothing else.
 */
typedef struct crnet_address_policy_desc {
	/** `type` is CR_STRUCT_TYPE_NET_ADDRESS_POLICY_DESC; `next` is NULL
	 * (nothing is chained onto this struct yet). Set by the caller. See
	 * CR_STRUCT_BASE. */
	CR_STRUCT_BASE base;
	/** Prefixes a connection's address may not be inside: the machine's
	 * own global addresses (as /32 and /128), its networks' global
	 * prefixes, anything else the caller won't have reached. From a
	 * crnet_interface_address (where CRNET_EXT_TCP is 1): its bytes with the bits past
	 * `prefix_length` cleared (a snapshot; THIS_MACHINE and ON_LINK are
	 * read at each check). */
	const crnet_address_prefix *refused_prefixes;
	/** Network-specific NAT64 prefixes (RFC 6052 2.2) whose embedded IPv4
	 * address is decoded and classed, as the well-known one is: the
	 * network's, found by looking up `ipv4only.arpa` (IPv6) through
	 * crnet_resolver and locating 192.0.0.170 or .171 at each RFC 6052
	 * length (RFC 7050 3); a snapshot. Until a caller has them, numeric
	 * IPv4 hosts are its own to refuse before the fetch, and a name behind
	 * such a prefix is reached unclassed. Where CRNET_EXT_TCP is 0 (watchOS)
	 * there is no resolver to find them, and a policy there doesn't cover
	 * such a network. */
	const crnet_address_prefix *nat64_prefixes;
	/** Prefixes `refused`'s classes never refuse: a local service the
	 * person chose to reach. */
	const crnet_address_prefix *allowed_prefixes;
	/** The CRNET_ADDRESS_CLASS bits a connection's address may not have. */
	uint32_t refused;
	/** The latest point the check is accepted at. See CRNET_ADDRESS_CHECK. */
	CRNET_ADDRESS_CHECK latest_check;
	/** How many `refused_prefixes` holds. */
	uint32_t refused_prefix_count;
	/** How many `nat64_prefixes` holds. */
	uint32_t nat64_prefix_count;
	/** How many `allowed_prefixes` holds. */
	uint32_t allowed_prefix_count;
} crnet_address_policy_desc;

/**
 * @brief [ADDED] The earliest CRNET_ADDRESS_CHECK this build's HTTP client
 * and WebSocket hold on this machine, CRNET_ADDRESS_CHECK_NONE where they
 * hold no policy (and for the WebSocket where CRNET_EXT_WEBSOCKET is 0 or
 * the stack has none, as libcurl before 8.11).
 * Asks the stack where it must (WinHTTP: whether a session keeps its
 * connections to itself); never blocks on the network. Since 0.7.0.
 *
 * @param[in]  instance      The instance.
 * @param[out] out_http      Receives the HTTP client's.
 * @param[out] out_websocket Receives the WebSocket's.
 *
 * @retval CR_SUCCESS Both were written.
 * The failures, in the order they are checked; neither output is written
 * on one:
 * @retval CR_RESULT_NET_INVALID_INSTANCE `instance` is NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER An output is NULL.
 */
CR_RESULT crnet_instance_get_address_check(
    crnet_instance instance,
    CRNET_ADDRESS_CHECK *out_http,
    CRNET_ADDRESS_CHECK *out_websocket);

/** @brief [ADDED] Why a policy refused, or couldn't hold. Since 0.7.0. */
typedef enum CRNET_ADDRESS_REFUSAL {
	CRNET_ADDRESS_REFUSAL_NONE                 = 0, /**< The object wasn't refused. */
	CRNET_ADDRESS_REFUSAL_CLASS                = 1, /**< A class of `refused`. */
	CRNET_ADDRESS_REFUSAL_PREFIX               = 2, /**< A prefix of `refused_prefixes`. */
	CRNET_ADDRESS_REFUSAL_THROUGH_SYSTEM_PROXY = 3, /**< UNVERIFIED: a proxy or relay the object didn't ask for. */
	CRNET_ADDRESS_REFUSAL_NO_ADDRESS           = 4, /**< UNVERIFIED: the stack gave no address, one that isn't one, or a multipath one. */
	CRNET_ADDRESS_REFUSAL_FROM_CACHE           = 5, /**< UNVERIFIED: a hop answered from a cache. */
	CRNET_ADDRESS_REFUSAL_HOP_UNCHECKED        = 6, /**< UNVERIFIED: a hop the stack reported no connection for. */
} CRNET_ADDRESS_REFUSAL;

/** @brief [ADDED] What a policy found. Since 0.7.0. */
typedef struct crnet_address_refusal {
	/** `type` is CR_STRUCT_TYPE_NET_ADDRESS_REFUSAL, set by the caller;
	 * `next` is NULL. See CR_STRUCT_BASE_OUT. */
	CR_STRUCT_BASE_OUT base;
	/** Why. */
	CRNET_ADDRESS_REFUSAL reason;
	/** Every CRNET_ADDRESS_CLASS bit the address has, 0 without one. */
	uint32_t classes;
	/** The matching index of `refused_prefixes`, or UINT32_MAX. */
	uint32_t prefix_index;
	/** The address, where the stack gave one; else family ANY, zeroed. */
	crnet_address address;
} crnet_address_refusal;

/* [CHANGED] crnet_http_client_desc::base's comment: "`type` is
 * CR_STRUCT_TYPE_NET_HTTP_CLIENT_DESC; `next` is NULL or a
 * crnet_address_policy_desc. Set by the caller. See CR_STRUCT_BASE."
 * The layout is unchanged.
 *
 * [CHANGED] crnet_http_client_create()'s results, in this order:
 *   CR_RESULT_NULL_OUTPUT_PARAMETER, CR_RESULT_NET_INVALID_INSTANCE,
 *   CR_RESULT_NULL_DESC, CR_RESULT_STRUCT_WRONG_TYPE (`desc->base.type`),
 *   CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN (a chained struct whose type isn't
 *   CR_STRUCT_TYPE_NET_ADDRESS_POLICY_DESC, a zero type included),
 *   CR_RESULT_STRUCT_DUPLICATE_IN_CHAIN (two policies), then `desc->tls`
 *   and `desc->proxy` as today, then the policy's rules
 *   (CR_RESULT_DESC_INVALID_PARAMETERS, its proxy rule last), then
 *   CR_RESULT_OUT_OF_MEMORY, then CR_RESULT_NET_UNSUPPORTED: the policy's
 *   `latest_check` before today's TLS and lookup cases. The chain is walked
 *   by cr_struct_check_chain (src/crstructbase.h) in the front end,
 *   src/net/crnethttp.c, once for every stack; the stack's earliest check
 *   point is a constant each backend gives the front end (Inside).
 *
 * [CHANGED] crnet_websocket_connect_desc::base's comment the same, and
 * crnet_websocket_connect()'s results the same additions in the same
 * places; and
 *   @retval CR_RESULT_NET_ADDRESS_REFUSED, CR_RESULT_NET_ADDRESS_UNVERIFIED
 *           A connection the stack made for the opening, on any hop, was to
 *           a refused address, or to one it didn't say. `out_http_status`
 *           is 0.
 * from crnet_websocket_connect() and crnet_websocket_connect_continue().
 *
 * [CHANGED] The results of crnet_http_transfer_start(),
 * crnet_http_transfer_send(), crnet_http_transfer_receive_response() and
 * crnet_http_transfer_recv() gain
 *   @retval CR_RESULT_NET_ADDRESS_REFUSED, CR_RESULT_NET_ADDRESS_UNVERIFIED
 *           The client's policy refused the address of a connection the
 *           stack made for this transfer, on any hop, or the stack didn't
 *           say it. Under BEFORE_END, recv returns it in place of the
 *           body's end (and receive_response may return it first, where the
 *           stack had ended the transfer by then).
 * and crnet.h's table of network failures under "HTTP and WebSocket"
 * ("Results") gains two rows:
 *   | CR_RESULT_NET_ADDRESS_REFUSED   | the object's address policy refused the address connected to |
 *   | CR_RESULT_NET_ADDRESS_UNVERIFIED | the stack didn't say the address, so the policy couldn't be held |
 *
 * [CHANGED] crnet_http_transfer_desc::follow_redirects and
 * crnet_websocket_connect_desc::follow_redirects gain: "A redirect is
 * followed to http:// and https:// only (ws:// and wss:// for a
 * WebSocket, where the stack follows one); one to another scheme is
 * CR_RESULT_NET_UNSUPPORTED on every stack." (NSURLSession refuses it in
 * willPerformHTTPRedirection, WinHTTP at REDIRECT; libcurl's default also follows ftp://; the
 * backend sets CURLOPT_REDIR_PROTOCOLS_STR on every client.) And
 * crnet_websocket_connect_desc::follow_redirects' "connected to wherever
 * that led, and Carrottus Net doesn't say where" becomes "connected to
 * wherever that led (crnet_websocket_get_peer_address() says where once
 * connect has succeeded)".
 *
 * [CHANGED] crnet.h's order-of-use paragraph under "HTTP": "(other than
 * abort, get_error, get_peer_address, get_address_refusal and destroy)"; the same for the
 * WebSocket's calls.
 *
 * [CHANGED] crnet.h's "Host names" paragraph gains: "A caller that must not
 * reach some addresses through a name chains a crnet_address_policy_desc:
 * the stack still looks the name up, and the address it connects to is
 * checked."
 */

/* ===========================================================================
 * crnet.h: the peer address
 * ======================================================================== */

/**
 * @brief [ADDED] Reads the address and port the transfer's most recent
 * connection was to: the server's, the last hop's after a redirect. Since
 * 0.7.0.
 *
 * For a log, and for a check after the fact. An after-the-fact check can't
 * unsend a request: by the time the address can be read, the request may
 * have reached it. A caller that needs the address refused before that
 * chains a crnet_address_policy_desc onto the client instead.
 *
 * The far end of the stack's connection, its port in `port`, and for an
 * IPv6 link-local address its interface in `scope_id` where the stack
 * gives it (0 where it doesn't). Through a proxy it is the proxy's. After
 * CR_RESULT_NET_ADDRESS_REFUSED it is the refused address; after
 * CR_RESULT_NET_ADDRESS_UNVERIFIED the hop's where the stack gave one (a
 * relay's), else NOT_AVAILABLE. Which hop isn't said: a caller that logs
 * every hop follows redirects itself.
 *
 * It can be read at the latest once recv has returned the body's end, or a
 * call has failed after a connection was made; a stack may give it earlier.
 * Until then, and when no connection was made,
 * CR_RESULT_NET_ADDRESS_NOT_AVAILABLE.
 *
 * May be called at any point of the transfer's order of use, after a
 * failure too, under the same calling rule as its other calls.
 *
 * @param[in]  transfer    The transfer.
 * @param[out] out_address Receives the address and port. Zeroed on every
 *                         failure after its own check.
 *
 * @retval CR_SUCCESS `out_address` was written.
 * The failures, in the order they are checked:
 * @retval CR_RESULT_NET_INVALID_HTTP_TRANSFER `transfer` is NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_address` is NULL.
 * @retval CR_RESULT_NET_ADDRESS_NOT_AVAILABLE The stack hasn't said yet, or
 *         no connection was made.
 */
CR_RESULT crnet_http_transfer_get_peer_address(
    crnet_http_transfer transfer,
    crnet_address *out_address);

/**
 * @brief [ADDED] Reads why the client's policy failed the transfer, for
 * what the caller tells the person. Since 0.7.0.
 *
 * @param[in]  transfer    The transfer.
 * @param[out] out_refusal Receives it. Its fields after `base` zeroed on
 *                         every failure after the struct checks.
 *
 * @retval CR_SUCCESS `out_refusal` was written.
 * The failures, in the order they are checked:
 * @retval CR_RESULT_NET_INVALID_HTTP_TRANSFER `transfer` is NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_refusal` is NULL.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `out_refusal->base.type` is not
 *         CR_STRUCT_TYPE_NET_ADDRESS_REFUSAL.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN `out_refusal->base.next` is not
 *         NULL.
 * @retval CR_RESULT_NET_ADDRESS_NOT_AVAILABLE The transfer hasn't failed
 *         with CR_RESULT_NET_ADDRESS_REFUSED or _UNVERIFIED.
 */
CR_RESULT crnet_http_transfer_get_address_refusal(
    crnet_http_transfer transfer,
    crnet_address_refusal *out_refusal);

#if CRNET_EXT_WEBSOCKET

/**
 * @brief [ADDED] Reads the address and port the WebSocket's connection is,
 * or was, to: the last hop's after a followed redirect. Since 0.7.0.
 *
 * As crnet_http_transfer_get_peer_address(), readable at the latest once
 * connect has succeeded, or failed after a connection was made.
 *
 * @param[in]  socket      The socket.
 * @param[out] out_address Receives the address and port. Zeroed on every
 *                         failure after its own check.
 *
 * @retval CR_SUCCESS `out_address` was written.
 * The failures, in the order they are checked:
 * @retval CR_RESULT_NET_INVALID_WEBSOCKET `socket` is NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_address` is NULL.
 * @retval CR_RESULT_NET_ADDRESS_NOT_AVAILABLE The stack hasn't said yet, or
 *         no connection was made.
 */
CR_RESULT crnet_websocket_get_peer_address(
    crnet_websocket socket,
    crnet_address *out_address);

/**
 * @brief [ADDED] Reads why the policy failed the opening, for what the
 * caller tells the person. Since 0.7.0.
 *
 * @param[in]  socket      The socket.
 * @param[out] out_refusal As crnet_http_transfer_get_address_refusal()'s.
 *
 * @retval CR_SUCCESS `out_refusal` was written.
 * The failures, in the order they are checked:
 * @retval CR_RESULT_NET_INVALID_WEBSOCKET `socket` is NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_refusal` is NULL.
 * @retval CR_RESULT_STRUCT_WRONG_TYPE `out_refusal->base.type` is not
 *         CR_STRUCT_TYPE_NET_ADDRESS_REFUSAL.
 * @retval CR_RESULT_STRUCT_UNKNOWN_IN_CHAIN `out_refusal->base.next` is not
 *         NULL.
 * @retval CR_RESULT_NET_ADDRESS_NOT_AVAILABLE The opening hasn't failed with
 *         CR_RESULT_NET_ADDRESS_REFUSED or _UNVERIFIED.
 */
CR_RESULT crnet_websocket_get_address_refusal(
    crnet_websocket socket,
    crnet_address_refusal *out_refusal);

#endif /* CRNET_EXT_WEBSOCKET */

/*
 * ---------------------------------------------------------------------------
 * Inside (src/, not public)
 * ---------------------------------------------------------------------------
 *
 * - src/net/crnetaddressclass.c: crnet___address_classes() and
 *   crnet___address_refused(), a table of (family, prefix bytes, prefix
 *   length, class) and the embedded forms' decoders. No platform call. Every
 *   backend calls crnet___address_refused(const
 *   struct crnet_address_policy *, const crnet_address *), on the object's
 *   copy of the policy (its two words and its two prefix arrays, copied
 *   through the object's allocator at the create or connect).
 * - src/net/crnetshared.h: `crnet_http_backend_address_check` and
 *   `crnet_websocket_backend_address_check`, the earliest CRNET_ADDRESS_CHECK
 *   each backend holds (libcurl BEFORE_CONNECT; WinHTTP BEFORE_REQUEST;
 *   NSURLSession BEFORE_END; NSURLSession's WebSocket NONE if W2 fails),
 *   read by the front end's check; and a peer-address record on the
 *   transfer and the socket (a crnet_address and a bool), written by the
 *   backend under the object's lock where its callbacks run on the stack's
 *   threads (WinHTTP, NSURLSession), and read by the getter under it.
 * - libcurl: OPENSOCKETFUNCTION (CURLSOCKTYPE_IPCXN; the sockaddr made a
 *   crnet_address through crnet_address_from_sockaddr(), its scope kept),
 *   then PREREQFUNCTION (primary IP and port parsed, the scope taken from
 *   the opensocket record of the same bytes and port, kept on the client:
 *   the multi handle's connections outlive a transfer), the refusal flag
 *   turning CURLE_COULDNT_CONNECT or CURLE_ABORTED_BY_CALLBACK into
 *   CR_RESULT_NET_ADDRESS_REFUSED. The WebSocket's CONNECT_ONLY opening
 *   goes through the same opensocket and PREREQFUNCTION calls (the latter
 *   before the upgrade request), so K2 is read as for HTTP. A WebSocket's
 *   redirect is never followed on libcurl (crnet.h's known problem).
 * - WinHTTP: WINHTTP_CALLBACK_FLAG_SEND_REQUEST is already registered; the
 *   SENDING_REQUEST case reads WINHTTP_OPTION_CONNECTION_INFO and closes
 *   the request on a refusal, noting it, so that the waiting call's
 *   ERROR_WINHTTP_OPERATION_CANCELLED becomes CR_RESULT_NET_ADDRESS_REFUSED
 *   and not CR_RESULT_NET_ABORTED (which stays the caller's abort's).
 *   Under a policy WINHTTP_CALLBACK_FLAG_CONNECT_TO_SERVER and
 *   WINHTTP_CALLBACK_FLAG_REDIRECT are registered too: the first for the
 *   CONNECTING_TO_SERVER address (a connect failure after a refused one
 *   is a refusal), the second for the per-hop flag; and the session is
 *   made with WINHTTP_OPTION_DISABLE_GLOBAL_POOLING set (the client's own
 *   session, and the WebSocket's).
 * - NSURLSession: URLSession:task:didFinishCollectingMetrics: on the
 *   delegate records every transaction's remoteAddress (parsed with
 *   inet_pton after any "%zone" is cut; the zone by if_nametoindex) and
 *   remotePort, isProxyConnection and resourceFetchType, and counts the
 *   redirects willPerformHTTPRedirection let through; the transfer's end
 *   (recv's 0 bytes) waits, inside the call's own time limit, for both the
 *   metrics and didCompleteWithError (W3), and a WebSocket's connect for
 *   both the metrics and didOpenWithProtocol on CrNetWebSocketState's
 *   condition, a refusal cancelling the task (W2).
 *   With no policy nothing waits: the metrics are only recorded for K2.
 * - Every record an end or a connect waits on under a policy (the metrics,
 *   the completion, a refusal's close) calls crnet_wait_set_notify under
 *   the state's lock, so a caller driving the object through a wait set
 *   with CRNET_NO_WAIT is woken when the outcome is due.
 * - THIS_MACHINE and ON_LINK: the interface table read through the
 *   listing's internal readers (crnetifaddrs.c, compiled on watchOS though
 *   the public listing isn't; crnetwinifaces.c) at most once per connection, only when the policy names
 *   either class.
 * - Test seams, Debug only, in no public header, declared in the test
 *   (the form of crgpumetal___testing_fail_next_commit):
 *   crnet_urlsession___testing_edit_metrics(object, edits), applied to the
 *   parsed records in didFinishCollectingMetrics (DROP_ALL, NIL_ADDRESS_LAST,
 *   PROXY_LAST, CACHE_LAST, MULTIPATH_LAST, DROP_LAST_TRANSACTION,
 *   REDIRECT_COUNT_PLUS_ONE, HOLD_COMPLETION);
 *   crnet_winhttp___testing_skip_next_check(client) and a count of the
 *   SENDING_REQUEST checks; crnet_curl___testing_opensocket_purpose(client,
 *   purpose) and _primary_ip(client, text), what the next callback is
 *   handed.
 * - A refusal or an UNVERIFIED is Carrottus Net's own doing and records
 *   nothing in the object's crnet_error (crnet.h, "Error detail"): the
 *   result says which rule, and the address is the object's peer address.
 * - Where each stack can give the peer address (the getters state the one
 *   rule, at the latest at the end): libcurl at the connection, before the
 *   request; WinHTTP at
 *   SENDING_REQUEST (W1; otherwise the response's headers); NSURLSession at
 *   the task's end for HTTP, after the last body byte, and before the
 *   opening's success for a WebSocket (W2).
 *
 * ---------------------------------------------------------------------------
 * ABI and version
 * ---------------------------------------------------------------------------
 *
 * No break in abi.txt: every line below is new, none removed or changed
 * (crnet_address, its two fn lines and the HTTP and WebSocket descs as
 * they are). One behaviour break, for the commit: a transfer's redirect to
 * a scheme other than http:// and https:// is no longer followed on any
 * stack and fails CR_RESULT_NET_UNSUPPORTED (libcurl followed ftp:// and
 * ftps://). New lines, all three targets:
 *  const CR_RESULT_NET_ADDRESS_REFUSED = 3050, _NOT_AVAILABLE = 3051,
 *        _UNVERIFIED = 3052 (cr_result_str() names each)
 *  const CR_STRUCT_TYPE_NET_ADDRESS_POLICY_DESC = 3017 (3016 is the wait
 *        set draft's), _ADDRESS_REFUSAL = 3018
 *  const CRNET_ADDRESS_CHECK_* 0..3; CRNET_ADDRESS_CLASS_* 1, 2, 4 ... 4096
 *        (13); CRNET_ADDRESS_REFUSAL_* 0..6
 *  macro CRNET_ADDRESS_CLASS_ALL 0x1FFFu
 *  typedef and enum lines for CRNET_ADDRESS_CHECK, _CLASS, _REFUSAL;
 *        typedef and struct lines for crnet_address_policy_desc,
 *        crnet_address_prefix, crnet_address_refusal
 *  struct crnet_address_policy_desc size=64 align=8: base 0,
 *        refused_prefixes 16, nat64_prefixes 24, allowed_prefixes 32,
 *        refused 40, latest_check 44, refused_prefix_count 48,
 *        nat64_prefix_count 52, allowed_prefix_count 56
 *  struct crnet_address_prefix size=24 align=4: family 0, bytes 4,
 *        length 20, reserved 21
 *  struct crnet_address_refusal size=56 align=8: base 0, reason 16,
 *        classes 20, prefix_index 24, address 28
 *  fn crnet_instance_get_address_check CR_RESULT (crnet_instance, CRNET_ADDRESS_CHECK *, CRNET_ADDRESS_CHECK *)
 *  fn crnet_http_transfer_get_peer_address CR_RESULT (crnet_http_transfer, crnet_address *)
 *  fn crnet_http_transfer_get_address_refusal CR_RESULT (crnet_http_transfer, crnet_address_refusal *)
 *  fn crnet_websocket_get_peer_address CR_RESULT (crnet_websocket, crnet_address *)
 *  fn crnet_websocket_get_address_refusal CR_RESULT (crnet_websocket, crnet_address_refusal *)
 * On watchOS (arm64_32, not read by abi.txt) the "Addresses" group appears,
 * crnet_address_policy_desc is 40 bytes, align 4 (pointers at 8, 12, 16;
 * refused 20, latest_check 24, counts 28, 32, 36), and
 * crnet_address_refusal 48 (reason 8, classes 12, prefix_index 16,
 * address 20). The misuse generator
 * is rerun (T10). What 1.0 freezes: every layout and signature above, and
 * every value; CRNET_ADDRESS_CLASS, CRNET_ADDRESS_CHECK and
 * CRNET_ADDRESS_REFUSAL only grow by appending (CRNET_ADDRESS_CLASS_ALL
 * with them); CRNET_ADDRESS_CHECK's values are its order, so a point
 * between two would be a new enum.
 *
 * ---------------------------------------------------------------------------
 * Tests
 * ---------------------------------------------------------------------------
 *
 * IP literals and `localhost` only, against tests/run_crnet_test.sh's local
 * server; times are recorded, never asserted. Each says how it is seen
 * failing. crnet_test's new part `address_policy` prints the stack it
 * expects and the number of cases it ran; main returns 2 when no check ran
 * or a part named isn't in this build. A case needing ::1 or a seam fails
 * by name or prints NOT RUN, never passes.
 *
 * The server (tests/crnet_test_server.py) gains: an HTTP and a ws listener
 * on ::1 at the same ports as on 127.0.0.1 (rebound until both take them);
 * per-listener counts in /stat (accepts_v4, accepts_v6, requests_v4,
 * requests_v6, ws_accepts_*, ws_upgrades_*; /stat's own connection
 * subtracted as today); and /redirect-to?u=<url>, a 302 to `u`, on HTTP and
 * ws. Binding ::1 failing is a failure by name.
 *
 * Each stack's refusal is observed at its earliest check, whatever
 * latest_check asks: libcurl the target listener's accepts and requests
 * +0; WinHTTP its requests +0; NSURLSession its requests +1 and the refusal
 * in place of the end, every status, header and body piece before it
 * recorded. Every refusal also asserts the object's crnet_error unchanged
 * (a refusal records nothing) and K2 the refused address.
 *
 * T1. crnet_address_class_test, an internal target (a ctest, no network).
 *     Each row an address string and its expected bits written by hand as
 *     CRNET_ADDRESS_CLASS names, never computed from
 *     src/net/crnetaddressclass.c's table: every prefix's first and last
 *     address and the address just outside each end, the IPv4 classes'
 *     (0/8, 10/8, 100.64/10, 127/8, 169.254/16, 172.16/12, 192.168/16,
 *     224/4, 240/4, 255.255.255.255) and NOT_GLOBAL's (192.0.0/24,
 *     192.0.2/24, 198.18/15, 198.51.100/24, 203.0.113/24); IPv6 ::, ::1,
 *     ::2, 2000::/3's bounds (1fff:ffff:..., 2000::, 3fff::/20's,
 *     4000::), fbff:..., fc00::, fdff:..., fe00::, fe7f:..., fe80::,
 *     febf:..., fec0::, feff:..., ff00::, ffff:... (MULTICAST alone),
 *     2001::/23's blocks, 2001:db7:ffff:... / 2001:db8:: /
 *     2001:db8:ffff:... / 2001:db9:: (Teredo either side). The embedded
 *     forms are built by the test's own encoder (RFC 6052, 3056, 4380, 5214
 *     layouts) from each IPv4 row and asserted equal to its bits; the
 *     local-use NAT64's union (a /96 inner global, a /48 inner 127.x:
 *     LOOPBACK; all four global: 0) and u octets of 0 and 1; ISATAP under
 *     fe80:: (LINK_LOCAL|LOOPBACK) and its near-miss 00 00 5e ff;
 *     2002:7f00:1:: and 2001:0:7f00:1:: LOOPBACK; ::fffe:7f00:1,
 *     ::1:ffff:7f00:1, ::ffff:1:7f00:1, 0:0:0:1::ffff:7f00:1,
 *     64:ff9b::1:7f00:1 and 64:ff9b:2::7f00:1 NOT_GLOBAL; port and scope_id
 *     varied, the same answer. crnet___address_refused(): refused
 *     prefixes of each family, length 0 included, an IPv4 prefix matching
 *     each embedded form; a caller's NAT64 prefix at each length, u octet 1;
 *     an allowed 10.20.0.5/32 under PRIVATE (accepted), ::1 under LOOPBACK
 *     with 10/8 allowed (refused), an allowed prefix inside a refused one
 *     (refused); THIS_MACHINE and ON_LINK against a fake table (a seam).
 *     tests/fuzz/crnet_fuzz_address_class compares the classifier over 16
 *     random bytes with a second, plainer implementation (one if per
 *     prefix), with its replay ctest. Seen failing: a row's bits differ,
 *     printed with the address and both values.
 * T2. Off by default: a client with no policy fetches
 *     http://127.0.0.1:<port>/ and http://localhost:<port>/ to their end.
 *     Seen failing: any refusal.
 * T3. Desc checks, on crnet_http_client_desc and again on
 *     crnet_websocket_connect_desc: refused 0 with no prefix; an unknown
 *     bit (1u << 31); latest_check 0 and 4; a prefix with a bad family, a
 *     length past its family's, a bit set past its length, `reserved` set;
 *     a NAT64 prefix of length 44 or of IPv4; an array NULL with a count
 *     and one with a count of 0; a policy whose base.type is 0
 *     (UNKNOWN_IN_CHAIN) or whose base.next is set (UNKNOWN_IN_CHAIN); proxy
 *     SYSTEM, EXPLICIT and a zeroed proxy desc with a policy; two policies
 *     (DUPLICATE_IN_CHAIN); a policy chained onto crnet_http_transfer_desc
 *     (UNKNOWN_IN_CHAIN); each stack's UNSUPPORTED (libcurl takes 1-3;
 *     WinHTTP 2-3, 1 until W1; NSURLSession 3). Two wrong at once give the
 *     first in the listed order (a bad policy and a bad tls desc; proxy
 *     SYSTEM and an unsupported latest_check). A refusal struct of type 0
 *     (WRONG_TYPE) or with `next` set (UNKNOWN_IN_CHAIN). The getters' every result in
 *     order, the output poisoned and asserted zeroed on a failure after
 *     their own check. The prefix arrays overwritten with
 *     0xff after create, T4 still refused by the original; crtest_allocator
 *     balanced after destroy. Nothing sent (requests unchanged).
 * T4. Loopback refused: policy {LOOPBACK} at each check point the stack
 *     takes, GET of http://127.0.0.1:<port>/, http://[::1]:<port>/,
 *     http://localhost:<port>/, and on Linux http://0.0.0.0:<port>/ and
 *     http://[::]:<port>/ (on Apple those two fail as a bad URL, accepts
 *     +0, or, in the iOS simulator, a BEFORE_END refusal, card S106):
 *     CR_RESULT_NET_ADDRESS_REFUSED, observed as above. The same with
 *     refused prefixes 127.0.0.0/8 and ::1/128. A closed port at 127.0.0.1
 *     under {LOOPBACK}: libcurl and WinHTTP ADDRESS_REFUSED (seen failing:
 *     the connect failure, the port oracle open), NSURLSession its connect
 *     failure; under refused_prefixes {::1/128}: the ordinary connect
 *     failure on every stack, and K2 CR_RESULT_NET_ADDRESS_NOT_AVAILABLE.
 * T5. Hops, loopback only. Refused: refused_prefixes {::1/128}, GET with
 *     follow_redirects of http://127.0.0.1:<p>/redirect-to?u=http://[::1]:<p>/hello,
 *     and the reverse ({127.0.0.0/8}): ADDRESS_REFUSED, the first
 *     listener's requests +1, the second's as above, K2 the refused
 *     address. Passing, all CR_SUCCESS (seen failing: any refusal): two
 *     transfers on one client to 127.0.0.1 (the second reusing the
 *     connection, K2 on both); /redirect (same host) followed; /redirect
 *     with follow_redirects false (the 302 handed over, redirectCount 0);
 *     127.0.0.1 to [::1] under {127.0.0.2/32}, K2 the last hop's. A
 *     redirect to ftp://127.0.0.1:<p>/ with follow_redirects:
 *     CR_RESULT_NET_UNSUPPORTED on every stack. A policy-less client's
 *     keep-alive transfer to 127.0.0.1, then a {LOOPBACK} client's to the
 *     same listener: ADDRESS_REFUSED (seen failing: a pooled connection
 *     reused).
 * T6. The proxy outcome: T3's proxy cases; and on libcurl no_proxy and
 *     NO_PROXY unset, http_proxy, https_proxy, HTTPS_PROXY and ALL_PROXY
 *     set to the server's counting proxy, restored after. Control: a
 *     policy-less SYSTEM client's GET raises proxy_requests (else the case
 *     fails, the environment unread). Then CRNET_PROXY_NONE with
 *     refused_prefixes {::1/128} on http://127.0.0.1 and https://localhost
 *     (the test's root): CR_SUCCESS; {LOOPBACK}: ADDRESS_REFUSED;
 *     proxy_requests +0 in all. (Windows: a policy needs pooling off.)
 * T7. K2's timing: on a policy-less client, the getter after create,
 *     start, receive_response, the first body piece and the end; asserted
 *     NOT_AVAILABLE after create, the stack's table point and every later
 *     one CR_SUCCESS with 127.0.0.1 and the server's port; earlier
 *     availability recorded, not asserted. On Apple a listener on
 *     fe80::1%lo0 fetched, K2's scope_id if_nametoindex("lo0"). On WinHTTP
 *     and NSURLSession, whose callbacks write the record on the stack's
 *     threads, the getter is called between the caller's own calls while a
 *     step begun with CRNET_NO_WAIT goes on; run under -tsan.
 * T8. WebSocket, against the counted ws listeners: T4, T5 (ws
 *     /redirect-to, follow_redirects; libcurl: the 3xx is the connect's
 *     failure, as today) and T7 for crnet_websocket_connect().
 *     Refusals ADDRESS_REFUSED, out_http_status 0; libcurl ws_accepts +0,
 *     WinHTTP ws_upgrades +0, NSURLSession ws_upgrades +1 and the server
 *     sees the close, no message delivered. K2 CR_SUCCESS once connect has
 *     succeeded, every stack.
 * T9. libcurl: a resolver on 'localhost' must give ::1 and 127.0.0.1, else
 *     the case fails by name. {::1/128} with both listeners: CR_SUCCESS, K2
 *     127.0.0.1, accepts_v6 +0; {::1/128} with the IPv4 port closed:
 *     ADDRESS_REFUSED; {LOOPBACK}: ADDRESS_REFUSED, accepts +0 on both. The
 *     opensocket calls counted, recorded.
 * T10. cr_misuse_tests: the five new calls with zeroes and, in Debug,
 *     with a destroyed handle (factories in make_misuse_tests.py, with
 *     `'crnet_websocket_': ('CRNET_EXT_WEBSOCKET', 'crnet.h')` in GUARDED).
 * T11. Seams (Inside), Debug, an allowed address: each NSURLSession edit
 *     CR_RESULT_NET_ADDRESS_UNVERIFIED, but a refused address
 *     CR_RESULT_NET_ADDRESS_REFUSED (DROP_ALL: the end UNVERIFIED once
 *     didCompleteWithError has come, never success; on a policy-less client
 *     it succeeds, nothing waiting); DROP_ALL with HOLD_COMPLETION, the
 *     end's call under a 50 ms limit CR_RESULT_NET_TIMED_OUT, the object
 *     still usable; WinHTTP's skip on /redirect-to
 *     UNVERIFIED; libcurl purpose CURLSOCKTYPE_ACCEPT and primary IP "x"
 *     UNVERIFIED; each with its CRNET_ADDRESS_REFUSAL from the getter.
 *     Release prints each NOT RUN by name.
 * T12. Each refusal of T4, T5 and T8 also asserts get_address_refusal's
 *     reason, classes and address; a successful transfer's is
 *     NOT_AVAILABLE. T4, T5 and T8 run once more driven only through a
 *     wait set with CRNET_NO_WAIT (seen failing: a wait that runs out with
 *     the outcome due). https://127.0.0.1 with the localhost certificate
 *     under {LOOPBACK}: ADDRESS_REFUSED, not TLS_FAILED, on libcurl and
 *     WinHTTP. crnet_instance_get_address_check(): libcurl 1, WinHTTP 2
 *     (1 once W1 holds), NSURLSession 3, each matching what T3's creates
 *     take; a policy of THIS_MACHINE alone refuses the server on the
 *     machine's first non-loopback address from crnet_interface_enumerate()
 *     (seen failing: a connect failure, not ADDRESS_REFUSED); ON_LINK alone,
 *     the same: ADDRESS_REFUSED.
 *
 * Owed, by platform. "iOS" is crnet_test in the iOS simulator (a device
 * runs no bare executable). W1 (Windows) is decided by T4, T5, T8 and
 * T11 there, and: /hello-then-drop (a keep-alive answer, then the socket
 * closed) with a second transfer, the Debug count of SENDING_REQUEST
 * checks (a seam getter) equal to requests_v4; accepts_v4 +0
 * after a close inside CONNECTING_TO_SERVER; CONNECTION_INFO naming each
 * hop's own connection (T5). W2 (Apple: a WebSocket task's metrics before
 * didOpenWithProtocol, in the simulator and with a followed redirect; seen
 * on macOS 27 without one; if not, NSURLSession refuses a WebSocket
 * policy): T5 and T8 in the simulator. W3 (Apple: seen on macOS 27 -
 * metrics before didCompleteWithError, a transaction per hop,
 * redirectCount, the "fe80::1%lo0" form): T5 and T7 in the simulator. W4
 * (watchOS, a build first: none has been made): T2, T4, T7 and T12's
 * THIS_MACHINE case in the watchOS simulator. Not settled by a simulator,
 * owed on a device through a caller's app, none a gate: a Relay-on http://
 * fetch (UNVERIFIED); an IPv6-only NAT64 network (macOS Internet Sharing's
 * NAT64 network) with a 10.x literal and a name, the remoteAddress
 * recorded; a denied Local Network prompt, its error and metrics; a
 * watch's fetch relayed through its iPhone.
 *
 * ---------------------------------------------------------------------------
 * Each stack: what was read
 * ---------------------------------------------------------------------------
 *
 * - libcurl: the man pages of libcurl 8.7.1 (CURLOPT_OPENSOCKETFUNCTION,
 *   CURLOPT_PREREQFUNCTION, CURLINFO_PRIMARY_IP); curl 8.18.0's multi.c,
 *   cf-socket.c, cf-ip-happy.c; crnetcurl.c.
 * - WinHTTP: winhttp.h (mingw-w64 14.0.0); Microsoft Learn's
 *   WINHTTP_STATUS_CALLBACK, option flags and WINHTTP_CONNECTION_INFO
 *   pages; crnetwinhttp.c.
 * - NSURLSession: NSURLSession.h and NSURLError.h of the macOS, iOS and
 *   watchOS 27.2 SDKs; ifaddrs.h and net/if.h of watchOS's; a probe on
 *   macOS 27 (the record, lens 2); crneturlsession.m; WWDC21 10096.
 * - Android, not built: NDK 30's ifaddrs.h (getifaddrs from API 24);
 *   OkHttp's EventListener.kt; Cronet's UrlResponseInfo reference.
 */

#ifdef __cplusplus
}
#endif

#endif /* CRNET_HTTP_ADDRESS_POLICY_DRAFT_H */
