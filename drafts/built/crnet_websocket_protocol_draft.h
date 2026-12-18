/*
 * crnet_websocket_protocol_draft.h - Carrottus Net: the subprotocol the
 * server chose for a WebSocket, as a read-only query (card S111, decided
 * 2026-12-16 with the user as card N61's 2 a).
 *
 * DRAFT, not approved. Not built, not in any target.
 *   Version 1: the first. Version 2, lens 1 (each stack); 3, lens 2
 *   (the string); 4, lens 3 (the tests); 5, lens 4 (Carrottus' rules).
 *   Findings: the workspace's prompts/owed_drafts_01_s111_record.md.
 *
 * Written against include/crnet.h and include/crcore.h as read on
 * 2026-12-16 (carrottus 0.7.0, untagged; commit e9a0ffd), the three stacks'
 * WebSocket openings (src/net/backends/linux/crnetcurl.c,
 * windows/crnetwinhttp.c, apple/crneturlsession.m) and abi.txt; the
 * stacks' own documentation as listed under "Each stack" below.
 *
 * Every declaration below is marked [ADDED], [CHANGED] or [REMOVED];
 * nothing unmarked changes. It compiles after today's crnet.h: the one
 * [ADDED] function is declared here, which crnet.h doesn't; text that
 * changes without a declaration is a comment marked [CHANGED]. Checked with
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
 * A caller offers subprotocols in the opening request's
 * Sec-WebSocket-Protocol header (crnet_websocket_connect_desc::headers),
 * and the server answers with the one it chose, or with none (RFC 6455,
 * 1.9 and 4.2.2). Today the answer can't be read: crnet.h lists it as a
 * known problem of the group and of crnet_websocket_connect(). So a caller
 * whose protocol says "a server that doesn't agree to our subprotocol isn't
 * ours; drop it" can't keep that rule at the opening; it meets such a server
 * only at its first message, which isn't what it expects, or never comes.
 *
 * Every stack already knows the answer: it is a header of the 101 that
 * each of them reads. Handing it over translates what is there and decides
 * nothing. What the caller does with it (refuse, log, pick a framing) is
 * the caller's: Carrottus Net never compares the answer with the offer and
 * refuses nothing for it (the card: "no refusal of Carrottus's own").
 *
 * Left out, as the card decided (each still a known problem, each its own
 * card if a caller needs it): the opening response's other headers, the
 * peer's close reason, sending a ping.
 *
 * ---------------------------------------------------------------------------
 * The rule
 * ---------------------------------------------------------------------------
 *
 * - The 101's Sec-WebSocket-Protocol value, lines joined (RFC 9110, 5.3);
 *   no header, or an empty one, is "none", the empty string. Copied into
 *   the socket on the caller's thread, by the connect or continue that
 *   returns the opening's success, and freed by destroy through the
 *   instance's allocator. The query goes by that success, never by
 *   whether a copy exists (on WinHTTP one may, before an upgrade that then
 *   fails): before it, or after an opening that failed,
 *   CR_RESULT_NET_INVALID_WEBSOCKET.
 * - The copy's size is bounded by each stack's own limit on a response's
 *   headers, never by Carrottus (a cap of its own would be a policy):
 *   libcurl 100 KiB a line and 300 KiB in all, WinHTTP 64 KiB by default
 *   (WINHTTP_OPTION_MAX_RESPONSE_HEADER_SIZE), NSURLSession undocumented
 *   (not verified yet, the three). A length that wouldn't fit
 *   `out_length` (UINT32_MAX or more, unreachable under those limits) is
 *   the copy's size (length + 1) overflowing, checked before the
 *   allocation and treated as a failed one, CR_RESULT_OUT_OF_MEMORY: not a
 *   cap.
 * - The join, on libcurl and WinHTTP: every line measured first, then the
 *   copy made in one allocation and written once, by one helper shared
 *   in src/net/crnetshared.h, every line kept, empty ones too, as RFC 9110
 *   5.3 combines them; Foundation joins its own. One empty line alone is
 *   ""; any answer on several lines (RFC 6455, 11.3.4: never more than
 *   one) is not a token on any stack.
 * - Its length is where its first null byte would be: libcurl refuses a
 *   null in a header line ("Nul byte in header", http.c), and WinHTTP's
 *   and NSURLSession's copies are measured with strlen.
 * - The same answer on every stack for the same bytes on the wire. RFC
 *   6455 makes the value one token (RFC 9110's tchar, ASCII only). For a
 *   value that is one token, or a list of them, every stack hands over the
 *   same bytes. For one that isn't (a space inside, a folded line, a byte
 *   past 0x7E), the bytes may differ between stacks: libcurl hands them
 *   over undecoded, which may not be valid UTF-8; WinHTTP and NSURLSession
 *   decode them their own way. The narrower contract then: it never equals
 *   a token, on any stack, so a caller comparing it with a token it
 *   offered gets the same outcome everywhere.
 * - Carrottus Net never checks the answer against the offer. A stack may
 *   (RFC 6455, 4.1: the client "MUST Fail the WebSocket Connection" on an
 *   answer not offered, or one with none offered): libcurl doesn't
 *   (curl 8.15.0's ws.c, Curl_ws_accept, has the RFC's words and no code);
 *   WinHTTP and NSURLSession may, as CR_RESULT_NET_CONNECT_FAILED with
 *   `out_http_status` 101 (not verified yet). Either way a caller that
 *   compares the answer with its offer never goes on under a subprotocol
 *   it didn't offer.
 *
 * ---------------------------------------------------------------------------
 * Each stack
 * ---------------------------------------------------------------------------
 *
 * Read from each stack's documentation and from the backends as they stand;
 * the Windows and Apple parts are "Not verified yet" (X64: the build
 * machine is the Fedora desktop; Windows only when the user says, X65; the
 * Mac at its port pass).
 *
 * - libcurl (Linux; built against 8.15.0 here, WebSocket from 8.11):
 *   curl_easy_header() (7.83.0, no longer experimental from 7.84.0) on the
 *   socket's easy handle, name "Sec-WebSocket-Protocol", request -1 (the
 *   last; no redirect of an opening is followed on libcurl, crnet.h's
 *   follow_redirects known problem), origin CURLH_1XX: libcurl files every
 *   1xx response's lines so (http.c, headers.c), the 101's included, and
 *   they stay until the handle is cleaned up. CURLH_1XX also takes the
 *   lines of a 1xx before the 101 (a 103), which no call tells apart, so
 *   the socket's CURLOPT_HEADERFUNCTION counts the header's lines since
 *   the last status line (no allocation) and only the last that many of
 *   the `amount` are taken: the 101's alone, as the other stacks give.
 *   Values come trimmed of spaces and tabs by libcurl. CURLHE_MISSING is
 *   "none". A libcurl
 *   built without the headers API (CURL_DISABLE_HEADERS_API) answers
 *   CURLHE_NOT_BUILT_IN: the answer is not to be had there, and the query
 *   says so (CR_RESULT_NET_UNSUPPORTED), never "none". Read in
 *   crnet_curl_websocket_open() after the opening's success, before the
 *   first curl_ws_recv(), so no libcurl call on the handle overlaps it.
 * - WinHTTP (Windows): WinHttpQueryHeaders() on the request handle with
 *   WINHTTP_QUERY_CUSTOM and the name L"Sec-WebSocket-Protocol", after the
 *   status check has found 101 and before
 *   WinHttpWebSocketCompleteUpgrade() (whether the 101 can be read after
 *   it is undocumented, so it isn't relied on). WinHTTP takes no
 *   subprotocol of its own. ERROR_WINHTTP_HEADER_NOT_FOUND is "none";
 *   further lines by the lpdwIndex the query advances, until
 *   HEADER_NOT_FOUND. The value comes
 *   as UTF-16 (WinHTTP's conversion, its code page undocumented) and is
 *   converted to UTF-8 (WideCharToMultiByte, CP_UTF8).
 *   A first query with no buffer gives the size (ERROR_INSUFFICIENT_BUFFER).
 * - NSURLSession (Apple but watchOS, where there is no WebSocket):
 *   the task's `response` (an NSHTTPURLResponse once the task has opened),
 *   -valueForHTTPHeaderField:@"Sec-WebSocket-Protocol" (case-insensitive;
 *   lines joined with ", " by Foundation). The delegate keeps the NSString
 *   (retained, under the lock that publishes the open); connect or
 *   continue copies it out as UTF-8 (-UTF8String) on the caller's thread,
 *   so the caller's allocator is never called from the system's queue.
 *   The header and not the delegate's `protocol` argument, since it is the
 *   wire's value and the argument may be filtered (offering by a request
 *   header is what Apple documents for webSocketTaskWithRequest:, so the
 *   argument carries the answer too). That `response` is set by
 *   didOpenWithProtocol rests on WebKit's use (WebSocketTaskCocoa.mm), not
 *   on Apple's documentation: test 1 records at the Mac's pass whether it
 *   ever isn't, and whether the two agree. No fallback is drafted: if it
 *   can be unset, the Mac's pass raises a card.
 */

#ifndef CRNET_WEBSOCKET_PROTOCOL_DRAFT_H
#define CRNET_WEBSOCKET_PROTOCOL_DRAFT_H

#include "crnet.h"

#ifdef __cplusplus
extern "C" {
#endif

#if CRNET_EXT_WEBSOCKET

/*
 * [CHANGED] The WebSocket group's (crnet_ws) known problems: "the negotiated
 * subprotocol" is taken off the list, which reads "the opening response's
 * headers and the peer's close reason can't be read, and a ping can't be
 * sent; ...". Why: crnet_websocket_get_protocol() below reads it.
 *
 * [CHANGED] The group's Thread paragraph adds: "crnet_websocket_get_protocol()
 * may overlap any call but connect, continue and destroy." Why: it reads
 * only what the opening wrote.
 *
 * Unchanged: the group's list of calls a socket that isn't connected may
 * still take. crnet_websocket_get_protocol() is not in it: before a
 * successful opening it returns CR_RESULT_NET_INVALID_WEBSOCKET. After the
 * connection has ended it still answers, as get_close_code() does.
 *
 * [CHANGED] crnet_websocket_create(): libcurl also asks, once, whether its
 * headers API is built in (curl_easy_header() on the new handle, a stub
 * answering CURLHE_NOT_BUILT_IN where it isn't; no allocation), and keeps
 * the answer for crnet_websocket_get_protocol(). It refuses nothing for it.
 *
 * [CHANGED] crnet_websocket_connect()'s known problem (crnet.h:4356)
 * becomes: "Known problem: the opening response's headers can't be read
 * afterwards, so neither can the target of a redirect that was handed
 * back. The subprotocol the server chose can:
 * crnet_websocket_get_protocol()." Why: that half of it is answered.
 *
 * [CHANGED] crnet_websocket_connect() and
 * crnet_websocket_connect_continue(), CR_RESULT_OUT_OF_MEMORY: "An
 * allocation failed" now includes the copy of the server's answer made at
 * the opening's success (one allocation of its length + 1 through the
 * instance's allocator, none when the answer is none; NSURLSession's
 * -UTF8String is the system's, freed by its pool); after it, only
 * destroy is left, as for every other failure of an opening.
 *
 * [CHANGED] crnet_websocket_connect_desc::headers' comment: "Sent with the
 * opening request - Authorization, Sec-WebSocket-Protocol and the like. The
 * server's choice among the subprotocols offered here is read with
 * crnet_websocket_get_protocol()."
 */

/**
 * @brief [ADDED] Reads the subprotocol the server chose in its answer to
 * the opening request: the value of the 101's Sec-WebSocket-Protocol
 * header, or the empty string when it sent none. Since 0.7.0.
 *
 * It decides nothing: whether the answer is one the caller offered, and
 * what to do when it isn't, are the caller's. Carrottus Net refuses no
 * opening for its answer; a stack may (CR_RESULT_NET_CONNECT_FAILED with
 * `out_http_status` 101, libcurl never), and then there is no answer to
 * read, even for a log.
 *
 * The answer is as the stack read it: its leading and trailing whitespace
 * removed, and where the server sent the header on several lines, their
 * values joined with ", " in the order they came; it holds no null byte
 * (its length is where the first would be). A value that is one token
 * (RFC 9110's tchar, as RFC 6455 requires), or a list of them, is the same
 * bytes on every stack; any other may differ between stacks in its bytes
 * (on libcurl it isn't decoded, and may not be valid UTF-8), and on none
 * of them equals a token.
 *
 * It is copied into the socket when the opening succeeds, and this reads
 * that copy: the same answer until the socket is destroyed, after a close
 * or a broken connection too.
 *
 * Written as Carrottus' out-strings are (crinput_gamepad_get_button_label()):
 * into the caller's buffer, null-terminated, cut to fit at a UTF-8
 * character's boundary (at a byte where the value isn't valid UTF-8), with
 * the full length without the null in `out_length`. Unlike that call it
 * takes NULL and 0, which ask for the length alone. Only an answer whose
 * `out_length` is below `protocol_size` is whole: a cut one may equal a
 * token the whole doesn't ("x-" of "x-one"), so a caller compares only a
 * whole answer.
 *
 * Thread: may overlap any call on the socket but
 * crnet_websocket_connect(), crnet_websocket_connect_continue() and
 * crnet_websocket_destroy(). It belongs to neither CRNET_ERROR_SIDE and
 * takes no lock: it reads only what the opening wrote before connect or
 * continue returned CR_SUCCESS, never what recv, send or abort change.
 * No Debug overlap check opens it: Carrottus Net has none yet on any
 * object (CONVENTIONS.md's table), and when one comes, this call checks
 * that connect's or continue's guard isn't held, taking nothing.
 *
 * @param[in]  socket        The socket to ask: not NULL; made by
 *                           crnet_websocket_create(), its opening
 *                           succeeded, connected or ended since.
 * @param[out] out_protocol  Receives the answer, null-terminated, cut to
 *                           fit. NULL only when `protocol_size` is 0.
 * @param[in]  protocol_size Bytes `out_protocol` has room for, the null
 *                           included. 0 writes nothing to it.
 * @param[out] out_length    Receives the answer's full length in bytes,
 *                           without the null: 0 for none.
 *
 * On a failure after the output checks, `out_length` is 0 and
 * `out_protocol`, where `protocol_size` is above 0, is the empty string.
 *
 * @retval CR_SUCCESS `out_length` was written, and `out_protocol` with as
 *         much of the answer as fits.
 * The failures, in the order they are checked (one code at two places, as
 * the group's rule for a NULL socket and one not connected):
 * @retval CR_RESULT_NET_INVALID_WEBSOCKET `socket` is NULL.
 * @retval CR_RESULT_NULL_OUTPUT_PARAMETER `out_protocol` is NULL with a
 *         `protocol_size` above 0, or `out_length` is NULL.
 * @retval CR_RESULT_NET_UNSUPPORTED libcurl: the libcurl found at run time
 *         was built without its headers API, so the answer is never to be
 *         had on this socket (known from create, so before any connect,
 *         and the same on every call). Never "none" for that.
 * @retval CR_RESULT_NET_INVALID_WEBSOCKET The opening hasn't succeeded:
 *         connect hasn't been called, is under way, or failed.
 */
CR_RESULT crnet_websocket_get_protocol(
    crnet_websocket socket,
    char *out_protocol,
    uint32_t protocol_size,
    uint32_t *out_length);

#endif /* CRNET_EXT_WEBSOCKET */

/*
 * ---------------------------------------------------------------------------
 * ABI and version
 * ---------------------------------------------------------------------------
 *
 * Read against carrottus/abi.txt (2026-12-16): one function added,
 * `fn crnet_websocket_get_protocol CR_RESULT (crnet_websocket, char *,
 * uint32_t, uint32_t *)`. No type, field, enumerator, result code or
 * struct type is added, changed or removed, so no break: a caller built
 * against today's header runs unchanged. Under CRNET_EXT_WEBSOCKET only,
 * so watchOS's surface (CRNET_EXT_WEBSOCKET 0) doesn't change at all.
 * "Since 0.7.0": carrottus' 0.7.0 is untagged (card X2), so the build
 * writes what CARROTTUS_VERSION reads then (0.8.0 if v0.7.0 is tagged
 * first). Once built: `./check.sh --update-abi`, which lists the one
 * addition, and the misuse generator rerun so the call enters the
 * harness. Nothing here is frozen by 1.0 beyond the function itself.
 *
 * ---------------------------------------------------------------------------
 * Tests (none runs now; each with where it is first seen failing)
 * ---------------------------------------------------------------------------
 *
 * The test server (tests/crnet_test_server.py) gains, on its WebSocket
 * path, `?proto=first` (the first subprotocol offered, the request's
 * lines joined, none when none) and `?line=<raw header line, percent
 * encoded>`, repeatable, written as given. The websocket helpers
 * (`websocket_open`, `websocket_desc`) take the offer's headers. Each test
 * is in crnet_test's "websocket" part (run_crnet_test.sh, not a ctest),
 * ws:// and wss://, and is first seen failing on Linux (libcurl) by the
 * compile (the call undeclared), then by the assertions; on Windows and
 * Apple at their passes.
 *
 * 1. The echo: offered "x-one, x-two", one header and as two entries,
 *    `proto=first`: CR_SUCCESS, "x-one", length 5; the same after a
 *    message round trip, this side's close and the peer's (`close-me`).
 *    At the Mac's pass, the delegate's `protocol` recorded beside it.
 * 2. None offered, `proto=first`: CR_SUCCESS, "", length 0.
 * 3. Offered and refused (no line), and 4. not offered
 *    (`line=Sec-WebSocket-Protocol: x-other`, "x-one" offered and none):
 *    either the connect succeeds with "" (3) or "x-other" (4), or it fails
 *    CR_RESULT_NET_CONNECT_FAILED with 101 (a stack's own check); only
 *    those two accepted, which each stack gave recorded (libcurl: the
 *    first, by its source).
 * 5. The lines: `sec-websocket-protocol: x-one` (the name's case) and
 *    `Sec-WebSocket-Protocol:   x-one  ` give "x-one"; one empty line
 *    gives ""; two lines x-one and x-two, and an empty line beside x-one,
 *    give neither token (Foundation's recorded); a 103 carrying it before the
 *    101 gives the 101's "x-one".
 * 6. The buffer: size 0 and NULL gives the length; size 3 gives "x-" and
 *    length 5, told apart from an answer "x-" by its length; size 6 gives
 *    "x-one"; `out_protocol` NULL with size 3 and `out_length` NULL each
 *    CR_RESULT_NULL_OUTPUT_PARAMETER; the buffer past the null untouched;
 *    on each later failure `out_length` 0 and the buffer "".
 * 7. Not connected: before connect, while it is under way
 *    (`/slow-upgrade`, CRNET_NO_WAIT), after a 401 (`/refuse`), after a
 *    redirect handed back, and after a stack's own refusal (test 4's
 *    CONNECT_FAILED): CR_RESULT_NET_INVALID_WEBSOCKET. NULL socket: the
 *    same.
 * 8. cr_misuse_tests: the call on a destroyed socket refused in Debug
 *    (CR_STALE), once `--update-abi` and the generator have run.
 * 9. The copy's failure: in the websocket part, over crtest_allocator's
 *    `refuse_after`, each of the connect's allocations refused in turn
 *    (the copy's among them, and one after it where a stack makes one):
 *    CR_RESULT_OUT_OF_MEMORY, only destroy left, crtest_allocator_clean
 *    after it.
 * 10. cr_noalloc_tests: its own server answers `x-one` to an offer of it;
 *    the query allocates nothing.
 * 11. Thread: the query on one thread while recv waits on another, run by
 *    run_crnet_test.sh over a -tsan build (not `-L threads`: the part is
 *    no ctest); the publish that matters is NSURLSession's, at the Mac.
 *
 * Not tested, by design: CR_RESULT_NET_UNSUPPORTED (Fedora's libcurl has
 * the headers API; no seam is added for one call), and the UINT32_MAX
 * length check (unreachable under every stack's limit).
 *
 * ---------------------------------------------------------------------------
 * What was compared
 * ---------------------------------------------------------------------------
 *
 * - RFC 6455 (1.9, 4.1, 4.2.2, 11.3.4) and RFC 9110 (5.3, 5.6.2).
 * - libcurl: curl_easy_header(3) and its CURLH_* origins
 *   (/usr/include/curl/header.h, 8.15.0); curl-8_15_0's lib/http.c,
 *   headers.c, ws.c and transfer.c; the backend's opening.
 * - WebKit's NetworkSessionCocoa.mm and WebSocketTaskCocoa.mm (the same
 *   NSURLSession use, by Apple's own engine).
 * - WinHTTP: WinHttpQueryHeaders, WINHTTP_QUERY_CUSTOM,
 *   WinHttpWebSocketCompleteUpgrade (Microsoft Learn).
 * - NSURLSession: URLSessionWebSocketTask,
 *   urlSession(_:webSocketTask:didOpenWithProtocol:), NSHTTPURLResponse
 *   (Apple Developer Documentation).
 * - Carrottus' own neighbours: crnet_http_transfer_get_header() (a string
 *   the object owns, returned) against CONVENTIONS.md's "Strings" and
 *   crinput_gamepad_get_button_label() (the caller's buffer, cut to fit):
 *   the second is taken, the workspace's rule and safe beside another
 *   call; the full length added, as "Strings" asks.
 */

#ifdef __cplusplus
}
#endif

#endif /* CRNET_WEBSOCKET_PROTOCOL_DRAFT_H */
