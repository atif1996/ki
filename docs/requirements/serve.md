<!-- Generated from serve.toml. Do not edit: change that file, then run
     python tools/requirements.py (make genreq). -->

# Serving requirements (KISERVE)

Accepting connections, HTTP/1.1 on them, limits on what clients can use, cancellation, files, and blocking work.
Limits and times are configurable unless a requirement says otherwise.

## Connections

### REQ-KISERVE-001 — Serving

ki shall accept TCP connections on a given address and port and pass each request to the application's handler. It
shall report an address it cannot use, and a router with registration errors, instead of serving. Those include routes
added after the server was made.

**Verification:** test.

### REQ-KISERVE-002 — Persistent connections

When persistent connections are turned on, ki shall serve successive and pipelined requests on one connection,
answering in the order they were sent. Bytes of one request shall never be read as part of another.

**Verification:** test.

### REQ-KISERVE-030 — One request per connection

Unless persistent connections are turned on, ki shall close each connection after its first response, and shall never
act on anything the client sent after that request.

**Verification:** test.

### REQ-KISERVE-003 — Request bodies

A handler shall be able to read a request body as it arrives, sent with a length or chunked, without ki holding the
whole body in memory.

**Verification:** test.

### REQ-KISERVE-004 — Response bodies

A response shall state its length, or be chunked, so that a client can tell a complete response from one cut short.
A response to HEAD, or with status 204 or 304, shall have no body. A response that does not match the length its
handler declared shall be cut short.

**Verification:** test.

### REQ-KISERVE-033 — Content type of a body

A handler shall be able to send a body, whole or in parts, only with a content type that it states, or as plain text. A
response without a body shall get no content type unless its handler set one.

**Verification:** test.

**Notes:** Go guesses a missing type from the body, which can make a page out of what a user uploaded.

### REQ-KISERVE-034 — Starting a body

If the status and headers of a response were already fixed, or the content type does not name a type and subtype,
starting a body shall change nothing, and writing it shall fail and send nothing. Stating the content type of a response
without a body shall fail and change nothing in the same cases.

**Verification:** test.

### REQ-KISERVE-035 — Content type of a request

A handler shall be able to check whether a request's body is declared to be of a given content type. Case and
parameters shall not matter. A missing or malformed declaration shall match no type.

**Verification:** test.

### REQ-KISERVE-036 — Response headers

Handlers and middleware shall be able to read the headers of a response, and to replace them all until they are fixed. A
name may have several values. If a header is invalid, or the headers were already fixed, replacing them shall be refused
and change nothing.

**Verification:** test.

### REQ-KISERVE-037 — Returning a write

A handler shall be able to return a write or flush that it started, without waiting for it to end. A string that the
handler gives up to a write shall be kept until it is sent.

**Verification:** test.

### REQ-KISERVE-005 — 100 Continue

ki shall send `100 Continue`, to a client that waits for it, only when the handler first reads the body.

**Verification:** test.

### REQ-KISERVE-006 — Handler failure

An error returned by a handler shall be answered with its status and message, and its cause given only to the
application. A handler that throws shall end at most its own connection; if nothing was sent, the answer shall be 500
without the exception's text. A failure after part of the response was sent shall never leave the client with what looks
like a complete response, and shall be given to the application unless the client caused it. An error that replaces a
response shall not carry headers that describe that response's content or how long it may be stored. An error that
replaces a response marked `no-store` or `private` shall be marked `no-store`. An application callback that fails while
it is told of a failure shall not affect serving.

**Verification:** test.

### REQ-KISERVE-007 — Several threads

ki shall serve connections from several threads at once, and shall never run two requests of one connection at once.

**Verification:** test.

## What is refused

A refused request is answered and its connection closed.

### REQ-KISERVE-008 — Ambiguous requests

ki shall refuse a request whose end is ambiguous, with 400: one with both `Content-Length` and `Transfer-Encoding`,
more than one of either, an invalid value of either, a folded header line, or malformed chunks. It shall answer a
transfer coding it cannot decode with 501. After a request to upgrade to another protocol, ki shall read no further
request from the connection.

**Verification:** test.

### REQ-KISERVE-009 — Host

ki shall refuse, with 400, a request with a missing, repeated or invalid `Host`.

**Verification:** test.

### REQ-KISERVE-010 — Header limits

ki shall refuse, with 431, a request whose headers exceed a limit in bytes or number. Trailers and chunk extensions
shall count toward the limits.

**Verification:** test.

### REQ-KISERVE-011 — Target limit

ki shall refuse, with 414, a request whose target exceeds a limit.

**Verification:** test.

### REQ-KISERVE-012 — Body limit

Reading a request body past a limit shall fail with an error that is answered with 413 when the handler returns it,
and shall fail before any of the body is read when its `Content-Length` exceeds the limit. A route shall be able to
set a smaller or larger limit than the server's.

**Verification:** test.

### REQ-KISERVE-013 — Any input

No sequence of bytes from a client shall crash the server or cause undefined behavior.

**Verification:** test — the tests under AddressSanitizer and UndefinedBehaviorSanitizer, and fuzzers of the HTTP, range
and date parsers that CI runs on every pull request.

### REQ-KISERVE-031 — Unknown methods

ki shall refuse, with 400, a request whose method it does not know.

**Verification:** test.

### REQ-KISERVE-032 — HTTP version

ki shall refuse, with 505, a request of an HTTP version other than 1.1.

**Verification:** test.

**Notes:** An HTTP/1.0 client cannot always tell a complete response from one cut short.

## Time limits

### REQ-KISERVE-014 — Headers

ki shall close a connection whose request headers do not arrive in full within a time limit.

**Verification:** test.

### REQ-KISERVE-015 — Idle connections

ki shall close a connection that waits for its next request longer than a time limit.

**Verification:** test.

### REQ-KISERVE-016 — Stalled transfers

ki shall cancel a request and close its connection when its body or its response's makes no progress for a time limit.

**Verification:** test.

### REQ-KISERVE-017 — Slow transfers

A transfer that keeps making progress shall not be ended for the time it takes in total, unless the application sets
such a limit. Connection time limits shall not apply to the time a handler works without using the connection.

**Verification:** test.

**Notes:** A client can therefore hold a connection by sending very slowly. An application exposed to that sets a time
limit for each request, or relies on the proxy in front of it. Progress shows in steps:
each 64 KB sent on Windows, and elsewhere whenever the system frees socket buffer space, which can be over 1 MB at a
time. A client must receive that much within the limit.

### REQ-KISERVE-018 — Defaults

Every size limit, and every time limit but the total time of a request, shall be on by default.

**Verification:** test.

## Shutdown and cancellation

### REQ-KISERVE-019 — Graceful shutdown

On shutdown ki shall accept no new connections, close idle ones, and let requests in progress finish until a deadline.

**Verification:** test.

### REQ-KISERVE-020 — Shutdown deadline

At the shutdown's deadline ki shall cancel the remaining handlers, close their connections and report that the
shutdown was not clean.

**Verification:** test.

### REQ-KISERVE-021 — Client gone

When a client disconnects, ki shall cancel its handler, once the request has arrived in full or when the handler next
reads the body. This may fail for a client that sent more after its request.

**Verification:** test.

### REQ-KISERVE-022 — Request context

A request's context shall give its deadline, whether and why it was cancelled, and a stop token that other threads can
check. A time limit around part of a request shall cancel only that part. A cancelled handler shall see a cancellation
error from what it awaits. If the handler lets that error escape as an exception, ki shall treat it as an error the
handler returned.

**Verification:** test.

### REQ-KISERVE-023 — Time limit for a handler

ki shall provide middleware that cancels a handler after a time limit and answers 503 if nothing was sent. The
limit shall also end a response that is still being sent, even to a client that has closed its sending side. A nested
limit shall only bring the deadline forward. The same limit shall be available for every request of a server.

**Verification:** test.

## Files and blocking work

### REQ-KISERVE-024 — Sending a file

ki shall send a file with its length and content type without holding the whole file in memory, reading it on an
executor the application chooses.

**Verification:** test.

### REQ-KISERVE-025 — Serving a folder

ki shall serve the files under a folder, named by what the route's catch-all matched, or by the request's path when the
route has none. It shall never send a file outside the folder, however it is named: with `..`, escapes, backslashes or
symbolic links, including a link that appears during the request. It shall never list a folder.

**Verification:** test.

**Notes:** A hard link in the folder is a file in the folder, so it is sent.

### REQ-KISERVE-038 — Hidden files

When ki serves a folder, it shall answer 404 for a file or folder below it whose name starts with a dot, at any depth
and also when a link leads to it, unless the application allows that name.

**Verification:** test.

**Notes:** Names are allowed one by one, so that allowing `.well-known` does not also publish `.env`.

### REQ-KISERVE-026 — Caching

ki shall send an entity tag and a modification time with each file, and shall answer 304 when the client's copy is
current.

**Verification:** test.

### REQ-KISERVE-027 — Partial content

ki shall answer a request for a single valid range of a file with 206 and that part, and one for a range outside the
file with 416. When the file is no longer the version the client names, ki shall send all of it.

**Verification:** test.

### REQ-KISERVE-028 — Files that fail or change

If a file cannot be read to its end, or its size or modification time changes while it is sent, the client shall never
receive what looks like a complete response.

**Verification:** test.

### REQ-KISERVE-029 — Blocking work

A handler shall be able to run blocking work on an `asio::thread_pool` and wait for its result while other requests are
served. A cancelled handler shall not end before work it started has stopped using its request.

**Verification:** test.

## Identifying and logging requests

### REQ-KISERVE-039 — Address of the connected client

ki shall give a handler the IP address and port of the client that made the connection, whatever the request's headers
say. It shall pass on headers that name another address, such as `X-Forwarded-For`, as they were received.

**Verification:** test.

**Notes:** Behind a proxy this is the proxy's address. REQ-KISERVE-042 is about the user's.

### REQ-KISERVE-040 — Request ID

When the application asks for request IDs, ki shall give each request the ID in its `X-Request-Id` header. If the header
is missing, empty, repeated, longer than 128 characters or has characters other than ASCII letters, digits and `-_.:/+=@`, ki
shall make an ID that no other request has.

**Verification:** test.

**Notes:** Reusing the header follows a request across services. The limits keep a client from filling logs, or confusing what reads them.

### REQ-KISERVE-041 — Access log

When the application asks for an access log, ki shall write one record for each request that reaches it, also when the
request fails, times out or is cancelled. The record shall hold the method, path, route pattern, status and body size
sent, duration, request ID, the addresses of the user and the connected client and, if the request was cancelled or ran
out of time, why. It shall not hold the query. Control characters that the client sent shall appear escaped.

**Verification:** test.

**Notes:** Requests that ki refuses before any handler runs, such as malformed ones, have no record.

### REQ-KISERVE-042 — Address of the user

ki shall take the user's address from `X-Forwarded-For` only as far as the application trusts the proxies that wrote it:
the last address that is not a trusted proxy, when the connected client is one, or the address at a given place from the
end, when the application trusts whoever connects. Otherwise the user's address shall be the connected client's. If the
address in that place is missing or cannot be read, the user shall have none. An invalid setting shall keep the server
from listening.

**Verification:** test.

**Notes:** The rules and tests are those of chi's client IP middleware.

### REQ-KISERVE-043 — Requests over HTTPS

Where the application requires HTTPS, ki shall answer 403 unless a trusted proxy reports in `X-Forwarded-Proto` that the
user came over HTTPS.

**Verification:** test.

### REQ-KISERVE-044 — Warning of an unused forwarded address

When a request has `X-Forwarded-For` and the application has not said whether to trust proxies, or the connected client
is not one of those it trusts, ki shall report that once for each server, with the connected client's address and the
setting to change. It shall not when the application has said that there are no proxies.

**Verification:** test.

**Notes:** Without a warning, a missing setting shows only as every user having the same address.
