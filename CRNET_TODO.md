# Carrottus Net TODO

`include/crnet.h` has three parts: TCP sockets (`crnet_tcp_socket_*`,
`crnet_tcp_listener_*`), an HTTP client (`crnet_http_*`) and a WebSocket
client (`crnet_websocket_*`). The HTTP and WebSocket clients were written, and
the TCP sockets rewritten, on 2026-10-07. TLS control (`crnet_tls_desc`: custom
roots, pins, accepting any certificate) and platform error detail
(`crnet_error`, each object's `_get_error`) were added the same day, after the
review below, and so was the wait set (`crnet_wait_set_*`). None of the three
has been compiled on any platform.

On 2026-10-08 the header was corrected item by item ahead of the backends, and
the backends were then rewritten to match it in one pass. `crnet.h` and the
sources agree again as far as reading them can tell: every function the header
declares has one definition per platform, and none of the names it dropped is
left in the sources. It was then compiled on macOS and run there for the first time (see "State of
the code" and "First run on macOS"). Linux and Windows were each built and
run for the first time on 2026-10-14 (see "State of the code" and "First run
on Windows").

Below is what is still wrong with it or missing from it, as of that review.

## Instances (2026-10-08): run on macOS, written elsewhere

`crnet_startup` and `crnet_shutdown` are gone. In their place is a
`crnet_instance` (`crnet_instance_create` / `_destroy`), which the `_create`
calls that make an object from nothing take as their first argument. The header
was changed first and the backends and `tests/crnet_test.c` brought to it the
same day. **macOS: built with the `macos-metal` preset with no errors or
warnings, and `tests/crnet_test` passes all 261 of its checks, three runs in a
row** (238 before; the new ones are the "instance" part and the wait set's
wake). Linux and Windows: built and passing on 2026-10-14 (see "State of the
code").

Why: a library above Carrottus Net (a caller) could not make a once-per-process call
that has to come before the process's other threads, so the rule travelled up
through every layer to the host. An instance is each caller's own.

- **What an instance is** (`crnetshared.h`): one struct for every platform,
  holding nothing of Carrottus Net's. Each platform makes it where it starts its
  networking: `crnetwindows.c` (`WSAStartup` / `WSACleanup`), `crnetcurl.c`
  (`curl_global_init` / `curl_global_cleanup`), `crneturlsession.m` (nothing).
- **NULL is `CR_RESULT_NET_INVALID_INSTANCE`** (3033, new) from
  `crnet_resolver_create`, `crnet_tcp_listener_create`,
  `crnet_tcp_socket_create`, `crnet_http_client_create`,
  `crnet_websocket_create`, `crnet_wait_set_create` and
  `crnet_instance_get_local_ipv4_addresses`. `CR_RESULT_NET_STARTUP_FAILED` (3001)
  keeps its number and name.
- **A wait set refuses another instance's objects.** Sockets, listeners and
  WebSockets keep the instance they were made with (an accepted socket its
  listener's) and the set compares. An HTTP client and a resolver keep nothing:
  neither can go in a set.
- **A resolver on Windows has a `WSAStartup` of its own**, given back when the
  resolver is freed, because its lookup may outlast the instance. So
  `crnet_resolver_create` can now fail with `STARTUP_FAILED` there. On Linux
  and Apple `getaddrinfo` needs nothing started, so the resolver takes none; the
  header's wording was narrowed to say "where the lookup needs one".
- **Linux turns away a libcurl that isn't thread-safe:**
  `crnet_instance_create` returns `CR_RESULT_NET_UNSUPPORTED` unless
  `curl_version_info` reports `CURL_VERSION_THREADSAFE`. `CMakeLists.txt` asks
  for libcurl 7.84 and `crnetcurl.c` has an `#error` below it.
- **Carrottus Net has one piece of state now:** a static lock in `crnetcurl.c`, held
  across that check and the global init. `curl_version_info` is only safe before
  the first global init when the init is thread-safe, so without the lock two
  instances made at once on a libcurl that fails the check could collide in the
  asking. It is a few lines and guards nothing on a libcurl that passes.
- **The Linux TCP sockets need no libcurl**, but the instance is where libcurl
  starts, so on Linux they depend on a thread-safe libcurl too. The header says
  so. If that ever chafes, the fix is an instance that starts libcurl only when
  the first HTTP client or WebSocket is made.
- **Left in `crnetcurl.c`:** `#if LIBCURL_VERSION_NUM >= 0x075400` and
  `>= 0x075000` branches whose other halves can no longer be built. Harmless;
  worth removing when the file is next gone through.
- **`tests/crnet_test.c`** makes one instance in `main` and has a new part,
  "instance": a second instance beside the first, one made and destroyed on
  another thread while the first is in use, NULL refused by each `_create`, a
  wait set refusing another instance's listener, and a resolver destroyed before
  its instance and run after.

To confirm on a machine:

- macOS is done (above). What that run doesn't reach is the same as before:
  everything in it is on the loopback interface.
- **Windows:** the "instance" part passes (a second instance, one made on
  another thread, a resolver run after its instance was destroyed). Still not
  tried: that `WSACleanup` from an instance being destroyed leaves another
  instance's sockets working (Winsock's count is documented), and what a
  lookup in `GetAddrInfoExW` does when its instance's cleanup was the
  second-to-last.
- **Linux:** that the libcurl in use counts its global init as its documentation
  says, which several instances rely on; and which distributions the 7.84 floor
  shuts out (Ubuntu 22.04 and RHEL 9 are believed to ship older).

## State of the code

- **macOS has run.** `tests/crnet_test` passes all 238 of its checks against
  a local server (2026-10-08, three runs in a row); see "First run on macOS"
  for what that covers and what it found. Linux and Windows have run too
  (below).
- **Apple** (NSURLSession + BSD sockets): everything compiles with the
  `macos-metal` preset as of 2026-10-08, with no errors and no warnings, also
  under `-Wall -Wextra -Wconversion`. The first build of the rewritten backends
  went through as written; the only fixes were two functions left unused in
  configurations the preset doesn't build.
- **watchOS guards:** the Apple sources also pass a syntax check with
  `CARROTTUS_PLATFORM_WATCHOS=1` defined on the Mac, which is the
  `CRNET_EXT_TCP` / `CRNET_EXT_WEBSOCKET` = 0 configuration. That shows the
  guards hang together, not that a watchOS build works.
- **Linux has run.** Built with the `linux-vulkan` preset (Fedora 44, GCC,
  libcurl 8.18.0 on OpenSSL 3.5) on 2026-10-14, and `tests/crnet_test`
  passes all 259 of its checks (`tests/run_crnet_test.sh
  build-linux-vulkan/Debug/crnet_test`). The first run failed four, from two
  defects: libcurl sends text that isn't UTF-8 as it is given, so the backend
  now refuses it with `CR_RESULT_NET_SEND_FAILED` before sending (the
  same check was added to WinHTTP, which doesn't validate either; the
  validator, `crnet_utf8_valid`, is shared); and libcurl can't follow a
  redirect of a WebSocket opening request at all (it refuses any non-101
  before its redirect handling and keeps no Location), which is now a known
  problem in `crnet.h` on `follow_redirects`, and a note in the test on
  Linux. The other two failures followed from the first: the echoed bad text
  left every later read one message behind.
- **Windows has run.** Built with MSVC under the `windows-d3d12` preset on
  Windows 11 on 2026-10-14, and `tests/crnet_test` passes all 261 of its
  checks, three runs in a row (`tests/run_crnet_test.sh
  build-windows-d3d12/Debug/crnet_test.exe`, from Git Bash). The backends
  compiled as written; only the test needed a change to build, a variable
  named `small`, which the Windows headers define as `char`. The first run
  failed six; see "First run on Windows" for both causes and what the run
  settled. (Before that, on 2026-10-08, the backends had been cross-compiled
  on the Mac with mingw-w64, whose `ws2tcpip.h` lacks `GetAddrInfoExCancel`
  and `GetAddrInfoExOverlappedResult`; `crnetwindows.c` still declares them
  for that toolchain alone.)
- **One test program, not in ctest:** `tests/crnet_test.c` with its server,
  `tests/crnet_test_server.py` (Python 3 standard library and the `openssl`
  command), started and stopped by `tests/run_crnet_test.sh
  <path to crnet_test> [part]`. The C side builds on all three. The runner
  is a shell script, which on Windows runs from Git Bash with a Windows
  Python 3 and Git's own `openssl`.
- **Callers:** every part of Carrottus Net (TCP, the resolver, the wait set, HTTP
  and WebSocket) has a caller outside this repo (2026-10-22).
- **Fuzzed (2026-10-28):** libFuzzer targets in `tests/fuzz/` over what
  Carrottus Net itself parses of bytes it doesn't control - a response's header
  block, a server certificate's DER walked to its public key, the UTF-8
  check, an error record's cut, a proxy URL - each checked against a
  plainer second reading, with the caller's allocator tracked and refusing
  part way. HTTP and WebSocket framing themselves are the stacks' and are
  not Carrottus's to fuzz. `macos-fuzz` / `linux-fuzz` presets; each target is
  also a ctest (`<target>_replay`) over its seeds and
  `tests/fuzz/regressions/`. See `tests/fuzz/README.md`. Found: looking a
  header name up walked every header, so a block of tens of thousands of
  short names (a hostile server's, ~300 KB, within libcurl's limit) took
  ~4 s on the receiving call, outside its time limit; names are now found
  through a hash table (`struct crnet_http_head`'s `slots`). No crash or
  sanitizer report in 20 minutes per target on macOS. Not fuzzed: the
  backends' glue over each stack (libcurl's close-code read, WinHTTP's
  header split), which needs the stack to drive it.


## First run on macOS (2026-10-08)

`tests/crnet_test` goes through TCP, the wait set, the resolver, HTTP
transfers, the TLS desc, the proxy desc and WebSockets against a server on the
same machine that is written in Python and shares no code with Carrottus Net. All 238
checks pass. The sections further down were written before this run and still
list their assumptions as open; for Apple, this is what the run settles.

### Confirmed on macOS

- **NSURLSession is held back by a caller that isn't receiving.** With 1 MiB of
  a 256 MiB download taken and the caller idle for two seconds, the server had
  been able to send about 6 MiB. The rest then arrived intact. This was the
  least certain part of the rewrite.
- **Uploads through the bound streams work**, sized and unsized, 3 MiB each,
  echoed back intact. A sized body of 0 is announced as `Content-Length: 0`
  for POST and DELETE alike; an unsized one goes out chunked.
- **Connection reuse:** three transfers read to their ends made no new
  connection. Destroying a transfer 1 KiB into a 256 MiB response returns at
  once and leaves the client usable.
- **Response headers** arrive joined, one value per name. `HEAD` and a 204
  give no body. Redirects follow or are handed back as the desc says.
- **`Accept-Encoding: identity`** reaches the server as the only
  `Accept-Encoding`, and the body comes as stored. Left alone, NSURLSession
  sends `gzip, deflate` and decodes.
- **TLS desc:** every trust mode, the host-name switch and pins behave as the
  header says against a self-signed certificate, for HTTP and for `wss`. A
  self-signed certificate works as its own root.
- **An oversize WebSocket message** is reported as `NSPOSIXErrorDomain` code 40
  ("Message too long"), as assumed - the open question since the first review.
- **WebSocket close** from this side ends the connection at once, drops an
  unread message, and leaves `get_close_code` at 0; the server's close code
  (4001) comes through when the server closes.
- **WebSocket redirects:** stopping one ends the task with the 3xx as its
  status, which reaches `out_http_status`; following one connects.
- **The proxy dictionary's `HTTPS*` keys**, given by their text, work on macOS:
  an `https` request goes through the proxy as a CONNECT tunnel and a pin still
  holds against the server beyond it.
- **Time limits, aborts and `CRNET_NO_WAIT`** behave as the header says on
  every object tried: waits last about their limit, an abort from another
  thread ends a wait in a fraction of a second and doesn't wear off.
- **The resolver's lifetime rule:** run after destroy, destroy after run, and
  abort-then-run all work.
- **The wait set** names the right members - a listener with a connection
  waiting, a socket with data, a peer that closed, a WebSocket with a message -
  and is quiet once they are drained.

### Found and fixed by the run

- **A server that answers before the request body is sent** left
  `crnet_http_transfer_send` waiting out its whole time limit: NSURLSession
  stops reading the body once it has the answer, so the stream never has room
  again. `send` now treats an answer that has already arrived the way it treats
  a finished task, and lets the remaining bytes through, so the caller reaches
  the response (a 413 in the test).
- **A proxy that can't be reached** came back as `CR_RESULT_NET_HTTP_FAILED`.
  NSURLSession reports it from CFNetwork's own error domain (codes 306 and 310),
  which the result mapping didn't know; it is `CR_RESULT_NET_CONNECT_FAILED`
  now, as the header describes.

### What the stack does that the header leaves open (NSURLSession)

- **Request headers it adds** to a plain GET: `Host`, `Accept: */*`,
  `Accept-Language` (the user's language), `Connection: keep-alive`,
  `Accept-Encoding: gzip, deflate`, and a `User-Agent` naming the program,
  CFNetwork and the Darwin version. This is the first row of the table the
  header should have; Windows' row is under "First run on Windows", and
  Linux is still to be looked at.
- **A POST with `CRNET_HTTP_BODY_NONE`** gets a `Content-Length` added by the
  stack. A GET with none does not.
- **Decided 2026-10-28 with the user (card S6):** `crnet.h` gets a table, a
  row per backend (NSURLSession, WinHTTP, libcurl), of the headers each stack
  adds, filled from the runs (Linux's still to look at): a choice the stack
  makes, made visible (card S2's "no hidden policy"). A header the caller sets
  is sent in place of the stack's own value of the same name on every backend.
  A header a stack adds and won't let go of (NSURLSession's `Host`, and the
  `Accept-Encoding` it may add) is said to be so, per header. Not started.
- **A connect failure** is reported from `crnet_http_transfer_receive_response`,
  never from `_start`, as expected.
- **A TLS connection to `localhost` does not go through an explicit proxy**; a
  plain one does, and so does TLS to any other host. NSURLSession's doing. The
  header says the proxy is "for every connection", which is not quite true for
  a server on the same machine on Apple.
- **A second listener on a held port** fails with errno 48; a refused connect
  is errno 61 from TCP and NSURLSession's -1004 from HTTP; a name that doesn't
  exist is the resolver's code 8.

### Not covered by the run

Every byte in the run went over the loopback interface, between two programs
on one Mac. Loopback is not a network: it is instant, loses nothing, and has
no router, DNS server, firewall or proxy in the way. What that leaves untried:

- **Real name lookup.** The run resolved `localhost`, a numeric address and a
  name reserved never to exist. No DNS server was asked: slow lookups, names
  with many addresses, and a server that doesn't answer are untried.
- **A real certificate chain.** The test server has one self-signed
  certificate. A certificate issued by a public authority through
  intermediates - what `CRNET_TLS_TRUST_SYSTEM` is for - was never met, so
  "an ordinary `https://` site with a zeroed TLS desc" has not been run.
- **A host that never answers.** On loopback a connection is accepted or
  refused at once. A host that swallows packets is what produces
  `CR_RESULT_NET_SYSTEM_TIMED_OUT` and `CR_RESULT_NET_STACK_TIMED_OUT`
  and what really tries a long time limit or `CRNET_WAIT_FOREVER`; neither
  result has been seen from any backend.
- **Slowness and loss.** Megabytes arrive in milliseconds here. A slow or lossy
  link changes the timing of everything: short sends, a response in many small
  pieces, a connection that drops part way through a transfer.
- **A real proxy.** The test's is a few dozen lines that take everything. One
  that asks for a login, inspects TLS or refuses hosts is untried, and the
  header's account of what a login demand looks like to the caller (a 407, or
  a failed connection over TLS) is unobserved.
- **The network changing.** Wi-Fi dropping, a move between networks, the
  machine sleeping in the middle of a transfer. Also time limits across a
  sleep, and a change of the system clock during a wait.
- **IPv6 beyond `::1`**, and which family a stack picks for a name that has
  both.
- **A real service.** The test server is tidy and predictable. A production
  one (Supabase, which this was built to reach) may use HTTP/2, pings,
  compression and redirects that it doesn't.
- **Load.** Many peers in a wait set, many transfers, long-lived connections.
- **Windows and Linux beyond the local test server**, the same list again.

How each could be covered:

- **Done on macOS, 2026-10-22: `crnet_test`'s `internet` part**, opt-in
  (run only by name: `tests/run_crnet_test.sh <exe> internet`), 22
  checks, passing plain and under ASan and TSan. With zeroed TLS and proxy
  descs: `example.com` looked up through a DNS server (two addresses);
  `https://example.com/` (a public authority's chain, through
  intermediates, against the system's trust store: 200 and its page);
  badssl.com's expired, self-signed, wrong-host and untrusted-root
  certificates each refused with `CR_RESULT_NET_TLS_FAILED`
  (NSURLSession's -1202 for all four); `http://github.com/` followed to
  `https://` (200); `wss://echo.websocket.org/` connected, a text message
  echoed after the server's greeting, closed with 1000; and a TCP connect
  and an HTTP GET to 10.255.255.1, which routes and never answers, each
  ending with `CR_RESULT_NET_TIMED_OUT` at the caller's 2 s (2002 and
  2001 ms). Not run on Windows or Linux.
- **The silent host, still open:** `CR_RESULT_NET_SYSTEM_TIMED_OUT` and
  `CR_RESULT_NET_STACK_TIMED_OUT` need a wait longer than the system's
  own limit (75 s for a TCP connect on macOS), so they are still unseen.
- **The real target:** the same calls against the Supabase project.
- **By hand, once a host app exists to try them in:** a proxy that wants a
  login, the network changing, sleep.

## First run on Windows (2026-10-14)

The same test, on Windows 11 against WinHTTP and Winsock2, built with MSVC.
All 261 checks pass, three runs in a row. Like the macOS run, every byte went
over loopback, so "Not covered by the run" above holds for Windows too.

### Found and fixed by the run

- **WinHTTP holds back `SENDREQUEST_COMPLETE` until the response arrives**
  for a request with no body: `REQUEST_SENT` came at once and the completion
  only when the server answered, 1.5 s later against `/slow`. `_start` waited
  for the completion, so it waited for the response, and
  `receive_response`'s time limit and abort never got the chance to act
  (five failures). `_start` now waits for `REQUEST_SENT` (`sent_event`,
  `crnet_win_http_wait_sent`) and leaves the completion in flight, which
  the "whatever is in flight comes first" wait in `_send` and
  `_receive_response` already picks up. A failure that comes before the
  request is sent (a refused connection, a refused certificate) still comes
  from `_start`.
- **WinHTTP shares connections between every session in the process.** A
  new `crnet_http_client` is a new `WinHttpOpen` session, yet across the
  whole run the server saw one HTTP connection. The test's `server_stat`
  asked through a client of its own and so never counted as a connection.
  It now asks over a TCP socket with `Connection: close` (an HTTP client
  where `CRNET_EXT_TCP` is 0). This doesn't break one transfer at a time
  per client, but on Windows a new client is not a new connection, and the
  header doesn't say that it is.

### Confirmed on Windows

- **The streaming transfer's WinHTTP assumptions**, as far as 3 MiB goes: a
  sized body announced by `Content-Length` alone with
  `WINHTTP_IGNORE_REQUEST_TOTAL_LENGTH`, and an unsized one as
  `Transfer-Encoding: chunked` with framing written by hand, both echoed
  back intact. Nothing above 4 GB was sent. Three transfers read to their
  ends made no new connection.
- **WinHTTP is held back by a caller that isn't receiving:** with 1 MiB of a
  256 MiB download taken and the caller idle for two seconds, the server had
  been able to send 1.4 MiB. The rest then arrived intact.
- **`Accept-Encoding: identity`** reaches the server as the only
  `Accept-Encoding` with `WINHTTP_OPTION_DECOMPRESSION` off; left alone,
  WinHTTP sends `gzip, deflate` and decodes.
- **TLS desc:** every trust mode, the host-name switch and pins behave as the
  header says, for HTTP and `wss`, with roots and pins checked in the
  `SENDING_REQUEST` callback. Whether a refused request stayed off the wire
  was not checked.
- **Explicit proxy:** a plain request through it, and an `https` one tunnelled
  through it with a pin that still held against the server beyond.
- **Time limits, aborts, `CRNET_NO_WAIT`, the wait set** (`WSAPoll` over
  sockets tied to events by `WSAEventSelect`, the UDP wake socket, and
  `crnet_wait_set_wake`) and **the resolver's lifetime rule** all behave as
  on macOS. Whether the wake socket raises a firewall prompt was not seen.
- **WebSocket:** echo, a message through a small buffer, close from either
  side, close codes, redirects stopped (the 302 reaches `out_http_status`)
  and followed, a message over its limit, `wss` with a custom root.

### What the stack does that the header leaves open (WinHTTP)

- **Request headers it adds** to a plain GET: `Host`,
  `Connection: Keep-Alive`, and `Accept-Encoding: gzip, deflate` when
  decoding is on. No `User-Agent` (the session is opened with none), no
  `Accept`.
- **A POST with `CRNET_HTTP_BODY_NONE`** gets a `Content-Length` added by the
  stack. A GET with none does not. The same as NSURLSession.
- **A connect failure** is reported from `_start` (12029,
  `ERROR_WINHTTP_CANNOT_CONNECT`), where NSURLSession reports it from
  `_receive_response`. The header allows either.
- **A server that answers before the body is all sent:** `_send` fails with
  12030 (`ERROR_WINHTTP_CONNECTION_ERROR`) and the response is lost, as
  expected under "Streaming HTTP transfer", where there is also why it can't
  be got back. It first came back as
  `CR_RESULT_NET_CONNECT_FAILED`, the wrong word for a connection that
  was made. Fixed the same day: the header now says a connection that breaks
  after it was made is the part's catch-all, and 12030 there is
  `CR_RESULT_NET_SEND_FAILED`. NSURLSession's
  `NSURLErrorNetworkConnectionLost` had the same mistake and was moved to the
  catch-all with it (not built since); libcurl already did this.
- **Codes seen:** 10048 for an address in use, 10061 for a refused TCP
  connect, 11001 for a name that doesn't exist, 12175
  (`ERROR_WINHTTP_SECURE_FAILURE`) for an untrusted certificate and for a
  host-name mismatch alike, and nothing at all for an oversize WebSocket
  message (`CR_RESULT_NET_WS_MESSAGE_TOO_BIG` with no detail).

## Backends rewritten to the header (2026-10-08): written, nothing confirmed

What the header fixes of that day came to in the sources. Each item says what
was done and what it leans on that only a build and a real server can settle.

### Where things are now

- `src/net/crnethttp.c` (new) is the HTTP transfer's front end: it defines
  every `crnet_http_transfer_*`, and holds the order of use, the argument
  checks, a sized body's count, and the response's status and headers. Each
  stack implements the `crnet_http_backend_*` functions in
  `src/net/crnetshared.h` behind it and nothing else of HTTP.
- `src/crnet.c` keeps what every part shares: error records, the TLS and
  proxy desc checks, the certificate walk, and the local address query.
- The one-shot request, the response object, `crnet_http_client_cancel`,
  `crnet_http_client_get_error` and their state are gone from all three
  backends. `CR_RESULT_CRNET_CANCELLED` and
  `CR_RESULT_CRNET_HTTP_RESPONSE_TOO_BIG` are gone from `crcore.h`;
  `CR_RESULT_NET_INVALID_HTTP_TRANSFER` (3032) is new.

### Streaming HTTP transfer

- **WinHTTP.** `WinHttpSendRequest` with no body, then `WinHttpWriteData` per
  `_send` and `WinHttpReadData` per `_recv`, one operation in flight at a time
  and each waited for through the status callback. Request body is copied into
  the transfer's own buffer before it is written, so a `_send` returns as soon
  as WinHTTP has the bytes and a failure to deliver them is the next call's to
  report. `_start` waits for `REQUEST_SENT`, not the send's completion (see
  "First run on Windows"). Confirmed on Windows up to 3 MiB:
  - a sized body announced by a `Content-Length` header alone, with
    `WinHttpSendRequest`'s own length left at 0
    (`WINHTTP_IGNORE_REQUEST_TOTAL_LENGTH`) - still not tried above 4 GB,
    which is what this is for;
  - an unsized body as a `Transfer-Encoding: chunked` header plus chunk
    framing written by hand;
  - a request handle closed after its response was read to the end leaving
    its connection for the next transfer (the pool is the process's, not the
    session's).
- **libcurl.** One easy handle per transfer on the client's multi handle. The
  read and write callbacks pause (`CURL_READFUNC_PAUSE`, `CURL_WRITEFUNC_PAUSE`)
  whenever the caller isn't in `_send` / `_recv`, and each call unpauses and
  drives the multi handle. `_start` waits for the connection through
  `CURLOPT_PREREQFUNCTION` (7.80+); an older libcurl reports a connect failure
  from the first later call. Assumed:
  - that `curl_easy_pause(CURLPAUSE_CONT)` outside a callback is enough to
    restart a paused direction on the next `curl_multi_perform`;
  - that a paused write callback is offered the same piece again, whole;
  - that `CURLOPT_UPLOAD` with a size of 0 sends `Content-Length: 0`, and with
    no size sends the body chunked;
  - that the end of a response's header block can be told from an interim
    reply or a followed redirect the way `crnet_curl_http_on_header` does it
    (status under 200, or a 3xx with a `Location` while following).
- **NSURLSession.** Upload through a pair of bound streams
  (`getBoundStreamsWithBufferSize:`), the request reading one end and `_send`
  writing the other, with the stream's events on a dispatch queue. Download by
  holding the delegate's `didReceiveData` until the caller has taken the whole
  piece. Assumed, and the least certain part of the whole rewrite:
  - that blocking `didReceiveData` really stops NSURLSession reading from the
    network, rather than letting it buffer the rest of the body out of sight;
  - that an `NSOutputStream` may be written from the caller's thread while its
    events are delivered on a dispatch queue;
  - that a `Content-Length` header set on a request whose body is a stream is
    sent as given, and one of 0 with an empty `HTTPBody` likewise;
  - that a connect failure, which `_start` can't see, always surfaces as the
    task's error in `_receive_response`.
- **A server that answers before the body is all sent** (a refusal, usually).
  libcurl and NSURLSession let the remaining `_send` calls through as if sent,
  so the caller reaches the response. WinHTTP reports whatever its write then
  fails with, and the response is lost: on Windows 11 that is 12030,
  `CR_RESULT_NET_SEND_FAILED`. Not the same. Since 2026-10-14 the
  header states it as a rule on `crnet_http_transfer_send`: such an answer
  may be lost, and a caller that needs to hear a refusal asks the server
  first, in a request of its own. (Before that, the HTTP group's known
  problems described each stack's behaviour.) Tried on 2026-10-14 and taken out again: after the failed write, calling
  `WinHttpReceiveResponse` anyway is accepted, then fails with the same
  12030, so WinHTTP gives no way to the answer once a write has broken the
  connection. Likely why: the server closes with body bytes unread, which
  resets the connection, and a reset on Windows drops what the client hadn't
  read yet, the answer with it. libcurl only has the answer because it reads
  the socket while it uploads; WinHTTP reads nothing until the body is
  finished.
  `Expect: 100-continue` was tried next, the same day. The test sends it in
  a second early-answer case, and the test server refuses in place of the
  100 there, as a real server does. WinHTTP passes the header on but doesn't
  wait for the 100: the body goes straight out and fails the same way. Having
  the backend call `WinHttpReceiveResponse` before the first write does get
  the refusal (the 413 at once), but against a server that answers
  `100 Continue` it takes in the 100 (an `INTERMEDIATE_RESPONSE` callback)
  and goes on waiting for a final status the server won't send until it has
  the body: deadlock. WinHTTP allows one operation in flight per request, so
  the body can't be written under that wait. Neither way works, and all of it
  was taken out again, leaving the header's rule above.
- **One transfer at a time per client** is enforced on libcurl (the multi
  handle is driven by one) and NSURLSession (one delegate, one state); a
  second `_start` returns `CR_RESULT_NET_INVALID_HTTP_TRANSFER`. WinHTTP
  would carry several and doesn't check.

### Response headers, request body, methods, decoding

- **One value per header name** is done once, in `crnet_head_add_header`
  (`crnethttp.c`), which joins a repeated name's values with ", ". WinHTTP
  and libcurl feed it line by line; NSURLSession's are already joined.
- **`CRNET_HTTP_BODY`** decides each stack's request shape; no backend looks
  at the method except for `HEAD`, on libcurl only (`CURLOPT_NOBODY`). To find
  out: which stacks add `Content-Length: 0` unasked to a body-less POST, so the
  header can name them.
- **`Accept-Encoding: identity`** is checked in the front end and acted on in
  `_start`: libcurl leaves `CURLOPT_ACCEPT_ENCODING` unset, WinHTTP leaves
  `WINHTTP_OPTION_DECOMPRESSION` off, NSURLSession needs nothing. See "Response
  decoding" below for what that still assumes.

### Proxy, redirects, time-outs

- **`crnet_proxy_desc`** is parsed once (`crnet_proxy_parse`, `crnet.c`)
  and applied per stack: `WinHttpOpen`'s access type, `CURLOPT_PROXY`,
  `connectionProxyDictionary`. To find out: that the `HTTPS*` proxy keys, given
  by their text, are honoured outside macOS; and what each stack returns when
  a proxy asks for a login on a TLS connection.
- **`follow_redirects` on a WebSocket** is set outright on all three
  (`WINHTTP_OPTION_REDIRECT_POLICY`, `CURLOPT_FOLLOWLOCATION`, the
  `willPerformHTTPRedirection` delegate method). To find out: that a WebSocket
  task whose redirect was stopped ends with the 3xx as its response, so the
  status reaches `out_http_status`.
- **`CR_RESULT_NET_STACK_TIMED_OUT`** is what the three result mappers
  now return for the stack's own time-out code, and
  **`CR_RESULT_NET_SYSTEM_TIMED_OUT`** what both TCP backends return for
  `ETIMEDOUT` / `WSAETIMEDOUT` from connect, send and recv. WinHTTP's WebSocket
  connect no longer borrows `ERROR_WINHTTP_TIMEOUT` to mean "the caller's time
  ran out"; it has a marker of its own (`CRNET_WIN_OWN_TIME_OUT`).
- **Still not done, and not in the header either:** which clock a time limit
  counts on across a sleep (the Windows backends' tick count goes on through
  one; Linux and Apple measure time awake), and Apple's waits, which are
  `NSCondition` wait-until-date and so follow the wall clock - now in the HTTP
  transfer as well as the WebSocket.

### TCP and the build

- **`reuse_address` is gone.** The BSD-sockets backend sets `SO_REUSEADDR`
  always; the Winsock one never did and still doesn't. No caller sets
  the field now. To confirm on a machine: that Windows refuses a
  particular-address listener on a port a wildcard listener holds (read from
  Microsoft's table, not tried), and that macOS allows it. Not done, a
  separate decision: `SO_EXCLUSIVEADDRUSE` on Windows.
- **`CRNET_EXT_TCP` / `CRNET_EXT_WEBSOCKET`.** `CMakeLists.txt` defines
  `CARROTTUS_PLATFORM_WATCHOS=1` for a watchOS build. The BSD-sockets file, the
  wait set, the WebSocket half of the NSURLSession file and
  `crnet_instance_get_local_ipv4_addresses` are each inside the matching guard, so a
  watchOS build compiles them to nothing rather than leaving them out of the
  source list. No watchOS build has been attempted.

### Outside carrottus

- A caller that wants a small response body as one block (the JSON case) has
  to loop on `crnet_http_transfer_recv` itself. That loop belongs above
  Carrottus, in a caller, and isn't written.

## Response decoding: the caller can decline it, nothing confirmed

Response bodies are still always decoded - NSURLSession can't do otherwise - but
since 2026-10-08 the header gives the caller the way round it that works on
every stack: sending `Accept-Encoding: identity`, so the server compresses
nothing. It is the only value of that header a caller may send; any other is
refused. A shared check (`crnet_headers_accept_encoding`) decides it once for
every backend. Not compiled, not run.

- **It is in the streaming transfer** since the backends were rewritten: the
  check in the front end (`crnethttp.c`), and in each backend's
  `crnet_http_backend_start` libcurl leaving `CURLOPT_ACCEPT_ENCODING` unset
  and WinHTTP leaving `WINHTTP_OPTION_DECOMPRESSION` off.
- **WinHTTP:** with the option off it adds no `Accept-Encoding` of its own and
  sends the caller's (confirmed on Windows, 2026-10-14).
- **NSURLSession:** assumed that it sends a caller's `Accept-Encoding` in place
  of its own. If it turns out to add or override, `identity` can't be
  guaranteed there and the header's claim has to be narrowed.
- **A server may ignore `identity`** and compress anyway. libcurl and WinHTTP
  would then hand the body over still compressed and NSURLSession would decode
  it. Rare, the server's fault, and not stated in the header.

## TLS control: written, nothing confirmed

`crnet_tls_desc` goes to `crnet_http_client_create` (which now takes a desc)
and into `crnet_websocket_connect_desc`. Not compiled, not run. What each
backend leans on that still needs a real server to confirm:

- **WinHTTP** has no "trust these roots" option, so roots and pins are checked in
  the `SENDING_REQUEST` status callback and a refusal closes the request handle
  from inside it. The test's TLS part passes on Windows with this, so the
  certificate is readable there and a refusal ends the request. Still
  assumed: that closing there keeps the request off the wire,
  that `WINHTTP_OPTION_SERVER_CERT_CONTEXT` fails
  with `ERROR_WINHTTP_INCORRECT_HANDLE_STATE` on a plain-http hop, and that the
  callback is never waited on by the `WinHttpSendRequest` that holds the
  WebSocket's lock.
- **WinHTTP, `SYSTEM_AND_ROOTS`:** the system half is a second chain build with
  the default engine, after WinHTTP was told to ignore unknown roots.
- **WinHTTP, http that redirects to https:** the security flags can't be set on a
  request that starts as plain http, so the https hop gets WinHTTP's full checks
  and a custom root or `skip_host_name_check` doesn't reach it.
- **libcurl** gets roots as `CURLOPT_CAINFO_BLOB` (7.77+) and the system's own
  bundle named beside it from `curl_version_info` (7.84+); a libcurl that reports
  neither `cainfo` nor `capath` returns `CR_RESULT_NET_UNSUPPORTED` for
  `SYSTEM_AND_ROOTS`. Pins are `CURLOPT_PINNEDPUBLICKEY`, which not every TLS
  library libcurl builds with has. A root that isn't a certificate is only found
  at the first connection (`CR_RESULT_NET_TLS_FAILED`), not at create as on
  the other two.
- **NSURLSession:** a refused certificate cancels the challenge and the delegate
  remembers why; assumed that the task then fails rather than retries. Apple's
  own rules for server certificates (SAN present, validity at most 825 days,
  server-auth usage) still apply to a self-signed certificate given as a root,
  and App Transport Security sits in front of everything.
- **Pins use `SecTrustCopyCertificateChain`** (macOS 12, iOS 15, watchOS 8).
- **The DER walk** that finds a certificate's public key
  (`crnet_certificate_public_key_info`) was checked against `openssl` for an
  RSA and an EC certificate, as an algorithm, in Python - not as the C.

Not there: client certificates, a minimum TLS version, revocation checking, and
any way to read back the certificate a server presented.

## Resolver: written, nothing confirmed

`crnet_resolve_host` is gone (2026-10-08). A lookup is now a `crnet_resolver`:
`crnet_resolver_run` blocks in the system resolver on a thread the caller
supplies, and `crnet_resolver_wait` waits for the answer with a time limit and
an abort on another. Carrottus Net starts no thread; the header's new "Threads"
section says so for the whole module. Implemented in both TCP backend files.
A caller uses it as meant: a thread that only runs the lookup, and a wait with a
time limit on the caller's own.

- **Run once, destroy once, in either order.** The resolver is held twice from
  creation and freed when both have happened. A resolver that is created and
  destroyed without ever being run is leaked, by design of the rule; the header
  says to abort it and run it, which returns at once.
- **Only Windows can stop a lookup** (`GetAddrInfoExW` with
  `GetAddrInfoExCancel`). On Linux and Apple the thread in `run` comes back when
  `getaddrinfo` does, however long the caller stopped waiting ago.
- **Windows, assumed:** that an overlapped `GetAddrInfoExW` signals its event
  after a cancel, so the wait for it that follows always ends; that `NS_ALL`
  matches what `getaddrinfo` consults; and that a non-ASCII host name needs no
  IDN flag.
- **`crnet_instance_get_local_ipv4_addresses` still blocks** in the same resolver with
  no time limit.

## Error detail: written, nothing confirmed

Each object keeps a `crnet_error` (the platform's own number, which numbering
it is in, and the stack's wording where it has some) for its last failure;
`crnet_startup` (now `crnet_instance_create`), `crnet_instance_get_local_ipv4_addresses` and
`crnet_tcp_listener_create` take an `out_error` instead, which changed their
signatures. Not compiled, not run.

- **Not every failure has a number behind it.** Out of memory, a refused
  argument, a response or message over its size limit, and a WebSocket close or
  refused upgrade record nothing by design. So do a few paths where the stack
  gave none: libcurl being unable to apply a TLS option
  (`CR_RESULT_NET_UNSUPPORTED`), and a WinHTTP close frame that couldn't be
  sent because the socket had already gone.
- **`text` is only filled by libcurl and NSError.** errno and Win32 codes are
  left for the caller's own `strerror` / `FormatMessage`.
- **WinHTTP's own certificate complaints** come back as 12175
  (`ERROR_WINHTTP_SECURE_FAILURE`) and no more: which of its checks failed is in
  a `SECURE_FAILURE` status callback this doesn't subscribe to.
- **The getters take no lock.** They rely on the caller reading from the thread
  whose call failed, as the header says.
- **Carrottus Files has the same gap** (`CR_RESULT_GENERAL_FAILURE` for most of
  `errno`). If it wants the same answer, `crnet_error` should move to Carrottus Core
  as one shape for both rather than be copied.

## Wait set: written, nothing confirmed

`crnet_wait_set` lets one thread wait on TCP sockets, listeners and WebSockets
together. It is one file for every platform, `src/net/crnetwaitset.c`: `poll()`
(`WSAPoll` on Windows) over the members' sockets plus a wake socket. Not
compiled, not run.

- **It is `poll()`, not `epoll`/`kqueue`.** Each wait costs time in proportion to
  the members. Fine for hundreds; a set of thousands wants the real thing behind
  the same header.
- **The Windows wake socket** is a UDP socket on 127.0.0.1 sending to itself,
  because `WSAPoll` can't wait on an event or a pipe. `WSAPoll` does report on
  a socket that is also tied to an event by `WSAEventSelect` (every TCP socket
  here is): the wait set part passes on Windows. Still assumed: that the wake
  socket raises no firewall prompt.
- **NSURLSession and WinHTTP WebSockets** have no socket to poll. Adding one
  starts a receive in the background and the stack's callback wakes the set.
  That relies on the callback and `crnet_websocket_wait_detach` taking the same
  lock, so no callback can reach a set that has been destroyed.
- **libcurl's WebSocket** is polled by its descriptor, which doesn't show bytes
  libcurl or the TLS layer has already read. The set names it once after it is
  added, and the header's "drain until `TIMED_OUT`" rule covers the rest.
- **`CRNET_WAIT_FOR_ROOM` is level-triggered** like the `poll()` under it: on a
  connection that isn't backed up, a set asked about room returns at once every
  time. The header says to ask only while there are bytes that wouldn't send.
- **`crnet_wait_set_wake` (2026-10-08)** ends one wait and leaves the set
  usable, which an abort can't: for the thread that waits on a set and is also
  handed work by other threads. It was added for a caller whose thread waits on
  every connection and has to be told when the caller queues something to send.
  It reuses the wake socket and a flag of its own beside `aborted`. A check for
  it is in `tests/crnet_test.c` ("Wait set"), and passes on macOS: a wake made
  beforehand ends the next wait, one from another thread ends a wait with no
  limit, and the set waits again afterwards. Windows' half (the `woken` flag
  beside `WSAPoll`) passes it too (2026-10-14).
- **An object destroyed while still in a set** is the caller's mistake and isn't
  caught; the set would poll a closed descriptor or ask a freed WebSocket.
- **HTTP isn't in it.** An HTTP transfer now has a `_recv` that could be waited
  on, but none of the three stacks hands over a socket for it; it would have to
  notify the set the way the NSURLSession and WinHTTP WebSockets do.

## WebSocket close: made the same everywhere, nothing confirmed

`crnet_websocket_close` used to end the connection at once on Apple and leave
it receiving until the peer answered on Windows and Linux. Since 2026-10-08 it
is the first of those on all three, in the header and in the backends: the close
frame is sent and the socket is finished for this side - `recv` returns
`CR_RESULT_NET_WS_CLOSED` at once, a message that had arrived and wasn't
received is dropped, `send` and a second close fail, and
`crnet_websocket_get_close_code` is 0 for a close this side made. Not
compiled, not run.

- **The peer's answer to our close is never read**, and neither is anything it
  sends after it. A two-way goodbye is the caller's, in messages.
- **Whether the close frame goes out** before a `destroy` that follows straight
  after is not known on any of the three.
- **WinHTTP** is told to shut down its sending and then ignored: its receive
  stays in flight until `destroy` closes the handle. Assumed harmless.
- **libcurl in a wait set:** the set polls the socket's descriptor, which says
  nothing when this side closes, so the set doesn't name a socket for its own
  close the way it does on the other two. The caller made the close and knows.
- **A close that couldn't be sent** leaves the socket broken rather than closed
  on libcurl (`recv` then returns `CR_RESULT_NET_RECV_FAILED`); on
  NSURLSession there is no telling whether it was sent.

## Inconsistent across platforms

- **Several `Set-Cookie` headers can't be read apart**, on any platform now (see
  "Response headers" under "Header only"). Nothing planned needs cookies. If
  something does, the fix is an accessor for cookies alone: `NSHTTPCookie` on
  Apple, whose parser understands NSURLSession's own joining, and the separate
  lines on the other two, read before they are joined.
- **Oversize WebSocket messages** are recognised on Apple by two signs, neither
  confirmed on a device: the receive failing with `NSPOSIXErrorDomain` /
  `EMSGSIZE` (code 40), looked for in the errors nested under the one reported
  as well, or the task's own close code being 1009 when the peer hadn't closed.
  A WebKit bug report (227030) shows that error and that close code for this
  case on iOS. Still to check with a real oversize message: that at least one
  sign appears, and that a 1009 close from the peer - which means our message
  was too big for it - is seen as the peer's (`didCloseWithCode`) before the
  failed receive is, since otherwise it would be taken for the other case.
- **WebSocket support on Linux** is still found out only at runtime
  (`CR_RESULT_NET_UNSUPPORTED` from `crnet_websocket_create`, libcurl older
  than 8.11). `CRNET_EXT_WEBSOCKET` is 1 there: it goes by platform, and the
  header can't see which libcurl carrottus was built against. Making it exact
  means CMake passing the libcurl check through as a definition.

## Still decided for the caller

Carrottus's rule is that it never decides on the caller's behalf. These do:

- The stack adds its own request headers, and which ones differs by platform.

## Looked at and left as it is

- **HTTP and WebSocket look host names up themselves, and TCP doesn't.** This
  was listed under "Still decided for the caller" and is deliberate. TCP takes
  numeric addresses because the system's lookup can't be time-limited or
  interrupted; the stacks' own lookups can, being part of the call that needs
  them. And the stacks need the name itself, for the request and for TLS. The
  one thing lost is choosing which of a name's addresses is used, and only
  libcurl has a setting that would give it back. The header says all this
  under "HTTP and WebSocket" since 2026-10-08; there is no backend work.

- **`crnet_startup` / `crnet_shutdown` were process-wide**, and were left
  so at first, on the argument that an instance handle would be ceremony over
  state that is the platform's and process-wide whatever is passed round. That
  held while Carrottus Net had one caller. It was reversed later the same day, once
  a second caller inside a library came: see "The header is ahead of the
  backends: instances" at the top. Still to confirm when Linux first runs: that
  the libcurl in use counts its global init as its documentation says, which
  several instances now rely on.

## Missing pieces

- **WebSocket:** the opening response's headers, the close reason (only the code
  is kept), sending a ping. The negotiated subprotocol is built (below).
  **Decided 2026-12-16 with you** (card N61, 2 a): the negotiated subprotocol
  first, as a read-only query, `crnet_websocket_get_protocol()` (card S111:
  the subprotocol the server chose, empty for none; no refusal of Carrottus's
  own). A draft beside `crnet.h` owed (tier 1), each stack's source named
  (WinHTTP's `WINHTTP_QUERY_CUSTOM` of `Sec-WebSocket-Protocol`, libcurl's
  header read, NSURLSession's `URLSessionWebSocketTask`'s answer), then built
  and tested on each; `crnet.h:4356`'s known problem goes with it.
  Draft: `prompts/owed_drafts_01_s111_websocket_protocol.md`, in `prompts/owed_drafts.steps`.
  Drafted 2026-12-16: `crnet_websocket_protocol_draft.h`, version 5
  (card S111; record `prompts/owed_drafts_01_s111_record.md`).
  **Approved by you 2026-12-16**, version 5 as written. SHA-256 with
  carriage returns removed (card X23):
  `5ecba742b4c68dd0321cd9b6212ee61fbcd05f4367e404b5822fb7bf8a38d91c`.
  Every session building it checks this first and stops on a mismatch.
  **Built on the Fedora desktop 2026-12-17** (`prompts/owed_builds_01_s111_record.md`):
  `crnet_websocket_get_protocol()` and the [CHANGED] texts in `crnet.h`; the
  join and the cut in `src/crnet.c` (`crnet_header_join()`,
  `crnet_string_out()`); libcurl's half built and run (crnet_test's
  "websocket" part, tests 1 to 7, 9 and 11, ws:// and wss://, Debug and
  Release, ASan, TSan; `cr_noalloc_tests` test 10; `cr_misuse_tests` test
  8). libcurl 8.15.0 makes no refusal of its own: an answer not offered,
  or one with none offered, connects and is handed over. Draft moved to
  `drafts/built/crnet_websocket_protocol_draft.h`.
  **Not verified yet:**
  - WinHTTP (`crnetwinhttp.c`, written, not compiled): the 101's lines by
    `WINHTTP_QUERY_CUSTOM` before the upgrade, through a UTF-16 scratch
    buffer of the instance's allocator. A Windows pass, at your call (X65),
    runs `crnet_test websocket` and records: whether WinHTTP refuses an
    unoffered answer itself (tests 3 and 4: CONNECT_FAILED with 101), what
    it hands over for two lines, an empty line and a byte past 0x7E (test
    5, 6's cut), and test 9's count (one allocation more than libcurl's:
    the scratch).
  - NSURLSession (`crneturlsession.m`, written, not compiled): the
    response's header, copied at didOpenWithProtocol. The Mac's port pass
    runs the same and records: whether `webSocketTask.response` is ever
    unset there (test 1 would read "" for an accepted offer; if so, a
    card), whether it agrees with the delegate's `protocol` argument (a
    temporary log in the delegate for that pass), whether NSURLSession
    refuses an unoffered answer (tests 3 and 4), and Foundation's join
    (test 5). The iOS simulator the same.
  - Test 11 on TSan at the Mac (the NSURLSession publish is the one that
    matters).
- **TLS floor** (card S107, decided 2026-12-16 with you, a′): a struct chained
  onto the HTTP client and WebSocket connect descs (`crnet_tls_desc` is
  frozen) naming TLS 1.2 or 1.3, refused below it on every stack (WinHTTP's
  `WINHTTP_OPTION_SECURE_PROTOCOLS`, libcurl's OpenSSL through an SSL_CTX
  callback, never `CURLOPT_SSLVERSION`, which lowers a system minimum set
  above the floor; over another TLS library the floor is
  `CR_RESULT_NET_UNSUPPORTED` (S113 Q1 a); NSURLSession's
  `tlsMinimumSupportedProtocolVersion`). A draft beside
  `crnet.h` (tier 1) owed, its tests against the test server's TLS listener
  pinned to 1.1 and 1.2. No TLS server in Carrottus Net: the test server's
  is Python's, and a product's test server is its own.
  Draft: `prompts/owed_drafts_02_s107_tls_floor.md`, in `prompts/owed_drafts.steps`.
  `carrottus/crnet_tls_floor_draft.h`, version 8, drafted (card S113;
  record `prompts/owed_drafts_02_s107_record.md`).
  **Approved by you 2026-12-16**, version 8 as written, with S113's
  questions answered as recommended (the record's "For the user"): Q1 a
  (above); Q2 a, WinHTTP's WebSocket under an address policy alone
  returns `CR_RESULT_NET_UNSUPPORTED` with the socket unchanged, fixed in
  this build and listed as a code change for policy callers on Windows;
  Q3 a, libcurl's TLS capability probed at `crnet_http_client_create()`
  with a throwaway easy handle, as `crnet.h` promises, its own listed
  change; Q4 b, no query of the TLS version used until a caller asks;
  Q5 a, WinHTTP's 12157 is `CR_RESULT_NET_TLS_FAILED` for every caller
  (12030 under a floor only), listed as a code change for Windows
  callers. The draft is left as approved: Q5 a's line in its "Each
  stack" and its ABI sentence on codes change at the build. SHA-256 with
  carriage returns removed (card X23):
  `a854f37e76dfcc64e6fbc966a71ba0ee8c5ee23492b0f96bb60d5736799c7985`.
  Every session building it checks this first and stops on a mismatch.
  **Built on the Fedora desktop 2026-12-17** (`prompts/owed_builds_03_s107_record.md`
  in the workspace): `crnet_tls_floor_desc`, `CRNET_TLS_VERSION` and
  `CR_STRUCT_TYPE_NET_TLS_FLOOR_DESC` (3019), the [CHANGED] texts in
  `crnet.h`; one chain walk for the policy and the floor
  (`crnet_desc_chain_find()`), the floor's check after the TLS desc's on
  every stack. libcurl's half built and run (`crnet_test`'s `tls_floor`
  part, tests 1 to 6, 8 and 9, and the runner's three OPENSSL_CONF parts,
  7 and 10; Debug and Release, ASan, TSan). The test server's 1.1
  listeners serve 1.1 here only with `AES128-SHA:@SECLEVEL=0` on their own
  context; libcurl refuses them with or without a floor (Fedora's policy),
  so test 3's floor isn't told apart from the stack's own on Linux. Q3 a:
  libcurl's TLS options are set on a throwaway handle at
  `crnet_http_client_create()`. Draft moved to
  `drafts/built/crnet_tls_floor_draft.h`.
  **Code changes for callers without a floor** (the approval's Q2 a and
  Q5 a; the draft's ABI sentence "for an object without a floor, every
  code [unchanged]" holds but for these two, both on Windows):
  - WinHTTP's ERROR_WINHTTP_SECURE_CHANNEL_ERROR (12157) is
    `CR_RESULT_NET_TLS_FAILED` for every caller (it was the calling part's
    catch-all). 12030 is `CR_RESULT_NET_TLS_FAILED` only under a floor, on
    an https:// or wss:// hop before its request is sent; otherwise as
    before. (The draft's "Each stack" line said 12157 under a floor only.)
  - WinHTTP's WebSocket under an address policy whose session WinHTTP
    won't keep out of the process-wide pool returns
    `CR_RESULT_NET_UNSUPPORTED` with the socket unchanged (was
    `CR_RESULT_NET_CONNECT_FAILED`, the socket spent): the session is now
    made before the socket counts as connect-called under a policy or a
    floor.
  **Not verified yet:**
  - WinHTTP (`crnetwinhttp.c`, written, not compiled): the registry's
    `DefaultSecureProtocols`, else `WinHttpQueryOption` of
    `WINHTTP_OPTION_SECURE_PROTOCOLS` (whether WinHTTP answers that query
    at all is unknown), narrowed to the floor and to Schannel's
    `SECPKG_ATTR_SUPPORTED_PROTOCOLS` on an `SCH_CREDENTIALS` credential
    (`secur32`, `SCHANNEL_USE_BLACKLISTS`, `subauth.h`), then the pool
    switch; the staged 12030; 12157 for all; Q2 a's reorder. A Windows
    pass, at your call (X65), compiles it and runs `crnet_test tls_floor`
    (tests 1 to 6, 8, 9's WinHTTP seams), recording which code a server
    below the floor gives (12030, 12157 or 12175), whether test 3's
    chain-absent half reaches the 1.1 listener (Windows 10), and whether
    test 6 discriminates (the pool).
  - NSURLSession (`crneturlsession.m`, written, not compiled):
    `TLSMinimumSupportedProtocolVersion` in `crnet_apple_configuration()`.
    The Mac's port pass runs `crnet_test tls_floor` (tests 1 to 6 and 8;
    no seams there), on macOS and the iOS simulator, and records whether
    ATS changes any result.
  - A MultiSSL or non-OpenSSL libcurl: untested anywhere (it refuses the
    floor with `CR_RESULT_NET_UNSUPPORTED`).
- **TCP:** keep-alive option, a local address for outgoing connections, a
  local-address query, UDP.
- **TCP abortive close** (noted 2026-11-24 with the user, from the account
  service's step 2 prompt, `prompts/account_service_02_client_critique_record.md`):
  no call ends a connection with a reset (`SO_LINGER` 0 on BSD sockets, the
  same on Winsock), so a caller can't send one on purpose. The Endqueue
  client's account double makes a reset by destroying a connection with
  bytes still unread, which the systems turn into a reset but `crnet.h`
  doesn't promise. A Carrottus draft of its own when a caller needs it (a
  server such as the C mailman); not drafted now.
- **Interfaces:** `crnet_instance_get_local_ipv4_addresses` is IPv4-only, goes through
  the resolver, and doesn't follow the `crnet_<object>_<verb>` pattern. A real
  interface enumeration should replace it.
  **Decided 2026-10-28 with the user (card S9): replaced now** (no caller
  outside carrottus), by an interface listing in Carrottus Net's pattern (such as
  `crnet_interface_enumerate`): per interface its name and index, flags
  (up, loopback, point-to-point), and every address, IPv4 and IPv6, with its
  prefix length; from `getifaddrs` (Apple, Linux) and
  `GetAdaptersAddresses` (Windows), so it never blocks and never touches the
  resolver. It reports; which interface to advertise is the caller's. The
  other missing pieces wait for a caller. Not started; needs Windows and
  Linux runs.
- **Each listed address's kind** (card N39, decided 2026-11-29 with you,
  c): the interface listing gives each address's kind where the system's
  flags say it (macOS's `IN6_IFF_*`, Linux's `IFA_F_*`, Windows'
  `SuffixOrigin`): temporary, deprecated, stable privacy, derived from the
  hardware address (EUI-64), assigned by DHCP, each only where the platform
  says it, never guessed. Which
  addresses to show is the caller's. Draft: `crnet_address_kinds_draft.h`,
  drafted 2026-12-17, for approval (card S119; record
  `prompts/owed_drafts_10_n39_record.md` in the workspace).
  **Approved by you 2026-12-17**, version 5 as written (card S119), its
  questions answered as recommended (the record's "For the user") (Q5 a:
  card N39's (b) stays the lasting rule, the kinds an addition). SHA-256
  with carriage returns removed (card X23):
  `76e2c7d80468e2bf71a228c0c934a716699b2ec2521076ae7267caa515da3af3`.
  Every session building it checks this first and stops on a mismatch.

## Naming and contract leftovers

- `send` is partial on TCP and whole-message on WebSocket.
- End of connection is 0 bytes with `CR_SUCCESS` on TCP and
  `CR_RESULT_NET_WS_CLOSED` on WebSocket.
- Bad arguments return `CR_RESULT_NET_SEND_FAILED` in several places (NULL
  data, a close reason over 123 bytes) rather than an invalid-argument result.
- Result codes say `WS_` where functions say `websocket`.
- `CRNET_WEBSOCKET_MESSAGE` is a type enum without `_TYPE` in its name.
- `crnet_header` is a generic name for something only HTTP and WebSocket use.
- A WebSocket text message handed over in parts can be split in the middle of a
  UTF-8 character.

**Decided 2026-10-28 with the user (card S5):**
- Renamed: `CR_RESULT_CRNET_WS_*` to `CR_RESULT_CRNET_WEBSOCKET_*`,
  `CRNET_WEBSOCKET_MESSAGE` to `CRNET_WEBSOCKET_MESSAGE_TYPE`,
  `crnet_header` to `crnet_http_header`. Every caller renamed in the
  same change, as card X1b's renames were.
- A bad argument (NULL data, a close reason over 123 bytes) returns an
  invalid-argument result, never `CR_RESULT_NET_SEND_FAILED`.
- Each transport keeps its own `send` (partial on TCP, whole messages on
  WebSocket) and its own end of connection (0 bytes on TCP, a result on
  WebSocket), as the protocols are; each object's header states its rule.
- A text message's parts are bytes; reassembling text, characters split
  across parts included, is the caller's, said in the header.
Not started.

## Resumable starts (decided 2026-11-13 with you, a; draft approved 2026-11-13; built on the Mac and on Windows 2026-11-14, on Fedora 2026-11-15)

Raised 2026-11-13 by a caller that may make no thread and advances all
its network work from its own non-blocking update call (the workspace's
threading rule). With `CRNET_NO_WAIT`, `crnet_tcp_socket_connect`,
`crnet_http_transfer_start`, `crnet_websocket_connect` and
`crnet_websocket_send` do nothing ("Time limits"), and a longer limit that
runs out ends the object; and an HTTP transfer can't be in a wait set. So
such a caller can't open a connection, start a request or send a message
without stalling, nor sleep until a transfer has something for it.
Decided with you the same day: Carrottus Net gains resumable starts, as
its own draft (card X21) before anything is built. Every stack is
asynchronous underneath (WinHTTP's async mode and callbacks, NSURLSession's
tasks, libcurl's multi interface and `curl_ws_send`'s partial sends,
non-blocking `connect()`), so this translates, and needs no thread of
Carrottus's own.

The draft: `crnet_resumable_draft.h`, tenth version (the decided shape,
then two critique passes of its own: platform correctness per backend,
P1-P11; misuse and threading, T1-T14; then, after the questions were
decided, seven more at your asking, C3-C9, under "Critique" below).
Compiled after every pass with `clang -fsyntax-only -Wall -Wextra
-Wpedantic` as C11 and C++17, bare and with `-DCARROTTUS_PLATFORM_APPLE=1`:
no warning.

**For you, in short:**
1. A connect, start or WebSocket send that runs out of time - `CRNET_NO_WAIT`
   or any limit - leaves its step going instead of doing nothing or ending
   the object; a later call carries it on (`_connect_continue` for the
   two connects, the next call in the order of use for an HTTP start, the
   next send or a new `crnet_websocket_flush` for a message).
   `CR_RESULT_NET_TIMED_OUT` then always means "not yet; call again".
2. A WebSocket send takes the whole message (copied) or none of it, one
   message in flight at a time, and returns once it is taken; `flush`
   says when it has gone, and is what moves it on libcurl. Close with a
   message in flight sends nothing and says `TIMED_OUT`.
3. HTTP transfers join the wait set (INCOMING, ROOM), a WebSocket is asked
   with `wait_for` like a TCP socket (one listed break), connecting
   sockets are named when their connect has an outcome, and the wait set
   exists on watchOS too.

**Questions** (the draft has each in full; it follows every recommendation):
- Q1. Which time-outs leave the step going: **a, every one** (b: only
  `CRNET_NO_WAIT`).
- Q2. How a connect is carried on: **a, `crnet_tcp_socket_connect_continue`
  and `crnet_websocket_connect_continue`** (b: connect again with a desc
  of which only `timeout_ms` is read; c: recv and send carry it on).
- Q3. Where an HTTP start is carried on: **a, the next call in the order of
  use** (b: start never returns `TIMED_OUT`; c: a `_start_continue`).
- Q4. What a WebSocket send takes: **a, the whole message, copied, one in
  flight** (b: the caller's buffer lent until it has gone; c: a queue).
- Q5. Seeing a message off: **a, `crnet_websocket_flush`** (b: none, the
  next send or close carries it on - a last message never goes on
  libcurl).
- Q6. HTTP transfers in a wait set: **a, yes** (b: the caller polls on a
  timer).
- Q7. A wait set on watchOS: **a, on every platform** (b: behind the TCP and
  WebSocket macros as today).
- Q8. TCP connect too: **a, yes** (b: only the three calls named).
- Q9. libcurl without an asynchronous resolver: **a, the HTTP client and
  WebSocket creates return `CR_RESULT_NET_UNSUPPORTED`** (b: a known
  problem, `CRNET_NO_WAIT` may block in the lookup).
- Q10. A WebSocket's room in a wait set: **a, `crnet_wait_set_add_websocket`
  gains `wait_for`** (b: a second add call; c: ROOM reported unasked).

**Decided with you, 2026-11-13** (one by one; the draft revised once
after the last):
- Q1: a, every time-out leaves the step going; `CR_RESULT_NET_TIMED_OUT`
  always means "not yet; call again", and giving up is the caller's
  abort or destroy.
- Q2: a, `crnet_tcp_socket_connect_continue` and
  `crnet_websocket_connect_continue`, each with a time limit, answering
  success, not yet, or the connect's own failure.
- Q3: a, an HTTP start is carried on by the next call in the order of
  use (send, or receive_response), which finishes the start first.
- Q4: a, a WebSocket send copies the whole message or takes none, one
  message in flight at a time; the caller's buffer is free on return. A
  queue is the caller's policy, not Carrottus'.
- Q5: a, `crnet_websocket_flush` pushes a part-sent message on and
  answers success once it has gone; without it a last message would
  never leave on libcurl.
- Q6: a, HTTP transfers join the wait set (INCOMING, ROOM), so a caller
  sleeping between events needs no timer.
- Q7: a, the wait set exists on every platform, watchOS included (HTTP
  transfers only there).
- Q8: a, TCP connect too, through `crnet_tcp_socket_connect_continue`.
- Q9: a, on a libcurl without `CURL_VERSION_ASYNCHDNS` the HTTP client
  and WebSocket creates return `CR_RESULT_NET_UNSUPPORTED`, so a lookup
  can never stall a no-wait call unseen.
- Q10: a, `crnet_wait_set_add_websocket` gains `wait_for`, as the TCP
  socket's add has it: the one listed break (before 1.0).

Every answer was the recommendation the draft already follows, so its
text needs no revision for them; its header block records the decision.

What a backend can't do as decided, found by the passes: NSURLSession
never says when it has connected, so its HTTP start returns `CR_SUCCESS`
at once (P1; the caller treats both answers as "started"); libcurl moves
a part-sent message only when called again, hence `flush` (P4); libcurl
refuses a new frame while one is unfinished, hence close's `TIMED_OUT`
(P5); a libcurl built with the synchronous resolver blocks in
`curl_multi_perform` (P6, Q9); WSAPoll before Windows 10 2004 doesn't
report a failed non-blocking connect to a wait set (P9, a known problem).

**What was compared:** WinHTTP's asynchronous mode (its completions,
calls from its callback, one outstanding WebSocket send), NSURLSession
(tasks on the session's queue, `sendMessage:completionHandler:`),
libcurl's multi interface (`curl_multi_perform`/`_poll`/`_waitfds`/
`_fdset`/`_timeout`, CONNECT_ONLY 2 through the multi handle,
`curl_ws_send`'s partial sends, `CURL_VERSION_ASYNCHDNS`), non-blocking
`connect()` on POSIX and Winsock; industry practice: poll/epoll/kqueue,
libcurl's own multi model, Rust's futures and wakers, Go's netpoller,
asyncio's write and drain, the browser WebSocket's whole-message send.

**Critique, passes 3-9 (2026-11-13, at your asking: "critique
crnet_resumable_draft.h seven more times")**. Each pass's fixes applied
before the next, each a version of the draft (4-10), marked in it with
its finding's ID; none changes a decided answer.
- **Pass 3, the decided answers (version 4).** Changed: C3.1 the draft's
  questions marked decided, each kept as put; C3.2 this section's
  approval record no longer waits for answers (below); C3.3
  `crnet_websocket_connect` lists `CR_RESULT_OUT_OF_MEMORY`, as
  `_connect_continue` does, and says `CR_RESULT_NET_UNSUPPORTED` never
  comes from the continue; C3.4 a start that returned `TIMED_OUT` counts
  as started for `crnet_wait_set_add_http_transfer`, and a failed
  transfer is refused there, as a failed WebSocket is; C3.5 the ABI list's
  "With Q7 a / Q9 a" made plain; C3.6 Q2-Q10's wording checked against
  every declaration and the plan: consistent. Rejected: NSURLSession's
  `CR_SUCCESS` from start as a breach of Q3 (Q3 a says the caller treats
  both answers as started).
- **Pass 4, each backend against its documentation (version 5).**
  Checked: libcurl's `curl_ws_send`, `curl_multi_waitfds` and
  `CURLOPT_CONNECT_ONLY` pages, WinHTTP's `WinHttpWebSocketSend` and
  `WinHttpWebSocketShutdown`, Winsock's `WSAPoll` (curl.se, learn.microsoft.com,
  read 2026-11-13). Changed: C4.1 libcurl's rest of a frame is what its
  page requires be offered again ("only point to the remaining piece";
  after `CURLE_AGAIN` "retry with the same data and length"); C4.2 a
  connect-only handle stays on its multi handle for the connection's
  life, as `CURLOPT_CONNECT_ONLY` requires; C4.3 `curl_multi_waitfds`
  (8.8.0) may grow between sizing and filling (`CURLM_OUT_OF_MEMORY`), and
  its page pairs it with no timer, so the set retries and asks
  `curl_multi_timeout` itself; C4.4 T5's WinHTTP reason corrected to the
  page's own words (`ERROR_INVALID_OPERATION`: "a close or send is
  pending"); C4.10 a loopback connect may finish inside the call, so a
  `CRNET_NO_WAIT` connect may return `CR_SUCCESS`. Recorded for the build,
  no contract change: C4.5 `WinHttpWebSocketShutdown` may answer
  `ERROR_IO_PENDING`, which today's close takes for a failure; C4.6
  `WSAPoll` reports a failed connect as `POLLHUP | POLLERR | POLLWRNORM`
  only from Windows 10 2004 (P9 confirmed); C4.7 today's
  `WRITE_COMPLETE` handler writes `send_error` without the lock and wakes
  no set; C4.8 an NSURLSession message cancelled by an abort completes
  with `NSURLErrorCancelled`, reported as `ABORTED`; C4.9 libcurl's pong
  behind a part-sent frame: no page says, left to the test (P5).
  Rejected: sending libcurl frames with `CURLWS_OFFSET` (a streamed frame
  is no use when the whole message is in hand).
- **Pass 5, Carrottus's rules (version 6).** Changed: C5.1 the message
  buffer's retention (a socket keeps its largest message's size until
  destroyed) stated on send as a cost the caller carries, and asked
  below (U1); C5.2 a buffer that can't grow is the allocator's refusal:
  nothing recorded, no S10 message; C5.3 Q9's check asks `curl_version_info`
  at each create and keeps nothing; C5.5 `CR_STALE` on every new call, a
  started-transfer factory in the misuse generator; C5.7 the new add's
  checks in `add_tcp_socket`'s order. Checked, nothing to change: C5.4
  S10 (T6 already routes a stack thread's failure through the pending
  slot), C5.6 naming (no caller named; card S5's renames don't touch the
  new names). Rejected: a desc field for the buffer's retention (an API no
  answer asked for; U1 instead).
- **Pass 6, memory and data (version 7).** Changed, written on send:
  C6.1 the buffer is sized at the first message that doesn't fit, never
  at create; C6.2 grown to exactly the message, no growth factor; C6.3
  the old block freed before the new one (nothing is in flight when a
  message is taken), so a socket never holds two; C6.4 libcurl offers the
  caller's bytes first and copies only what wasn't consumed, but grows
  the buffer to the whole message before the first byte, so a failed
  allocation leaves nothing on the wire; C6.5 bytes, alignment 1, freed
  with their capacity; C6.6 a 64 MiB message's cost per backend
  (NSURLSession's copy is Foundation's and not kept); C6.7 a socket's
  added fields, tens of bytes in its own block; C6.8 the wait set's
  libcurl entries grow and stay, so a steady set allocates nothing.
  Rejected: doubling growth (a policy).
- **Pass 7, concurrency and abort (version 8).** Changed: C7.1 a wait on
  a set counts as a call on the whole socket while a member's connect is
  under way (libcurl's set and `_connect_continue` both use its multi
  handle); C7.2 NSURLSession's completion blocks capture the retained
  state, never the socket, so a completion after destroy is safe; C7.3
  WinHTTP's callback-issued `WinHttpReceiveResponse` holds the lock and
  checks the handle against an abort; C7.4-C7.6 the in-flight flag and
  failure written by the completion under the socket's lock, which then
  notifies the set, so send, flush and close see a completion whole; an
  abort during either ends the wait and drops the message. Checked: C7.7
  destroying a set with connecting members, C7.8 a set's abort, C7.9 a
  transfer aborted while in a set (named, then `ABORTED`). Rejected: a
  lock-free in-flight flag (the socket's lock is already taken there).
- **Pass 8, testability and the plan (version 9).** Changed: C8.1 tests
  take `CR_SUCCESS` and `TIMED_OUT` both where a stack may finish at once;
  a TCP connect left going is tested against 192.0.2.1 in the `internet`
  part; C8.2 the "never held" bound is 250 ms against a server that holds
  every answer 1 s (10 ms on loopback was flaky beside another session's
  timings); C8.3 the server's new paths (`/slow-upgrade`, `pause:`,
  `pause-and-ping:`, `/slow-read`); C8.5 T11's overlap checks wait on card
  X3's Debug check, not yet in Carrottus Net; C8.6 each plan step's
  done-criterion (below); C8.7 the two-thread cases under `-tsan`; C8.8
  the part in the iOS simulator. Checked: C8.4 Q9 not reachable on the
  test machines (read, and a build against a libcurl without the threaded
  resolver where one is at hand). Rejected: forcing a pending loopback TCP
  connect with a full backlog (Linux drops, Windows refuses).
- **Pass 9, a final read (version 10).** Changed: C9.1 "why a draft"
  counts the calls right (four and close, plus HTTP send and
  receive_response); C9.2 the ABI list gains what was missing (send and
  receive_response report a start's failures, both adds take a connecting
  socket, `CRNET_WAIT_FOR_ROOM` widened, connect's
  `CR_RESULT_OUT_OF_MEMORY`, `TIMED_OUT`'s comment); C9.3 the draft's
  versions list one line a pass; C9.4 its status line no longer says the
  text "stands as written"; C9.5 no caller named anywhere (checked).

**For the user** (found by the passes; not applied where it would change
an answer, and asked here):
- **U1. Keep the WebSocket message buffer?** Q4 a copies a message; the
  draft (C5.1, C6) keeps the buffer at the largest message's size until
  the socket is destroyed, so a steady stream allocates nothing, and says
  so on send as a cost. a. (Recommended, drafted) Keep it, stated: the
  allocation-free round the workspace holds Carrottus to; a caller with a
  rare large message sends it on a socket of its own. b. Free it once the
  message has gone: an allocation per message on WinHTTP and libcurl,
  which `cr_noalloc_tests` would then report. c. A setting on the connect
  desc: a new field no answer asked for. Not a change to Q4's answer
  either way. **Decided 2026-11-13 with you: a**, as drafted.

**The plan once approved**, each step built and tested before the next,
the new tests seen failing first, `check.sh` clean, `abi.txt` updated
with the break listed, the misuse generator rerun, `CARROTTUS_VERSION_MINOR`
3. **Done for a step (C8.6)** when its backends build with no warning, the
existing `crnet_test` parts pass as changed, the `resumable` part passes
plain, `-asan` and `-tsan` where the platform has them, `cr_misuse_tests`
ten runs in Debug with no failure, and `cr_noalloc_tests`' idle round
counts none of Carrottus's own; step 1 is done when the Mac's step 2 is
(the front end can't be run alone):
**Where it stands (2026-11-15):** steps 1, 2 and 5 built and run on the
Mac, step 3 on Windows and step 4 on Fedora (below, each marked): every
step built and run on its platform, so the client's step 0 is done on
all three. Fedora's run changed the wait set (two hooks added, an
outcome entry polled for what is asked) and `cr_noalloc_tests`' WebSocket
round, both compiled everywhere: **the Mac and Windows rerun**
`cr_noalloc_tests` and `crnet_test` (plain, Release, and their sanitizer
presets) on those two changes. The locks above carrottus moved on
2026-11-16 ahead of the reruns (the user's call); a rerun that fails is
fixed here and the locks moved again.

1. **Built 2026-11-14 on the Mac** (with step 2: the front end can't run
   alone). Front end and header: `crnet.h` from the approved draft;
   `src/net/crnethttp.c` loses its `CRNET_NO_WAIT` early return and keeps
   a started transfer on a time-out; `crnetshared.h`'s backend contract
   (a start may return with the request under way; send and
   receive_response finish it first) and the wait set's member hooks for
   an HTTP transfer (attach, detach, ready; for libcurl, descriptors and a
   timer); `src/net/crnetwaitset.c` takes HTTP members, asks `wait_for` of
   a WebSocket, names connecting sockets, and is built on every platform.
   As built: every declaration under its real name with the draft's
   contract text (`_as_changed` gone), carrottus 0.3.0. The wait set asks
   each member before every poll what to poll for it and what it is ready
   with already (`crnet_wait_poll_add`, `crnet_wait_poll_timer`, a
   `_wait_prepare` per kind; a TCP socket reports its state,
   `crnet_tcp_socket_wait_state`): the shape libcurl's changing
   descriptors and timer need, and NSURLSession's and WinHTTP's answers
   from their callbacks fit in it too (`../claude_made_decisions.md`,
   2026-11-14). `./check.sh --update-abi`: the one break,
   `crnet_wait_set_add_websocket` gaining `uint32_t wait_for`, and the
   five added calls; the behaviour changes are the draft's "ABI" list.
2. **Built and run 2026-11-14 on the Mac** (M5 Pro, macOS 27, Xcode 27.2's
   clang). The Mac (NSURLSession, BSD sockets): connect left going (no cancel on a
   time-out), `connect_continue` on the condition; send's one message in
   flight with its completion recorded on the retained state and the set
   notified (C7.2); flush, an abort's `NSURLErrorCancelled` as `ABORTED`
   (C4.8); close's `TIMED_OUT`; transfers notify their set from the
   delegate and the body stream; the test server's new paths (C8.3). `macos-metal` Debug, Release, `-asan`, `-tsan`; the iOS
   simulator. What the run found about NSURLSession: a message is "gone"
   (its completion called) once Network.framework's connection has taken
   it, not once the peer reads it - a 64 MiB message against a server
   that had stopped reading was in flight about 35 ms more after it was
   taken (5 ms to copy), and a flush waiting forever on it had returned
   before an abort 300 ms later. That is the contract's "handed to the
   connection"; the tests take either and put the time on record. An
   HTTP start returns `CR_SUCCESS` at once whatever the limit (P1). The
   BSD sockets file is Linux's too: written here, first compiled there in
   step 4.
3. **Built and run 2026-11-14 on Windows** (`prompts/crnet_resumable_windows.md`).
   Windows (WinHTTP, Winsock): `WinHttpReceiveResponse` issued from the
   callback under the lock (C7.3); `connect_continue` completing the
   upgrade; the socket's own message buffer, freed after `HANDLE_CLOSING`;
   `WRITE_COMPLETE` and its failure under the lock, notifying the set
   (C4.7); close taking `ERROR_IO_PENDING` from `WinHttpWebSocketShutdown`
   as begun (C4.5); start's wait split so a time-out leaves the request
   going; Winsock's `connect_continue`.
   `windows-d3d12` and `-vulkan`, Debug, Release, `-asan`.
   As built: Winsock reads a connect's outcome from FD_CONNECT's own code
   (SO_ERROR only where Winsock couldn't be asked); a transfer's step
   event is manual-reset, so the set's prepare looks without taking it,
   and a lock of the transfer's own guards its set; the WebSocket opening
   keeps its stage and whether its outcome was returned, its event set
   once; a send that fails as it is issued is the message's failure. No
   change to `crnet.h`, the front end or the tests: the Mac's reading of
   the contract held here. The choices are in `../claude_made_decisions.md`
   (2026-11-14, Windows); figures in "The Windows run, 2026-11-14" below.
4. **Built and run 2026-11-15 on Fedora** (`prompts/crnet_resumable_fedora.md`).
   Fedora (libcurl, BSD sockets): `crnet_curl_run` split into begin and
   drive (`crnet_curl_drive`; the connect-only handle added once and kept
   on the multi handle for the connection's life); the opening's end kept
   on the socket (`opening_done`, `opening_code`) and returned once
   (`outcome_taken`); an HTTP start that runs out of time leaves the
   transfer on the multi handle (`start_pending`), carried on first by send
   and receive_response (`crnet_curl_http_carry_start`); the unsent rest
   of a frame kept in the socket's buffer (grown to exactly the message
   before its first byte is offered, the caller's bytes offered first) and
   pushed by send, flush and recv's own close frames
   (`crnet_curl_carry_on`); the transfer's and the opening's descriptors
   from `curl_multi_waitfds` and `curl_multi_timeout` given to the set
   (`crnet_curl_wait_multi`, its array grown and kept), `curl_multi_fdset`
   before 8.8 (written, not compiled: 8.18 here); the `ASYNCHDNS` refusal
   (Q9). `linux-vulkan`, Debug, Release, `-asan`, `-tsan`, GCC and clang.
   As built, two changes outside libcurl's file, both inside the
   contract (`../claude_made_decisions.md`, 2026-11-15):
   - **The wait set:** an `outcome` entry is polled for what `incoming`
     and `room` ask (writable when neither: the TCP connect, the Mac and
     Windows unchanged), and two hooks: `crnet_wait_poll_wake` /
     `_wake_after`, descriptors and a time that only have the set ask
     the members again, and `crnet_wait_poll_out_of_memory`. libcurl's
     opening is carried on one pass in its prepare (a wait is a call on
     the whole socket while it opens, C7.1) and hands its descriptors over
     as wake entries, so the set names it only once the opening has an
     outcome, as `crnet.h` promises; without that a wss opening was named
     for each round of its TLS handshake.
   - **`cr_noalloc_tests`' WebSocket round** drives the client's opening
     with `connect_continue(CRNET_NO_WAIT)` between its server's 1 ms
     waits: on libcurl the opening moves only inside a call, and the test
     has one thread, so it deadlocked (the server waiting for an upgrade
     request nobody drove).
   No change to `crnet.h`; the shape the Mac and Windows read held.
   Figures in "The Fedora run, 2026-11-15" below.
5. **On the Mac, 2026-11-14:** built first, and seen not to compile
   against the library before it changed (the five calls missing, the
   WebSocket's add without `wait_for`). `crnet_test` extended on each (the draft's "Tests"): a new `resumable`
   part - every step driven to its end with `CRNET_NO_WAIT` only, the
   thread sleeping in `crnet_wait_set_wait` between calls and never held
   in a call past a measured bound; refusals, a turned-away certificate and
   a refused upgrade reported by the continuing call; a longer limit that
   runs out leaving the object usable; a 64 MiB message taken at once, the
   next refused until flushed, both echoed whole and in order; close with
   a message in flight; the caller's buffer overwritten after send; a ping
   during a part-sent frame; aborts from another thread during each step;
   HTTP transfers, connecting sockets and a WebSocket's room in a wait set;
   continue without a connect, after an outcome, and twice - plus the
   existing parts changed where they asserted "does nothing" (`tcp`'s
   connect with `CRNET_NO_WAIT`, `http`'s start with `CRNET_NO_WAIT`). The
   test server gains a slow-reading WebSocket path, so that a message
   stays in flight. `cr_misuse_tests` takes the five new calls;
   `cr_noalloc_tests`' idle round sends and flushes a message a frame.
   As built on the Mac: the `resumable` part (121 checks), the `tcp` and
   `http` parts' "does nothing" cases turned into "begins it", the
   `websocket` part's add with `wait_for`, and the `internet` part's TCP
   connect to 192.0.2.1 left going, continued and aborted (written, not
   run here: it needs the internet and was not asked for). The test
   server's `/sink` path was added beside the draft's four: a burst of
   messages to `/echo` deadlocks on its own echoes, which nobody reads
   while the burst is sent, so the burst goes to a path that checks each
   message and reports. `cr_noalloc_tests` opens a WebSocket against a
   server of its own over Carrottus Net's TCP (the handshake's SHA-1 in
   the test) and sends and flushes a message a round with
   `CRNET_NO_WAIT`. The misuse generator's destroyed transfer is a
   started one (C5.5). The overlap checks (T11) wait for card X3's Debug
   check in Carrottus Net, not built; the two-thread cases ran under
   TSan. Figures in "The Mac run, 2026-11-14" below.

**Approval record:**
- 2026-11-13: written (version 1), two critique passes (P, T: version
  3); Q1-Q10 decided with you, every one as recommended; seven more
  passes at your request (3 to 9: version 10); U1 decided a.
- **Approved by you 2026-11-13** ("yes"): `crnet_resumable_draft.h`
  version 10, SHA-256 with carriage returns removed (card X23)
  `e61e52f8c76a070e8f578923621de418d71bce076cf7f27c54f2a6928e5d3369`. Every session building the plan checks it first and stops on a
  mismatch; the draft stays as the record.

**The Mac run, 2026-11-14** (`prompts/crnet_resumable_mac.md`; MacBook
M5 Pro, macOS 27.0.1, Xcode 27.2, Apple clang 21.0.0, Homebrew clang
23.1.4 for the fuzz target). The draft's hash checked first
(`e61e52f8...`, version 10).
- Built with no warning in every configuration below.
- `macos-metal` Debug and Release: 15 ctests each; `crnet_test` 465 of
  465 (every part but `internet`); the `resumable` part 121 of 121, three
  runs in a row in each. Longest call in any no-thread loop: 1 ms, against
  a server holding each answer 1 s (the bound is 250 ms).
- `-asan` and `-tsan` (the test presets' options): 15 ctests each,
  `crnet_test` 465 of 465, `resumable` three runs each, 121 of 121; no
  sanitizer report. The two-thread cases (an abort during each step under
  way, a recv while another thread flushes, a wait on a set while another
  thread sends on a member) ran under TSan.
- The iOS simulator (iPhone 17 Pro, iOS 26.5): `crnet_test` 465 of 465,
  `resumable` three runs, 121 of 121. Built in a fresh folder: the
  workspace's `build-iossimulator-metal` and `build-macos-fuzz` caches
  were made under the repository's old name (`eqdev/spudlib`) and no
  longer configure.
- `cr_misuse_tests` ten runs in Debug: 274 calls with zeroes, 239 with a
  destroyed handle, no failure. `cr_noalloc_tests`, Debug and Release:
  none of Carrottus's own in the idle round or the WebSocket round
  (Foundation's message copy, block and object, about 1.4 a round,
  reported apart).
- `crnet_fuzz_http_head` (its source file changed, its functions not):
  5 minutes on `macos-fuzz` (built in a fresh folder), 6,182,137 inputs, nothing found. The other three targets' sources didn't change; their
  replays pass in the ctest.
- `./check.sh`: the 9 findings it had before the change (8 `dep-locks`,
  the locks' commits behind; 1 `caller-names` in `rabbittus/RBTARCHIVE_TODO.md`)
  and nothing else; `check.sh --update-abi`: the one break listed above.
- What builds on carrottus in the workspace was rebuilt against it and
  passed with no change, once each build folder was configured again (a
  folder configured at 0.2.0 fails `crcore_test`, built inside it); the
  workspace's `ROADMAP.md`, section 12, has the figures.

**The Windows run, 2026-11-14** (`prompts/crnet_resumable_windows.md`;
ThinkPad P1 Gen 5, Windows 11 build 26300, MSVC 14.51.36231 (Visual
Studio 18), Windows SDK 10.0.26100.0). The draft's hash checked first
(`e61e52f8...`, version 10). Before the change carrottus' `windows-d3d12`
Debug build failed only as expected: the hooks and calls the Windows
backends didn't define (unresolved externals) and C4029 on the old
`crnet_websocket_wait_attach`.
- Built with no warning in every configuration below.
- `windows-d3d12` and `windows-vulkan`, Debug and Release: 15 ctests each
  (the fuzz targets' replays among them); `crnet_test` 462 of 462 (every
  part but `internet`); the `resumable` part 118 of 118, three runs in a
  row in each. The Mac's 121 less three: the loopback TCP connect finished
  inside the call every time, so the checks on a socket still connecting
  weren't reached; the refused connect was left going, named by the set
  (WSAPoll on Windows past 2004, P9) and reported by `connect_continue`.
  Longest call in any no-thread loop, in every run: 16 ms (a WebSocket
  connect or send; one tick of the system's clock), against a bound of
  250 ms.
- `internet` (`windows-d3d12`, Debug): 25 of 25, the TCP connect to
  192.0.2.1 left going with `CRNET_NO_WAIT`, continued and aborted.
- `-asan` (both, from a developer prompt, the test presets' options): 15
  ctests each, `crnet_test` 462 of 462, `resumable` three runs each, 118
  of 118, `cr_misuse_tests` ten runs each; no sanitizer report, a destroy
  straight after an abort with a 64 MiB message in flight included.
- `cr_misuse_tests` ten runs in Debug on each preset: 258 calls with a
  destroyed handle, no failure. `cr_noalloc_tests`, Debug and Release:
  none of Carrottus's own in the idle round or the WebSocket round
  (WinHTTP's `webio.dll` and `websocket.dll`, 2 a round, reported apart);
  the message buffer grows once, at the first message.
- What WinHTTP does unlike NSURLSession: a message is gone when
  `WRITE_COMPLETE` comes, once its bytes are on the connection. The 64 MiB
  message against a server that stopped reading for 1.5 s took 47 ms to
  take and stayed in flight 3.1 to 3.4 s more in every run (the Mac:
  about 35 ms), so the aborted flush is a real abort here: `ABORTED` at
  about 300 ms each time.
- `crnetwinhttphead.h` and the raw-header split didn't change, so
  `crnet_fuzz_http_head` wasn't run on `windows-fuzz`; its replays pass.
- `./check.sh`: every check passed, `abi` unchanged; its notes only (the
  locks can't name an uncommitted carrottus; `mutable-globals` entries for
  symbols not built on Windows).
- What builds on carrottus: see `../ROADMAP.md`, section 12.

**The Fedora run, 2026-11-15** (`prompts/crnet_resumable_fedora.md`;
ThinkPad P1 Gen 5, Fedora 44, kernel 6.19.10-300.fc44, GCC 16.2.1, clang
22.1.8, libcurl 8.18.0 (`libcurl-devel-8.18.0-14.fc44`: AsynchDNS,
threadsafe, ws and wss), Python 3.14.10, OpenSSL 3.5.9). The draft's hash
checked first (`e61e52f8...`, version 10). Before the change carrottus'
`linux-vulkan` Debug build failed only in `crnetcurl.c` (the old
`crnet_websocket_wait_attach`'s conflicting type); the BSD sockets file,
the Mac's, compiled here for the first time, unchanged and with no
warning.
- Built with no warning in every configuration below.
- `linux-vulkan` Debug and Release: 15 ctests each; `crnet_test` 457 of
  457 (every part but `internet`); the `resumable` part 115 of 115,
  three runs in a row in each. The Mac's 121 less six: the loopback TCP
  connect finished inside the call (three checks on a socket still
  connecting, as on Windows), the sized POST's body never backed up
  against the slow reader (the ROOM check behind it), and two more not
  told apart (the Mac's log isn't here to compare). Longest call in any no-thread loop: 5 ms in Release, 1 ms
  in Debug, against a bound of 250 ms.
- `internet` (Debug): 25 of 25, the TCP connect to 192.0.2.1 left going
  with `CRNET_NO_WAIT` and aborted.
- `-asan` and `-tsan` with GCC, and with clang 22 (`-asan-clang`,
  `-tsan-clang`, `ASAN_SYMBOLIZER_PATH=/usr/bin/addr2line` and
  `external_symbolizer_path` in `TSAN_OPTIONS`), the test presets'
  options: 15 ctests each, `crnet_test` 457 of 457, `resumable` three
  runs each, 115 of 115; no sanitizer report. Longest no-thread call
  7 ms under ASan, 13 ms under TSan.
- `cr_misuse_tests` ten runs in Debug: 285 calls with zeroes, 244 with a
  destroyed handle, no failure. `cr_noalloc_tests`, Debug and Release:
  none of Carrottus's own, and none apart, in the idle round or the
  WebSocket round.
- What libcurl does unlike the other stacks: `curl_ws_send` takes as
  much of a message as the connection will at once, masking it a byte at
  a time (libcurl's own `ws_enc_write_payload`, "not the most performant
  way"), so the 64 MiB message's send with `CRNET_NO_WAIT` took 253 ms in
  Release (436 to 475 ms under ASan, 1.1 to 1.4 s under TSan), 2.6 MB
  of it consumed and the rest copied in 19 ms: work, never a wait. A
  message is gone once libcurl has handed its last bytes to the socket;
  against a server that stopped reading for 1.5 s the 64 MiB message
  stayed in flight about 1.25 s more in Release, so the aborted flush is
  a real abort here (`ABORTED` at 301 ms). A ping during a part-sent
  frame (`pause-and-ping:`) didn't break the frame: libcurl holds its
  pong until the frame has gone (C4.9; libcurl 8.18's `lib/ws.c` read
  the same way). After `CURLE_AGAIN` nothing was consumed, and a part
  consumed is `CURLE_OK` with its count (C4.1, as `ws_enc_send` has it).
- Q9: not reachable on Fedora's libcurl (it has AsynchDNS); checked by
  reading. No libcurl built with `--disable-threaded-resolver` was at
  hand, so the refusal hasn't run.
- `crnet_fuzz_http_head`: libcurl's header handling didn't change, so not
  run on `linux-fuzz`; its replays pass in the ctest.
- `./check.sh` (rerun 2026-11-16, after the pull): nothing of this
  work's. The lock and `caller-names` findings it gives are outside this
  repository's code (`../ROADMAP.md`, section 12); `abi` unchanged;
  `alloc-trace-copies` passes, every copy of `alloctrace.h` carrying its
  `dladdr` fix.
- **Run again 2026-11-16 after the pull** (carrottus 0.4.0, card S33's
  image sizes beside this work; every folder configured again):
  `linux-vulkan` Debug and Release, `-asan` and `-tsan` with GCC and with
  clang: 15 ctests each, `crnet_test` 457 of 457, `resumable` 115 of 115
  three runs each, no warning, no sanitizer report; `internet` 25 of 25;
  `cr_misuse_tests` ten runs, no failure; `cr_noalloc_tests` none of
  Carrottus's own in Debug and Release.
- What builds on carrottus: see `../ROADMAP.md`, section 12.

## UDP, local discovery and the interface listing (drafted 2026-11-21)

A caller now exists for three missing pieces (cards X46 and X47, decided
2026-11-21 with the user): one that carries data between devices on a
local network, first for phones and tablets used as controllers and
dashboards. It needs:

- **UDP sockets** (`crnet_udp_draft.h`): non-blocking, in the wait set as
  TCP's objects are; bind, send to an address, receive a datagram with its
  source, the local address; truncation reported. Input sent as
  datagrams at 60 to 120 Hz, where TCP's head-of-line blocking is the
  wrong trade.
- **Local service discovery** (`crnet_discovery_draft.h`): advertise and
  browse over the operating system's own service: Bonjour on Apple,
  DNS-SD on Windows, Avahi on Linux; Android's (NSD, Java only) waits on
  card S47's Net card (the draft's Q1). The caller names the
  service type and every choice; results are events polled from the
  caller's update; no thread. On iOS the caller's app declares
  `NSLocalNetworkUsageDescription` and `NSBonjourServices`.
- **The interface listing** (`crnet_interface_draft.h`): card S9's,
  decided 2026-10-28 ("Missing pieces" above) and not started, written now
  since discovery and binding need it.

Pure translation, as all of Carrottus: no default port, no service type,
no choice of interface. Each draft is for the user's approval (card
X21), with its tests per platform (macOS, Windows, Linux, the iOS
simulator, Android once card S47's platform draft has run). Built first on
the Mac, then Windows and Fedora, as the resumable starts were. Waits on:
the drafts' approval only.

**Drafted 2026-11-21** (version 1 each, every one compiled clean as C11
and C++17 under six platform configurations): BSD sockets and `dns_sd` on
Apple (Network.framework's listener can't advertise a BSD socket's port,
and `dns_sd`'s descriptors fit the wait set with no thread), DNS-SD on
Windows found at run time, Avahi opened by each object at its create (no state between objects). **Android's
discovery is 0** until card S47's Net card settles how Carrottus reaches
Java (NsdManager through JNI with a JavaVM in the instance desc); the
caller's Android app waits on it. The interface listing removes
`crnet_instance_get_local_ipv4_addresses` (called only inside carrottus),
a break for 0.5.0. Each draft ends with its open questions.

### Critique and approval

Critiqued in seven cycles (each library's rules, platform truth,
security, the seams, the callers, failures, performance and threads)
and one read of the whole, on 2026-11-21, each cycle with an independent
reader and three test programs on the Mac (UDP over-size sends,
truncation and port sharing; dns_sd from a poll() loop); the record is
the meta repo's `prompts/remote_drafts_critique_record.md`. Versions
reached: `crnet_interface_draft.h` 7, `crnet_udp_draft.h` 7,
`crnet_discovery_draft.h` 7, every open question answered.

- **Approved by you 2026-11-22** (the meta repo's `prompts/remote_drafts_critique_record.md`, "Approval session (2026-11-22)"): the critique's entries for
  these three (C1.9, C2.1, C2.2 and C2.11, C2.3) approved as decided;
  each object's own open of the system's library kept, with two tests
  added (a create timed with the library loaded and not; the last object
  destroyed and another created, libdbus's unload included), version 8 of
  the discovery draft. SHA-256 with carriage returns removed (card X23):
  - `crnet_interface_draft.h` version 7
    `c5d7d3b0a498a24cb7bb5628e9f752a08bf80436a6c49dbdd1ed7cb11f6415dc`
  - `crnet_udp_draft.h` version 7
    `4a35b7cffe141316755debb342b954cd1accc836bbc4de1a00ce3c647d85e0dd`
  - `crnet_discovery_draft.h` version 8
    `77ffa3b2210fbbee1c1950dd6315046a16c35bf46a44415b0372a958e167f4cf`

  Every session building them checks these first and stops on a
  mismatch; the drafts stay as the record. Their "unconfirmed" marks
  (C2.4 to C2.6, C2.10, C2.12, C2.13) are settled when each part is built
  on its platform.

### Built on the Mac (2026-11-23, carrottus 0.5.0)

By `../prompts/crnet_local_network_mac.md`; the step-by-step record, with
every figure, is the meta repo's `prompts/crnet_local_network_record.md`.
MacBook (Apple M5 Pro), macOS 27.0, Apple clang from Xcode.

**What was built**, each declaration under its real name in `crnet.h`
with the contract text as approved (marks removed):
- The interface listing and addresses: `src/net/crnetinterfaces.c` (the
  front end: every check, the list as one block in its instance's
  quarantine, the sockaddr conversions UDP and discovery share) and
  `backends/posix/crnetifaddrs.c` (getifaddrs; Linux's half written, not
  compiled). `crnet_instance_get_local_ipv4_addresses()` and
  CRNET_MAX_IPV4_STRING_LEN removed.
- UDP sockets: `src/net/crnetudp.c` (front end) and
  `backends/posix/crnetsockets.c` (BSD sockets, beside TCP).
- Service discovery: `src/net/crnetdiscovery.c` (front end: checks, the
  TXT record's wire form, the object and its ring, `_next`'s loop, the
  report calls every backend hands replies to) and
  `backends/apple/crnetdnssd.c` (dns_sd).
- The wait set's UDP socket and three discovery kinds
  (`src/net/crnetwaitset.c`).
- Windows' listing and UDP verbs (`backends/windows/crnetwindowslocal.c`)
  and Windows' and Linux's discovery (`backends/stub/crnetdiscoverystub.c`,
  removed on Fedora) refused with CR_RESULT_NOT_IMPLEMENTED_YET until their
  prompts built them, so carrottus still built there.

**The tests' table.** One row per bullet of each draft's Tests section:
see the record's "Run", "The tests' table". In short: every bullet is run
on the Mac but those that are another platform's (Windows' UP read back
off, BROADCAST on the Wi-Fi adapter, FriendlyName, SIO_UDP_CONNRESET seen
failing first, the libdbus and dnsapi library tests and timing, Avahi's
daemon stopped and restarted, NOT_ANSWERING on Avahi and Windows),
Android's (card S47), or a device's (Local Network privacy, NoAuth for a
type missing from NSBonjourServices: `../prompts/host_revamp_test.md`,
"Carrottus Net: UDP, discovery, interfaces").

**Settled and still owed:**
- **C2.13 settled for macOS:** getifaddrs gives every link-local address
  its scope in sin6_scope_id; none came with it embedded (macOS 27.0).
  The extraction stays for a stack that embeds.
- **Owed to a device app** (`../prompts/host_revamp_test.md`): C2.4 (iOS's
  UDP send buffer), C2.6 (the errno of a send Local Network privacy
  refuses), C2.12 (NoAuth for a type missing from NSBonjourServices). The
  simulator runs on the Mac's kernel and has no such privacy.
- **C2.10** is Windows' (the Windows prompt), **C2.5** Android's (card
  S47).

**What the Mac showed:**
- UDP: the system's send buffer is 9216 bytes, which is Apple's largest
  datagram (9217 is TOO_BIG, errno 40); with 65536 asked, 65507 goes.
  192.0.2.1 is BIND_FAILED, errno 49. SHARED 127.0.0.1 over EXCLUSIVE
  0.0.0.0 binds and takes every datagram to its address, as EXCLUSIVE's
  comment says of Apple. No ICMP error reaches a later receive with no
  option set.
- Discovery: two identical adverts of one host (same name, port and TXT)
  are one service to mDNSResponder, both REGISTERED; a second with
  different records ends with NAME_CONFLICT (dns_sd -65548). The test uses
  different records; the draft's "a second advert of the same name and
  type" holds for different records only (for you, below).
- Discovery: one FOUND per interface the service is on (lo0 and en0
  here), one LOST for each when it goes, after a clean exit and after a
  SIGKILL alike (LOST within about 1.2 s both ways).
- A resolve on any interface (0) looks the host's addresses up on the
  interface that answered first only; resolving on each FOUND's interface
  gives each interface's addresses.

**Settled with you 2026-11-23** ("do what's recommended"), each written
into `crnet.h` as text, no ABI change:
- ACCESS_DENIED: the result's own text stands. `crnet_udp_socket_create()`
  lists it (Android without INTERNET), `_send_to()` and `_recv_from()`
  list it (Android 17's EPERM), never on Apple; BIND_FAILED and
  SEND_FAILED no longer name those cases.
- Threads: the set is woken under the ring's lock, said so in "Threads".
- Conflicts: two identical adverts of one Apple machine are one service,
  said in "Service discovery"; Avahi's and Windows' answers stay their
  prompts' to record.
- dns_sd's codes stay under CR_PLATFORM_ERROR_SOURCE_OTHER ("dns_sd: ...");
  no source of their own unless a later draft asks (Avahi's go the same
  way on Fedora).

The questions as they were put:
- **The UDP draft disagrees with itself over CR_RESULT_NET_ACCESS_DENIED.**
  The result's own text (cycle 6) says Android's EPERM at a send or receive
  is ACCESS_DENIED; `crnet_udp_socket_send_to()`'s and `_recv_from()`'s
  approved texts list that EPERM under SEND_FAILED and don't name
  ACCESS_DENIED. Built as the result's text has it, on Linux only (Apple
  never returns it, as both say); the two calls' texts are as approved.
  Settle which, and the header follows.
- **The Threads text on Windows' callbacks:** the approved sentence has
  crnet_wait_set_notify called after the ring's lock is released. The
  build wakes the set under the lock, which `crnetshared.h`'s "Wait set"
  rule asks of every member that notifies: a remove from the set takes the
  same lock, so it is never followed by a wake of a set the object has
  left, and may be gone. The header leaves the sentence's clause out;
  approve the wording "under the lock", or say otherwise before the
  Windows build.
- **The conflict test's premise** (above): identical adverts aren't a
  conflict to mDNSResponder. Avahi's and Windows' answers are their
  prompts' to record.
- **dns_sd's codes** are recorded under CR_PLATFORM_ERROR_SOURCE_OTHER with
  text "dns_sd: DNSServiceErrorType <n>": crcore.h has no source for them
  (nor for Avahi's). A source of their own is a public change, a draft of
  its own if wanted.

**The wait set's change** (Part 2 of the prompt): drafted as
`crnet_wait_set_draft.h`, for your approval (below, "The wait set's
draft").

### Built on Windows (2026-11-24, carrottus 0.5.0)

By `../prompts/crnet_local_network_windows.md`; the record, with every
figure, is the meta repo's `prompts/crnet_local_network_windows_record.md`.
Windows 11 build 26300, the ThinkPad P1 Gen 5, MSVC 14.51, Windows SDK
10.0.26100.0, LLVM 23 for the fuzz tree.

**What was built** (no public name added or changed; text only in
`crnet.h` and `crcore.h`, below):
- The listing, `backends/windows/crnetwinifaces.c`: GetAdaptersAddresses
  (its buffer from the instance's allocator, grown as it asks) and
  GetIfTable2 for UP, both given back before the return; `iphlpapi`
  linked.
- UDP, in `backends/windows/crnetwindows.c` on TCP's Winsock endpoint
  (one network event by WSAEventSelect, a readable, a writable and an
  abort event); the internal `struct crnet_udp_socket_t` gained `backend`
  for it, `native` the SOCKET the wait set polls. SIO_UDP_CONNRESET and
  SIO_UDP_NETRESET off.
- Discovery, `backends/windows/crnetwindnssd.c`, in place of the stub on
  Windows (Linux keeps it): dnsapi.dll opened by each object; callbacks
  on the system's threads report into the ring and set a `pump` event; a
  destroy waits until the operation's last callback has come and none is
  inside.
- Tests: `crnet_test`'s Windows halves (indexes against
  ConvertInterfaceLuidToIndex; Windows' own discovery cases: a vanished
  instance's silent resolve, 120 destroys among callbacks under a
  watchdog, an abort of `next(CRNET_WAIT_FOREVER)` while callbacks
  arrive), `crnet_discovery_two_process.c`'s Windows half (CreateProcessW
  with an inherited pipe, TerminateProcess), and
  `crnet_discovery_library_test.c` (a process per case: `start`, `timing`,
  `cycles`, `three`, `bare`, `pinned`, and `missing`, a test build of the
  backend whose library name points elsewhere). The discovery ctests take
  one `RESOURCE_LOCK`.
- Fixed on the way: discovery's destroy could free an object a callback
  was still leaving (`crnet_test` crashed once, D3D12 Debug); each callback
  now counts itself in and out, and the destroy waits for the last. And
  discovery's `pump` waits out what WaitForMultipleObjects leaves of a
  limit (it returned at 49 ms of 50).
- Fixed in Mac-written test code: two locals named `small` (a `windows.h`
  macro), `__builtin_popcount` in `crnet_fuzz_ifaddr`, and the test's
  Windows clock (GetTickCount64's 15.6 ms steps made a 50 ms wait read as
  47).

**Run:** `windows-d3d12` and `windows-vulkan`, Debug and Release, no
compiler warning; every ctest passing but `crgpu_objects_test` (the GPU
work's: R32G32B32 copies on D3D12, a crash inside Intel's Vulkan driver;
not this work's, failing the same before it); `crnet_test` 813 of 813
(Debug) and 812 of 812 (Release), every part but `internet`; both `-asan`
presets the same with no report; the new parts 20 times in Release and 5
under ASan at `-j 20`, every run passing; `cr_misuse_tests` ten times on
each backend, 0 failures; the four fuzz targets the Mac added 5 minutes
each, nothing found.

**What Windows showed:**
- The listing: the Wi-Fi adapter's display name "Wi-Fi 2", with
  BROADCAST; loopback has BROADCAST too (Windows lists 127.255.255.255/32
  among its prefixes), mtu 0; every index equal to its Ipv6IfIndex here;
  no link-local scope embedded (C2.13, as on the Mac).
- UDP: buffers 65536 by default; 65507 bytes go, 65508 and 70000 TOO_BIG;
  192.0.2.1 BIND_FAILED (10049); SHARED 0.0.0.0 over EXCLUSIVE 127.0.0.1
  binds, SHARED 127.0.0.1 over EXCLUSIVE 0.0.0.0 is ADDRESS_IN_USE. Seen
  failing first: without SIO_UDP_CONNRESET the receive after a send to a
  closed port is RECV_FAILED (WSAECONNRESET).
- Discovery, which the header's known problems now say: a browse hands
  over every answer and goodbye it hears (FOUND 4 to 26 times for one
  instance, LOST once per goodbye, two after a destroy); a departure was
  never reported while another program churned adverts (four runs of
  four, none in 30 s; alone, always); the conflict case's second advert
  REGISTERED in every run but one, which ended with NAME_CONFLICT; a
  resolve of a vanished instance had no callback in 60 s (no time-out of
  its own: NOT_ANSWERING never came); a resolve's answer has one IPv4
  address and never loopback's; an advert's host is the machine's DNS
  host name with ".local" (`ThinkpadP1Win11.local`), and Windows'
  responder answers for it.
- **C2.10 settled:** DnsServiceResolveCancel always called back, with
  ERROR_CANCELLED, inside the call (15 of 15); when the answer raced the
  cancel, the answer was the last callback. DnsServiceRegisterCancel and
  DnsServiceBrowseCancel also answered inside the call;
  DnsServiceDeRegister answered after it in 30 of 35. A destroy took 0.15
  to 0.9 ms on average, 4.8 ms at most (Debug, 120 among callbacks).
- dnsapi.dll keeps itself loaded once one of its DNS-SD calls has run,
  though freed as often as loaded (a probe with no Carrottus shows it), so
  "the last destroy leaves it closed" can't hold on Windows; a load and
  free with no call made does unload it. dnsapi.dll isn't loaded at a
  process's start or by Winsock's.
- A create, timed in fresh processes (`crnet_discovery_library_test
  timing`, three each): with no other object holding dnsapi.dll (its first
  load) 1.8 to 1.9 ms in Debug, 1.9 to 2.2 ms in Release; with another
  holding it, a mean of 0.31 to 0.35 ms in both. The system's work, not
  the build's.
- `cr_noalloc_tests`: none of ours in UDP's frames and discovery's idle
  reads (one allocation apart a round, Winsock's). Release: a frame of one
  datagram 18.55 us, of sixteen from eight sockets 235.65 us (14.7 us a
  datagram, about 3.4 times the Mac's 4.35; 1.4% of a 60 Hz frame, under
  the draft's 2%, so no batching), discovery's idle round 6.61 us. Debug:
  25.5 us, 269 us and 7.1 us.

**For you:**
- **NOT_ANSWERING on Windows** (a narrowed promise): `crnet.h` said
  Windows' own time-out gives CR_RESULT_NET_SERVICE_NOT_ANSWERING; none
  came, so its text and `crcore.h`'s now say Avahi only, and a Windows
  resolver of a vanished instance stays silent until the caller's limit.
- **The Winsock wait's early end:** WaitForMultipleObjects ended a 50 ms
  wait at 49 ms in discovery's pump, against "Time limits"; the pump now
  waits out the rest on the performance counter. TCP's and UDP's endpoint
  wait (`crnet_win_endpoint_wait`, TCP's code) has the same shape on the
  tick count; UDP's 50-100 ms check passed 20 of 20, so it is left as it
  is. Say whether to give it the same floor (it would change TCP's
  waits).
- **The departure under churn** and the varying conflict are Windows'
  answers, said in the header; a caller that needs a departure for sure
  keeps its own liveness (as it must for a killed peer on any system).

### Built on Fedora (2026-11-25, carrottus 0.5.0)

By `../prompts/crnet_local_network_fedora.md`; the record, with every
figure, is the meta repo's `prompts/crnet_local_network_fedora_record.md`.
Fedora 44 on the ThinkPad P1 Gen 5 (kernel 6.19.10), GCC 16.2.1 and clang
22.1.8, glibc 2.43, Avahi 0.9-rc2 (avahi-daemon running, firewalld's
FedoraWorkstation zone letting mDNS in), libdbus 1.16.4, 20 cores.

**What was built** (no public name added or changed; text only in
`crnet.h`, below):
- The listing and UDP: the Mac's POSIX files compiled with GCC and clang,
  no warning and no change (AF_PACKET's index, SIOCGIFMTU, EACCES and
  EPERM as ACCESS_DENIED all as written).
- Discovery, `backends/linux/crnetavahi.c`, in place of the stub, which is
  removed (no platform compiled it any more: Android's discovery is 0):
  each object opens libavahi-common.so.3 and libavahi-client.so.3 (dlopen,
  RTLD_NODELETE, below), finds its calls into a table of its own, and is
  one AvahiClient made without AVAHI_CLIENT_NO_FAIL over an AvahiPoll of
  its own: its watches and timeouts (the latter absolute on gettimeofday's
  clock, turned into waits) are run by `pump` inside `_next` beside an
  abort pipe, and handed to a wait set (`crnet_wait_poll_add` for the
  D-Bus socket, `crnet_wait_poll_timer` for the earliest timeout, as
  libcurl's are). Frees from inside a dispatch only mark, and are taken
  out once the walk is over; Avahi's own cleanup hands back NULL, taken.
  An advert is an entry group (the front end's TXT record through
  `avahi_string_list_parse`), a browser an AvahiServiceBrowser of every
  protocol, a resolver an AvahiServiceResolver (SERVICE once, at most one
  address a family). Codes under CR_PLATFORM_ERROR_SOURCE_OTHER, "avahi:
  <call>: <avahi_strerror>"; the loader's words under
  CR_PLATFORM_ERROR_SOURCE_DLERROR. `avahi_set_allocator` never called.
- CMake: Avahi's headers only (pkg-config `avahi-client`'s include
  directories, not on Android). `readelf -d`: no NEEDED libavahi or libdbus
  in the library's tests.
- Tests: `crnet_discovery_two_process` on Linux; the library test's Linux
  half (`start`, `timing`, `cycles`, `three`, `missing` as Windows', and
  Avahi's own `txt`, `vanished`, `timer`, `restart`, `stopped`, the last
  two needing `sudo -n systemctl` and skipping 77 without it);
  `crnet_test`'s Linux branch of the wait set's drain; the injected
  out-of-memory loop up to 64 allocations (an Avahi create makes up to
  16); the libdbus suppression (`tests/sanitizers/linux-tsan.supp`) set on
  the discovery tests.
- Found and fixed on the way: Avahi's D-Bus glue calls `timeout_free(NULL)`
  after a refused `timeout_new` (a crash, the frees take NULL now); a
  refusal of the object's allocator inside Avahi comes back as Avahi's or
  libdbus' own failure, so a create failing after one is OUT_OF_MEMORY; a
  resolver's TXT list is in the record's order while
  `avahi_string_list_serialize` writes a list from its tail (Avahi's own
  lists are built by prepending), so the backend writes the wire form
  itself (seen against the bytes on the wire, an mDNS query of a record
  `avahi-publish` made; avahi-browse prints these lists reversed too).

**Run:** `linux-vulkan` with GCC and clang, Debug and Release, no warning,
33 ctests each passing (restart and stopped skipped, 77), `crnet_test`
791 of 791 (Debug) and 790 of 790 (Release), every part but `internet`;
`-asan` and `-tsan` with both compilers the same with no report beyond
the one suppressed (libdbus' lock order); the new tests 20 times in
Release and 5 under each of the four sanitizer builds at `-j 20`, every
run passing; `cr_misuse_tests` ten times, 0 failures; `cr_noalloc_tests`
none of ours (Release: a UDP frame of one datagram 2.72 us, of sixteen
from eight sockets 30.12 us, 1.9 us a datagram; discovery's idle round
over Avahi 1.93 us; Debug 1.52 us); the four fuzz targets 5 minutes each
(`linux-fuzz`, its one configuration Debug; 8.7 to 85 million runs),
nothing found.

**What Fedora showed:**
- The listing equals `ip -o link` and `ip -o addr` (lo 1, 65536; wlp0s20f3
  2, 1500; 127.0.0.1/8, ::1/128, 172.20.2.6/16, fe80::/64 scope 2). C2.13
  for Linux: 0 embedded.
- UDP: buffers 212992 each way by default, 262144 asked gives 524288
  (Linux doubles); 65507 goes, 65508 and 70000 TOO_BIG; 192.0.2.1
  BIND_FAILED (errno 99); both overlaps of SHARED and EXCLUSIVE across
  0.0.0.0 and 127.0.0.1 ADDRESS_IN_USE, as EXCLUSIVE's comment says; a
  send to a closed port succeeds and nothing reaches a receive (no
  IP_RECVERR); a bind of 127.0.0.1:1 (unprivileged ports from 1024) was
  ACCESS_DENIED, errno 13, and is BIND_FAILED since (below).
- Discovery: REGISTERED in 0.8 to 0.9 s; FOUND before REGISTERED (about
  0.14 s), once per interface and protocol (three here), one LOST for
  each; a second advert of one name with other records refused by
  avahi-daemon at the add (AVAHI_ERR_COLLISION, "Local name collision"),
  the create succeeding and its `_next` NAME_CONFLICT; two identical
  adverts both REGISTERED, as on the Mac; a resolve of an instance never
  there or gone is NOT_ANSWERING after avahi-daemon's 5 s; a TXT record of
  1400 bytes resolves over loopback only (it fits no packet of a 1500-byte
  link; avahi-browse alike); an empty record comes back as one zero byte.
- Each object polls one descriptor (its D-Bus socket) and keeps one
  timeout (D-Bus' dispatch); a browser's create makes seven short ones,
  one per blocking round trip. Avahi tells a browser CACHE_EXHAUSTED and
  ALL_FOR_NOW (no event) within about 3 s, and every object's connection
  hears each program joining or leaving the system bus (avahi-client's
  NameOwnerChanged match): a set holding one is then named with nothing to
  hand over, which "a reason to try" allows; the tests check that no such
  naming hands anything over and that nothing spins (13 us of CPU in a
  second of bus churn). Said in `crnet.h`'s known problems.
- **The libraries' lifetime:** with a plain dlopen, each time the last
  object went libdbus was unloaded and the memory its globals hold was
  lost for good (LeakSanitizer: about 3.7 KB, 34 allocations, an unload;
  75 KB over twenty; nothing when the libraries stayed mapped). So both
  are opened RTLD_NODELETE: each object still opens and closes them, and
  the loader keeps them, with libdbus, once the first object has opened
  them, as dnsapi.dll keeps itself on Windows. Neither is mapped at a
  process's start or by an instance.
- A create, in fresh processes (`crnet_discovery_library_test timing`,
  three each): the first 1.8 to 2.8 ms in Debug, 0.9 to 1.4 ms in Release;
  with another object alive, a mean of 0.66 to 1.5 ms in Debug and 0.34 to
  0.45 ms in Release. The daemon's round trips.
- libdbus' own lock order (its global bus lock and a connection's, both
  ways, on one thread, inside `avahi_client_new` and `_free`) is reported
  by TSan with both runtimes: suppressed by module, with its reason.

**The wait set's check** (the record's "Part 2: the scratch check" ported,
glibc's `backtrace`, an HTTP transfer as a seventh kind, 21 members at the
mark, Release): warm-up 12 allocations (the poll's two arrays at the first
wait, 128 bytes each, and their growth to 256 inside a discovery member's
prepare; one 8-byte `curl_waitfd` array per HTTP transfer and per
WebSocket, libcurl's backend's own, counted apart), a fresh set's 4; the
1000 counted rounds of every pass **0** through the instance's allocator,
0 of Carrottus's own by alloctrace. On Linux every kind polls one
descriptor. The draft's owed Linux cells: **UDP socket 1, advert, browser
and resolver 1** (recorded here; the draft stays as approved).

**Settled with you 2026-11-25** ("do what's recommended"):
- **RTLD_NODELETE** stays: each object opens and closes the libraries,
  the loader keeps them; the approval session's "unloaded and loaded
  again" can't hold without losing libdbus' memory at each unload.
- **A privileged port is BIND_FAILED:** EACCES or EPERM at the bind is
  the port refused, not the program refused the network; at `socket()`
  they stay ACCESS_DENIED (Android without INTERNET). Built in
  `crnetsockets.c` (Linux's branch; Apple's results unchanged), seen
  failing first (`crnet_test`'s "udp": ACCESS_DENIED), and
  `crnet_udp_socket_create()`'s BIND_FAILED names it. The send's and
  receive's EPERM stay as written.
- **Empty namings stay:** the wait set's rules allow them; running Avahi
  inside the set's prepare would make a wait a call on the object, a rule
  `crnet.h` would have to add. Not wanted.

**Still yours:** avahi-daemon stopped and restarted
(`crnet_discovery_library_stopped` and `_restart`, 77 here without
`sudo -n`), the cross-machine check, and the Mac compiling
`crnetsockets.c`'s change once: all in `../prompts/host_revamp_test.md`.

### The wait set's draft (2026-11-23, approved the same day)

What the Endqueue client's critique found missing (the meta repo's
`prompts/eqc_v21_critique_record.md`, C4.5 and C5.10), with Pigeonous's
local carrier as a second caller: `crnet_wait_set_draft.h`, version 4.

- **A scratch check of today's code first** (the record's "Part 2: the
  scratch check"): members of every kind churned in and out of one set at
  or below its mark. The members' array never grows below its mark; a
  wait's poll entries grow with the members' descriptors, which change
  with the kinds in a set (a fresh set churned with its kinds swapped
  allocated twice at the same member count).
- **Drafted:** `crnet_wait_set_get_instance()`; `crnet_wait_set_reserve()`
  taking member counts per kind (`crnet_wait_set_reserve_desc`, struct
  type 3016), the set's own memory not growing within it, room the larger
  of two reserves on totals, the set's owner reserving for everything in
  it; the header's "Memory" paragraph with the remove-and-add promise and
  its conditions; carrottus 0.6.0, no break. Compared: the promise alone,
  a reserve (taken), a change of `wait_for` in place.
- **Critiqued in three cycles**, each by an independent reader given the
  files: (1) the library's rules (no caller named; counts per kind, not
  descriptor macros a caller sums; the promise limited to the set's own
  memory; the checks' order), (2) platform truth (figures at most per
  member and owed where not built; libcurl's unbounded; the HTTP client's
  array; the stacks' own allocations in a wait; one member bound), (3) the
  callers' need (two reserves compose as the larger; who reserves; what
  the callers owe themselves).
- **Found and fixed in 0.5.0 on the way** (cycle 2): the poll's two arrays
  checked one capacity and grew one after the other, so a failed second
  growth left them out of step and a Release build could read past
  `infos`. Both capacities are compared now, an entry pushed only when both
  have room; `crnet_test`'s "udp" part refuses the second growth twice and
  waits again.
- **The scratch check on Windows** (2026-11-24, the Windows prompt's
  item 7; the program ported, its allocator wrapper printing each
  allocation's size and its callers' modules): `windows-d3d12` Release,
  the same three passes, 18 members at the mark. Warm-ups: 2 allocations
  (the poll's two arrays, 256 and 128 bytes) at a set's first wait; the
  1000 counted rounds of every pass, the fresh set with kinds swapped
  included: **0** through the instance's allocator and 0 of Carrottus's
  own by alloctrace (1000 apart: Winsock's, one a round). On Windows only
  a TCP socket, a listener and a UDP socket poll a descriptor; a
  WebSocket, an HTTP transfer and the three discovery kinds poll none, so
  a wait's entries stay within the first 16 at this mark. The draft's
  owed Windows cells: **UDP socket 1, advert, browser and resolver 0**
  (recorded here and in the record; the draft stays as approved).
- **Approved by you 2026-11-23** (version 4, its header line then made
  "APPROVED"). SHA-256 with carriage returns removed (card X23):
  `46fed3bd707d8ec0078a6bdadf834503fc18c13ae21b42552431e48fc732c5c0`. Every session building it checks this first and stops on a
  mismatch. Not built yet: its build (carrottus 0.6.0) is its own session,
  after the Windows and Fedora runs of 0.5.0.
  Owed by its callers, not by it: their peak counts per kind in a lent set
  (endqueue_client's and Pigeonous's drafts), and a result for a wait that
  runs out of memory in `pgn_instance_wait()`.

## Order to do it in

0. Compiled on macOS (2026-10-08), Linux and Windows with MSVC (2026-10-14).
1. The test program passes on macOS (2026-10-08; see "First run on macOS"),
   Linux and Windows (2026-10-14; see "First run on Windows").
   Off the loopback interface: the opt-in `internet` part, a public HTTPS
   and `wss://` server and a host that never answers, passes on macOS
   (2026-10-22). Next: the same on Windows and Linux. See "Not covered by
   the run".
2. Print each object's `_get_error` from that test program wherever a call
   fails, and check the numbers are the ones the platform documents - the
   assumed `EMSGSIZE` for an oversize WebSocket message on Apple among them.
3. Run the TLS desc against a server with a private root, one with a
   self-signed certificate, and one whose pin doesn't match, on each platform.
4. ~~Compile and run on Windows and Linux.~~ Done 2026-10-14.

## TCP addresses as `crnet_address` (card N26, decided 2026-11-25 with you; draft approved 2026-11-25; built on the Mac 2026-11-26, Windows and Fedora 2026-11-27; the locks moved 2026-11-27)

**Why:** a link-local IPv6 address (fe80::/10) means something only with
its interface, and Carrottus Net's TCP took and gave addresses as numeric
text, which carries no scope portably (`crnet_address_from_string()`
refuses a '%', since each platform reads "fe80::1%en0" its own way). UDP,
the interface listing and discovery already used `crnet_address`, whose
`scope_id` is sin6_scope_id. Found by a caller (the meta repo's
`ROADMAP.md`, section 12, names it): a caller could neither dial a
link-local address it learnt over UDP, discovery or a QR, nor answer a
TCP peer's link-local source over UDP.

**Decided (card N26, 2026-11-25): replace the text.** TCP takes and gives
`crnet_address`, the strings go: `crnet_tcp_socket_connect_desc::to`,
`crnet_tcp_listener_desc::local`, and `crnet_tcp_socket_get_peer_address()`
filling a `crnet_address`. One address model for TCP, UDP and discovery.
A break, before 1.0 allowed in a minor version and listed against
`abi.txt`. Its callers change in the same change (listed, file by file,
in the draft and in the meta repo's
`prompts/crnet_tcp_address_build_record.md`) and their locks after it
(`./check.sh --update-locks`, card X25).

**Drafted 2026-11-25** (`crnet_tcp_address_draft.h`, version 6, five
critique cycles, findings T1.1 to T5.13; `../prompts/crnet_tcp_address_draft_record.md`
has the Mac's probes of BSD sockets with scopes).

- **Approved by you 2026-11-25** (cards N34 to N37, each a, as
  recommended): version 6 as written, its header line then made
  "APPROVED". **N35:** Part B in the same break (the resolver hands over
  `crnet_address`, a '%' in a host refused). **N36:** the same scope rule
  for UDP, below. **N37:** `CR_RESULT_NET_INVALID_SCOPE` as drafted.
  SHA-256 with carriage returns removed (card X23):
  `62825609cb9c5e729fd6286b4e121d426232afa0f7ee4f94cd841e2e667acb25`.
  Every session building it checks this first and stops on a mismatch.
- **Built on the Mac 2026-11-26** (the MacBook, Apple M5 Pro, macOS
  27.0.1, Xcode 27.2, unattended; `../prompts/crnet_tcp_address_build_mac.md`,
  its record `../prompts/crnet_tcp_address_build_record.md`, which has every
  figure). The draft's hash checked first (the "Built on" line left out).
  **Version 0.6.0** (no tag existed; the wait set's reserve, approved and
  not built, shares it). What was built:
  - `crnet.h` and `crcore.h` as the draft gives them;
    `crnet_tcp_address_check()` and `crnet_tcp_peer_from_sockaddr()` in
    `src/net/crnetinterfaces.c`, the Zone mask under
    `CARROTTUS_PLATFORM_WIN32`; both backends translate through
    `crnet_sockaddr_from_address()`, getaddrinfo off the TCP paths; Part B
    in both resolvers. **The Windows backend is written, not compiled**
    (checked only with `clang -fsyntax-only` against mingw-w64's headers).
  - `./check.sh --update-abi carrottus`: the draft's breaks, line for line.
  - Step 0, the text form against today's code, before any change: a
    mapped address, 0.0.0.0, ::, "::1%1" and "fe80::1%268435457" (cut to
    scope 1) all connected; a link-local peer read back lost its scope;
    one connect allocated 7 of getaddrinfo's. Now each is refused by the
    rule, the peer keeps its scope, and a traced connect allocates nothing,
    the platform's included.
  - Tests: `crnet_address_rule_test` (new, 91 checks), `crnet_test`'s part
    `tcp_addresses` (new, 190 on the Mac), every TCP use in `crnet_test`
    moved, `crcore_test`, `cr_noalloc_tests`, the misuse tests regenerated
    (two new stale lines), the ifaddr fuzz target's oracle and two seeds.
  - Run: `macos-metal` Debug and Release, `-asan`, `-tsan` (25 ctests
    each, `crnet_test` 1069 or 1070 of as many, `internet` 27 of 27, no
    sanitizer report), the new tests 20 times in Release and 5 under each
    sanitizer, the iOS simulator, two fuzz targets 5 minutes each. Every
    up interface with an fe80:: address tried (lo0 asserted; en0, llw0 and
    bridge100 connect to themselves; awdl0 and the utuns time out, the
    system's answer); no errno outside the draft's set.
  - What the build settled where the draft left it open is in
    `../claude_made_decisions.md` (2026-11-26) for review; among it one
    text change against the draft's layout: connect's and the peer
    getter's two `CR_RESULT_NET_INVALID_TCP_SOCKET` lines are one
    `@retval` each, naming both cases and where the second is checked,
    since doxygen refuses two of one value.
- **Built on Windows 2026-11-26 to 27** (the ThinkPad P1 Gen 5, Windows 11
  build 26300, MSVC 14.51.36231, SDK 10.0.26100.0, unattended;
  `../prompts/crnet_tcp_address_build_windows.md`, its record
  `../prompts/crnet_tcp_address_build_windows_record.md`, which has every
  figure). The draft's hash checked first.
  - **The Mac-written Windows backend compiled as written:** no error, no
    warning, no fix (`windows-d3d12` and `windows-vulkan`, Debug and
    Release, `-asan`; a scratch `/W4` tree of the library and the five
    test targets, no warning either).
  - **Before the change** (0.5.0 built from a worktree, the text form):
    Windows refused most of what the Mac connected (a mapped address,
    0.0.0.0, ::, "::1%1", 2^28 + 1: WSAEADDRNOTAVAIL), but **chose an
    interface itself for a link-local connect with no scope** (the case
    INVALID_SCOPE closes) and lost the scope of every peer read back;
    one connect allocated 7 of Winsock's, 4 of them GetAddrInfoW's parse.
  - **GetAddrInfoExW and '%'** (`AI_NUMERICHOST`): "fe80::1%41" gives
    sin6_scope_id 41; a FriendlyName, an AdapterName GUID, "nosuch" and an
    empty one are WSAHOST_NOT_FOUND (11001); "fe80::1%268435457" keeps
    0x10000001 whole (Zone 1, Level 1); "2001:db8::1%41" keeps 41 on a
    global address. So the resolver's refusal of '%' (Part B) is what keeps
    its answers one model here too.
  - **The SCOPE_ID Level seen:** 0. A link-local connection's raw
    sin6_scope_id, read through plain Winsock sockets of the test's own on
    both sides (getpeername and getsockname), is 0x00000029: Zone 41, the
    interface's ipv6_index. **The listing against Ipv6IfIndex:**
    GetAdaptersAddresses' own sin6_scope_id is Zone = Ipv6IfIndex, Level
    0, on every adapter (T2.14 agrees).
  - **The system's answers:** an index no interface has (0x0FFFFFFE),
    fe80::1 at 2^28 - 1 and another interface's index are CONNECT_FAILED
    at once (WSAENETUNREACH, 10051; never TIMED_OUT), and LISTEN_FAILED
    at a listener (WSAEADDRNOTAVAIL, 10049).
  - **Tests:** `crnet_address_rule_test` 91 of 91, its Zone mask rows on
    their Windows half; `tcp_addresses` 154 of 154 with
    `CRNET_TEST_REQUIRE_LINK_LOCAL=1` (Ethernet asserted, the only UP
    interface with an fe80:: address; the wrong-interface cases take the
    loopback's index, `tcp_link_locals()` now giving one where no second
    link-local interface does); `crnet_test` 978 of 978 Debug and 977 of
    977 Release on both backends and under `-asan`, `internet` 27 of 27;
    the misuse tests' two stale lines; the two new tests 20 times in
    Release and 5 under `-asan`; `crnet_fuzz_ifaddr` 300 s (22,382,876
    runs, nothing found) and every replay passing. No sanitizer report
    of Carrottus Net's.
  - **Fixed here, within the listener's contract:** the TCP listener's
    WSAEACCES at its bind (below, "Found on the way"), seen failing first.
  - **Held, for you:** `cr_noalloc_tests` (below).
- **Built on Fedora 2026-11-27** (the ThinkPad P1 Gen 5, Fedora 44, kernel
  6.19.10, glibc 2.43, GCC 16.2.1, clang 22.1.8, unattended;
  `../prompts/crnet_tcp_address_build_fedora.md`, its record
  `../prompts/crnet_tcp_address_build_fedora_record.md`, which has every
  figure). The draft's hash checked first.
  - **The BSD sockets file compiled on Linux as the Mac wrote it,** under
    GCC and clang, Debug and Release, `-asan` and `-tsan` of each: no
    error, no warning, no fix. Windows' `tcp_link_locals()` change too.
  - **Before the change** (0.5.0 built from a worktree, the text form):
    as on the Mac, a mapped address, 0.0.0.0, :: and "::1%1" connected and
    a link-local peer read back lost its scope; but "<ll>%268435457"
    failed (ENETUNREACH), glibc keeping 0x10000001 whole, where the Mac's
    cut it to 1 and connected. One traced connect: 1 allocation counted
    as ours, which is glibc's `getaddrinfo` (inside `libc.so.6`, which the
    trace skips as the allocator's module, so it lands on the parse's
    frame); now 0 of ours and 0 apart.
  - **The kernel's answers** (plain sockets, every claim of the draft's
    "BSD sockets, Linux"): confirmed EINVAL for a link-local connect and
    bind with scope 0; ENODEV for a bind with an index no interface has
    (0x0FFFFFFE, 0x0FFFFFFF); a global address's scope ignored at bind
    (EADDRNOTAVAIL) and connect (ENETUNREACH, as with none); :: and
    0.0.0.0 connect to this machine; a mapped destination ENETUNREACH with
    IPV6_V6ONLY 1 and connected with 0 (the default here); multicast
    ENETUNREACH at connect; getpeername's scope the bound device on the
    connector's side and the SYN's interface on a `::` listener's accepted
    socket, which is bound to that device (`SO_BINDTOIFINDEX`: the
    `inet_csk_clone_lock()` step the draft hadn't read). **Not confirmed:**
    a multicast bind (`ff02::1` with a scope, and without) is EINVAL from
    the kernel, not passed: the draft's commentary is wrong there, the
    contract isn't (the front end refuses it first, INVALID_ADDRESS, on
    every system). Not claimed and seen: an index no interface has at
    connect is ENETUNREACH at once; another interface's index is
    EADDRNOTAVAIL at bind and no answer at connect.
  - **glibc's '%'** (`getaddrinfo`, `AI_NUMERICHOST`): a name through the
    interface names ("%enp86s0u1c2" 2, "%lo" 1), a number kept as 32 bits
    ("%99999" 99999, "%268435457" 0x10000001), "%nosuch" and "%" refused
    (EAI_NONAME), and a scope kept on a global address ("2001:db8::1%2"):
    a third reading, unlike Apple's and Windows'. Part B's refusal keeps
    the resolver one model.
  - **Tests:** `crnet_address_rule_test` 91 of 91, the Zone mask rows "as
    given"; `tcp_addresses` 149 of 149 with `CRNET_TEST_REQUIRE_LINK_LOCAL=1`
    (Ethernet `enp86s0u1c2` asserted, Wi-Fi `wlp0s20f3` the other
    interface, both connecting to themselves); the system's answers
    CONNECT_FAILED (ENETUNREACH) for an unknown index and fe80::1 at
    2^28 - 1, TIMED_OUT for another interface's index, LISTEN_FAILED
    (ENODEV; EADDRNOTAVAIL for another interface's); 35 ctests in every
    tree; `crnet_test` 947 of 947 Debug, 946 of 946 Release and under each
    sanitizer, `internet` 29 of 29; the two new tests 20 times in each
    Release and 5 under each sanitizer, every run passing, at most 0.55 s;
    `crnet_fuzz_ifaddr` 301 s (89,733,767 runs, nothing found);
    `cr_noalloc_tests` 0 and 0; the misuse tests' two stale lines; `abi`
    unchanged. No sanitizer report of Carrottus Net's TCP: the one TSan
    report, in a direct run of the `discovery` part, is libdbus' known lock
    order, which `tests/sanitizers/linux-tsan.supp` already holds for the
    ctests.
  - **The callers on Fedora:** each rebuilt against 0.6.0 from the
    workspace and run against its own pre-N26 baseline: nothing N26
    changed failed, and the caller's link-local test passes here. What
    failed is each caller's own (GCC 16's refusals in test files, a
    sanitizer preset's missing suppression, discovery waits, a test's time
    limit, a type name glibc also defines), written up in the meta repo's
    record of the run, not here.
- **The locks moved 2026-11-27** (`../prompts/crnet_tcp_address_build_fedora.md`,
  Part 2): `../check.sh --update-locks` wrote 0.6.0's commit into the
  five locks, the hand-pinned lines kept, and each lock was built as
  locked from GitHub on Fedora; `dep-locks` clean. The record has each
  locked build's suite.
- **Owed:** the caller's own Windows and Fedora prompts for its
  link-local half (built on the Mac 2026-11-27).
- **For you:** the draft itself names the callers (its file-by-file
  list), so `check.sh caller-names` counts 24 lines in
  `crnet_tcp_address_draft.h`; an approved draft is never edited, and
  `check.baseline` already holds one so (the client's). Its entry is in
  `check.baseline` with that reason, for your review.
- **For you, from Windows** (2026-11-27):
  - **`cr_noalloc_tests` fails on Windows, held.** Its traced connect is
    0 of ours, as everywhere, but not 0 of the platform's: the 4
    allocations of the old parse are gone, and what is left, 1 to 3 a run,
    is all under `socket()` inside connect (WahInsertHandleContext, and
    an internal ws2_32 frame its nearest export names WSAAddressToStringA):
    Winsock keeps a user-mode context for each socket, which POSIX
    systems' kernel sockets don't need, and N26 doesn't move the socket's
    creation. The draft's "and none of the platform's either" can't hold
    on Windows as the test is written. Options: (a) on Windows, hold the
    platform's allocations to those under the socket's own creation, by
    attributing each to its nearest frame of ours, a function
    `alloctrace.h` would gain in every library's copy (recommended: it
    keeps the claim that nothing of the address is parsed, and fails if a
    parse comes back); (b) trace from after the socket is made, which
    needs the socket opened before connect, so the family at create (a
    public change); (c) Windows asserts 0 of ours only. The ctest fails on
    every Windows tree until you choose.
  - **An excluded port reads ADDRESS_IN_USE** at a TCP listener now, as at
    UDP's create: Windows refuses a port in its excluded ranges (`netsh
    interface ipv4 show excludedportrange`) with the same WSAEACCES.
  - **`crnet.h`'s overlapping listeners** ("Windows refuses it too", a
    listener on every address beside one on a particular address of the
    same port): Winsock allows both when neither sets
    SO_EXCLUSIVEADDRUSE, in either order, and Carrottus Net's listeners
    set none; it refuses only over an exclusive holder (the probe in the
    Windows record). The text wants correcting to what Winsock does; not
    changed in this build, which kept `crnet.h` as approved.

**Found on the way, not N26's** (cycle 4, T4.11): **done on Windows
2026-11-27.** The TCP listener mapped only WSAEADDRINUSE at its bind, so
WSAEACCES was `CR_RESULT_NET_LISTEN_FAILED`, where UDP's create says
`CR_RESULT_NET_ADDRESS_IN_USE`. A probe first (plain Winsock, every pair
of a holder and a plain bind): a plain bind over an SO_EXCLUSIVEADDRUSE
holder of the same address is WSAEADDRINUSE, as documented, but a plain
bind of a particular address (127.0.0.1, ::1) over an exclusive holder of
the wildcard is WSAEACCES, and so is any bind to a port in the system's
excluded ranges. The test (`crnet_test`'s `tcp`, under `_WIN32`: an
exclusive holder on the wildcard, then a listener on loopback at its
port) failed first with LISTEN_FAILED and WSAEACCES, both families; the
bind now reads WSAEADDRINUSE or WSAEACCES as ADDRESS_IN_USE, and it
passes. `crnet.h` unchanged.

### UDP's scope rule (card N36, decided 2026-11-25 with you, a; not drafted)

UDP's `crnet_udp_socket_send_to()` and `crnet_udp_socket_create()` take
the same scope rule as TCP's calls once N26 is built: a link-local address
without a scope and a scope on any other IPv6 address (or one of 2^28 or
more) refused with `CR_RESULT_NET_INVALID_SCOPE`, through the same shared
check, so one address model holds in full. A change to UDP's approved and
built contract (`crnet_udp_draft.h`, 0.5.0), so a draft first (card X21):
what of TCP's rule UDP takes (UDP has no listener; multicast and mapped
addresses are UDP's own question, a socket being IPv6 only already), its
tests, and its version. Written after N26's build; until then
`CR_RESULT_NET_INVALID_SCOPE`'s and `scope_id`'s comments say the rule is
each call's.

## An HTTP client's address policy and peer address (card S101, decided 2026-12-05 with you; draft approved 2026-12-05, card S103)

A caller fetching URLs it didn't write can't refuse a name that resolves
to loopback, a private or a link-local address (DNS rebinding). K1: a
`crnet_address_policy_desc` chained onto `crnet_http_client_desc` and
`crnet_websocket_connect_desc`, checked on every hop at the latest check
point the caller accepts; K2: `crnet_*_get_peer_address()`.

**Drafted 2026-12-05** (`crnet_http_address_policy_draft.h`, version 8,
seven critique lenses; `../prompts/crnet_http_address_policy_draft_record.md`
has the probes on macOS 27 and every finding).

- **Approved by you 2026-12-05** (card S103, a: Q1 to Q10 each a, as
  recommended): version 8 as written, its header line then made
  "APPROVED". SHA-256 with carriage returns removed (card X23):
  `5812598b1f2fad3242a1f8d20da286c60d09918a2ae4f822d8a6a994b29b98ec`.
  Every session building it checks this first and stops on a mismatch.
- **Built** in a session of its own on the Mac, when the caller that
  needs it asks (card S101 says which). Owed to their platforms, each failing closed until run:
  W1 (Windows: CONNECTION_INFO at SENDING_REQUEST per hop), W2 and W3
  (the iOS simulator: the WebSocket's metrics before the open, their
  order), W4 (watchOS: a first build); on a device, Private Relay, an
  IPv6-only NAT64 network, a denied Local Network prompt.
- **The one behaviour break**, for the build's commit and `abi.txt`'s
  notes: no stack follows a redirect to a scheme other than http(s)
  (`CR_RESULT_NET_UNSUPPORTED`; libcurl followed ftp://).
- **Proposed with it, cards of their own:** a system-proxy query per URL
  (S104) and a NAT64 prefix query, RFC 7050 (S105).
- **Decided 2026-12-16 with you** (card S104, a): the system-proxy query per
  URL is drafted (tier 1) when a caller needs it with the policy (one does,
  before its beta: the meta repo's `DECISIONS.md`, S104). Owed then: a draft beside `crnet.h`,
  each backend's answer (WinHTTP's `WinHttpGetProxyForUrl`, CFNetwork's
  `CFNetworkCopyProxiesForURL` with PAC run asynchronously, Linux's libproxy
  or none), tried against a real proxied network.
  Draft owed on its trigger: before the civil track's vendor beta, written
  against a real proxied network (not in `prompts/owed_drafts.steps`).
- **Decided 2026-12-16 with you** (card S105, a): the NAT64 prefix query
  (the network's own prefix: RFC 7050's `ipv4only.arpa`, Apple's
  `nw_nat64_copy_prefixes`, whatever Linux and Windows offer) is drafted
  (tier 1) after the device pass on an IPv6-only NAT64 network above shows
  a need; watchOS's Q10 waits with it.
  Draft owed on its trigger: after the device pass on an IPv6-only NAT64
  network (not in `prompts/owed_drafts.steps`).
- **Decided 2026-12-08 with you** (card S106, a): T4 takes either of
  Apple's answers for `http://0.0.0.0` and `http://[::]`, no connection
  (macOS) or a BEFORE_END refusal (the iOS simulator). The draft's T4
  line gains it (version 8, amended 2026-12-08); its SHA-256 now
  `288b3e689c4af9f972345c378ce0a00afda0eb22f5bec68f2e9da6bc0e24b4ce`;
  the test changed and the simulator run again by the build's next session:
  done 2026-12-08, 435 of 435 there (`http://0.0.0.0` refused at the end,
  `http://[::]` no connection).

Built on the Mac: 2026-12-08, version 8 (`5812598b1f2fad3242a1f8d20da286c60d09918a2ae4f822d8a6a994b29b98ec`; as amended by S106, `288b3e689c4af9f972345c378ce0a00afda0eb22f5bec68f2e9da6bc0e24b4ce`), 0.7.0 (untagged, so every "Since 0.7.0" stands); NSURLSession run on macOS 27 and in the iOS 27.0 simulator; libcurl written and syntax-checked against curl 8.18.0's headers; WinHTTP written and checked with mingw-w64 14.0.0; Linux and Windows not verified yet, watchOS owed (W4: the touched files syntax-checked for arm64_32, no build).
The record is eqdev's `prompts/crnet_http_address_policy_build_record.md`.

- **How it is built.** `src/net/crnetaddressclass.c` and `.h`: the
  classifier (a table of prefixes, the embedded forms decoded by their
  RFCs' layouts, THIS_MACHINE and ON_LINK against a table the caller of
  it hands in), the policy's rules, the object's copy (through its
  allocator, which the machine's table is read through on Windows), the
  verdict, and the getters' record (`struct crnet_peer_record`). The
  machine's table: `crnet_address_local_read()` in `crnetifaddrs.c`
  (getifaddrs, outside CRNET_EXT_TCP so watchOS has it; Apple's short
  netmask sockaddrs read by sa_len) and `crnetwinifaces.c`
  (GetAdaptersAddresses). The front end (`crnethttp.c`) the instance query
  and the transfer's getters; each backend the earliest point
  (`crnet_http_backend_address_check`, `crnet_websocket_backend_address_check`)
  and its record. `crnet_address_from_string()` and `_to_string()` moved
  out of CRNET_EXT_TCP with their declarations.
  - NSURLSession: `didFinishCollectingMetrics` parsed into hop records
    (remoteAddress cut at '%', the zone by if_nametoindex), judged at the
    body's end in place of it and at the WebSocket's open; a failed task
    keeps its own failure unless a hop's address is refused; a redirect to
    another scheme refused in `willPerformHTTPRedirection` and, for one
    NSURLSession doesn't offer to follow (ftp://), in
    `didReceiveResponse`. Debug seam `crnet_urlsession___testing_edit_metrics`.
  - libcurl: OPENSOCKETFUNCTION under a policy (a refused attempt
    remembered until the hop's PREREQ, so a failure after it is
    ADDRESS_REFUSED), PREREQFUNCTION's check and peer (a link-local
    primary IP's scope from the opensocket records kept on the client),
    `CURLOPT_REDIR_PROTOCOLS_STR "http,https"` on every handle; the
    async-lookup refusal moved after the policy's rules. Debug seams
    `crnet_curl___testing_opensocket_purpose`, `_primary_ip`.
  - WinHTTP: CONNECTING_TO_SERVER's address recorded, SENDING_REQUEST's
    check over WINHTTP_OPTION_CONNECTION_INFO (before the TLS check, so a
    refusal wins), the per-hop flag cleared at REDIRECT and asked at
    REDIRECT and HEADERS_AVAILABLE, a redirect's scheme checked at
    REDIRECT, `WINHTTP_OPTION_DISABLE_GLOBAL_POOLING` on a policy's
    session (its refusal UNSUPPORTED); `winsock2.h` before `winhttp.h`
    for WINHTTP_CONNECTION_INFO. Debug seams
    `crnet_winhttp___testing_skip_next_check`, `_check_count`.
- **Figures (macOS 27, Apple M5 Pro).** `macos-metal` Debug: every ctest
  (29), `crnet_test` 1528 of 1528, `address_policy` 425 of 425 (128 cases,
  T4, T5 and T8 a second time through a wait set). Release: every ctest,
  `address_policy` 384 of 384 (T11's eight seams printed NOT RUN), 20
  runs of it and of T1 and the fuzz replay, none failing; no `___testing_`
  symbol in the Release library. `-asan` and `-tsan`: every ctest,
  `crnet_test` 1527 of 1527, `address_policy` 5 runs each, no report.
  `crnet_fuzz_address_class` 30 minutes (330,483,324 runs against its
  plainer second reading), nothing found. `cr_misuse_tests`: the five new calls with zeroes and
  destroyed handles, no failure. eqc's offline suite on this carrottus,
  13 of 13.
- **The tests' table** (the draft's "Tests", one row a bullet):

  | Bullet | Where | Result on the Mac |
  |---|---|---|
  | The server (::1 listeners, per-listener counts, /redirect-to) | `tests/crnet_test_server.py` | in use by every row below; ws_ended added for T8's close |
  | T1 classes and the check | `crnet_address_class_test` (ctest, 120 s); `crnet_fuzz_address_class` + replay | 1285 of 1285; seen failing 756 against a stub. Teredo's `2001:0:7f00:1::` is LOOPBACK and BROADCAST (its client field 0, inverted, is 255.255.255.255; the table classes both) |
  | T2 off by default | `address_policy` | pass |
  | T3 desc checks, getters, copies, allocator | `address_policy` | pass, HTTP and WebSocket |
  | T4 loopback refused | `address_policy` | pass on macOS; the iOS simulator passes since card S106 (a): `http://0.0.0.0` connects there and is refused at the end (BEFORE_END, request +1, classes LOOPBACK and UNSPECIFIED), `http://[::]` fails with no connection; Linux's rows owed to Fedora |
  | T5 hops | `address_policy` | pass, macOS and the simulator (W3) |
  | T6 the proxy outcome | `address_policy` | pass; libcurl's environment half owed to Fedora |
  | T7 the peer's timing | `address_policy` | pass, fe80::1%lo0's scope lo0's; NSURLSession gives the peer at the end only |
  | T8 WebSocket | `address_policy` | pass, macOS and the simulator (W2, a followed redirect included) |
  | T9 libcurl's next address | `address_policy` | written; owed to Fedora |
  | T10 misuse | `cr_misuse_tests` | pass |
  | T11 seams | `address_policy` | NSURLSession's eight pass in Debug, NOT RUN in Release; WinHTTP's and libcurl's written, owed |
  | T12 the reasons, wait sets, TLS, the instance query, THIS_MACHINE, ON_LINK | `address_policy` | pass; `https://127.0.0.1` with the localhost certificate is TLS_FAILED on NSURLSession (recorded; ADDRESS_REFUSED is libcurl's and WinHTTP's row) |

- **Owed.** W1 (Windows: the WinHTTP half compiled and run, its items in
  the draft's "Owed"); Fedora (libcurl's half compiled and run, T4's
  unspecified hosts, T6's environment, T9, T11's libcurl seams); W4
  (watchOS: a first build); the device rows (Private Relay, an IPv6-only
  NAT64 network, a denied Local Network prompt, a watch relayed through
  its iPhone).
