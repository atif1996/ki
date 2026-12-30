# ki compared with Go and chi

Where ki deliberately behaves differently from Go's `net/http` or from chi, why, and what the difference costs. The
list covers differences that were found, not every one that exists. Compared with Go 1.24 and chi v5.

"Verified by" names the requirement, in [requirements/serve.md](requirements/serve.md), or the test file that holds ki's
side.

## Routing

| Topic | Go or chi | ki | Reason and cost | Verified by |
|---|---|---|---|---|
| Invalid route | Go's `ServeMux` and chi panic | Registration records an error, and the server does not start | ki does not throw for expected errors. The error shows only when `errors()` or `listen` is checked | `tests/conformance/chi_tree.test.cpp` |
| Same route twice | chi: the later one replaces the earlier. Go: panic | An error naming both; the first keeps serving | A route is not lost unnoticed. chi code that overrides a route must change | `tests/conformance/go_servemux.test.cpp` |
| Escaped path parameters | chi passes them still encoded when the path has escapes Go keeps. Go decodes them | Decoded, as in Go | Handlers get one form. chi code that decodes parameters itself would do it twice | `tests/conformance/go_servemux.test.cpp` |
| Host routes | Go: a host is part of a pattern, and patterns without one also apply to that host | `HostRouter` gives each host a router of its own | What a host serves is in one place. Shared routes must be registered for each host | `tests/conformance/go_servemux.test.cpp` |
| `/files` for a route `/files/` | Go redirects. chi answers 404 | 404, as in chi, unless registered with `subtree` | chi route tables keep their meaning. Go route tables need `subtree` | `tests/conformance/go_servemux.test.cpp` |
| HEAD on a GET route | Go answers it. chi answers 405 without its `GetHead` middleware | 405, as in chi | chi route tables keep their meaning. ki has no `GetHead` yet | `tests/conformance/chi_mux.test.cpp` |

## Connections and limits

chi has no part in these; it runs on Go's server.

| Topic | Go | ki | Reason and cost | Verified by |
|---|---|---|---|---|
| Time limits by default | None | 10 s for headers, 60 s idle, 30 s without progress | A silent client cannot hold a connection forever. A client that pauses longer is disconnected | REQ-KISERVE-018 |
| Slow transfers | `ReadTimeout` and `WriteTimeout` limit the whole transfer | The limit is on time without progress | Large files get through slow links. A client can hold a connection by sending very slowly, unless `request_timeout` is set | REQ-KISERVE-016, 017 |
| Size limits by default | 1 MB of headers, no limit on the body | 64 KB and 100 fields of headers, an 8 KB target, a 16 MB body | Bounds the memory a client can use. Larger uploads need a setting or `body_limit` | REQ-KISERVE-010 to 012 |
| Persistent connections | On | Off unless `keep_alive` is set | Requests of different users that share a proxy's connection cannot be mixed up. Costs a new connection for each request | REQ-KISERVE-030 |
| Protocols | HTTP/1.0, 1.1 and 2, and TLS | HTTP/1.1 only | An HTTP/1.0 client cannot always tell a cut response from a whole one. ki needs a proxy in front of it for TLS and HTTP/2; see [ADR 0003](adr/0003-tls-at-proxy.md) | REQ-KISERVE-032 |
| Ambiguous body length | Accepts chunks together with a `Content-Length`, which it ignores, and a `Content-Length` repeated with the same value | Refused with 400 | A proxy that reads the length differently cannot be made to pass on a hidden request. A sloppy client is refused | REQ-KISERVE-008 |
| Unknown methods | Any valid token reaches the handler | Refused with 400 | A limit of the parser, not an advantage | REQ-KISERVE-031 |
| Shutdown deadline | `Shutdown` returns an error and leaves the remaining requests running | Cancels the remaining handlers and closes their connections | The end of a shutdown is predictable. Handlers must cope with being cancelled | REQ-KISERVE-020 |
| Server without a handler | Uses the global `DefaultServeMux` | `listen` returns an error | ki has no global router | REQ-KISERVE-001 |

## Handlers and responses

| Topic | Go or chi | ki | Reason and cost | Verified by |
|---|---|---|---|---|
| Errors | A handler returns nothing and writes its own error response | A handler returns a result; an error is answered with its status and message | A forgotten error path is harder to write. An error's message reaches the client, so it must not hold secrets; its cause does not | REQ-KISERVE-006 |
| Failure after part of the body was written | The response ends as if complete, unless the handler panics with `ErrAbortHandler` or had set a `Content-Length` | Returning the error is enough: if nothing was sent, it replaces the response, and otherwise the response is cut short and the error reported | A client does not take part of an answer for all of it. Up to 4 KB waits until the handler flushes or ends | REQ-KISERVE-004, 006 |
| Caching headers on an error | `http.Error` keeps those the handler set. Errors of file serving drop them | Dropped, but where the response was marked `no-store` or `private`, the error is marked `no-store` | An error is not cached as if it were the page, and one about private data is not cached at all | REQ-KISERVE-006 |
| Panic or exception | Go logs it and closes the connection without a response. chi's `Recoverer` answers 500 | Answers 500 if nothing was sent, then closes the connection | The client learns that the server failed | REQ-KISERVE-006 |
| Time limit for a handler | Go's `TimeoutHandler` holds the whole response in memory and answers 503. chi's `Timeout` answers 504 after the handler returns, unless it has written anything | Answers 503 unless part of the response was sent or the handler succeeded anyway; a response being sent is cut short | Responses can be streamed. As with chi, and unlike `TimeoutHandler`, a handler that ignores cancellation is not cut off | REQ-KISERVE-023 |
| Handler that blocks or computes for long | The scheduler keeps other goroutines running | Holds up the connections waiting for its thread, unless it moves the work to an `asio::thread_pool` | Coroutines need no scheduler of ki's own. A handler that forgets slows down others; see [ADR 0004](adr/0004-serving-connections.md) | REQ-KISERVE-029 |
| Missing content type | Guessed from the first bytes of the body | A body cannot be sent without a type | A guess can turn an upload into a page that runs. Every handler must state a type | REQ-KISERVE-033 |
| Malformed content type | Sent as it is | A type without a subtype, such as `html`, is refused, and nothing is sent | A client that cannot read the type may guess it. A mistake shows as a 500 | REQ-KISERVE-034 |
| User's address behind a proxy | Go: the application's to find. chi: a choice of middleware, which trusts given ranges, a number of proxies, or a header with one address such as `CF-Connecting-IP`. Without one, or with a list that lacks the proxy, neither says anything. chi's older `RealIP`, now deprecated, trusts any client | `ServerOptions::client_address`: given ranges, or a number of proxies. Unset, nobody is trusted, and ki warns when `X-Forwarded-For` arrives. No header with one address | The same rules as chi's newer middleware. A missing setting is noticed, but a proxy that sends only a header such as `X-Real-IP` must be set to add `X-Forwarded-For`; see [behind-a-proxy.md](behind-a-proxy.md) | REQ-KISERVE-042, 044 |
| Connected client's address | Go's `RemoteAddr` can be overwritten by middleware, as `RealIP` does | `Request::peer` cannot be changed. The user's address is apart, in `Request::client` | What is known for certain stays apart from what a proxy said | REQ-KISERVE-039 |
| Request ID | chi's `RequestID` takes any `X-Request-Id` | One that is repeated, over 128 characters or has unusual characters is replaced | A client cannot fill or confuse the logs. IDs from systems that use other characters are lost | REQ-KISERVE-040 |
| Access log | chi's `Logger` logs the query, and the status the handler set | The query is left out, and the status and size are what was sent, or 0 if nothing was | Secrets in a query do not reach the log. Refused requests are in neither | REQ-KISERVE-041 |
| Invalid response header | A line break in a value becomes a space, and a header with an invalid name is left out | Setting the headers fails and changes nothing | A mistake is not hidden. The handler must check the result | REQ-KISERVE-036 |

## Files

| Topic | Go | ki | Reason and cost | Verified by |
|---|---|---|---|---|
| Folder without `index.html` | Lists its files | 404 | File names are not disclosed. ki has no listing to turn on | REQ-KISERVE-025 |
| Request for `index.html` by name | Redirected to its folder | Sent | Simpler. The page has two addresses | REQ-KISERVE-025 |
| Name that is not valid UTF-8, on Windows | 500 | 404 | No such file can exist, and the server did not fail | REQ-KISERVE-025 |
| Links that lead outside the folder | Followed by `http.Dir` | 404 | A link cannot expose other files. Shared files must be inside the folder | REQ-KISERVE-025 |
| Files and folders whose names start with a dot | Sent | 404, unless `FileOptions` allows the name | A `.env` file or `.git` folder left in the folder is not published. `.well-known` must be allowed | REQ-KISERVE-038 |
| Unknown extension | Type guessed from the content | `application/octet-stream`, or the type given in `FileOptions` | As for a missing content type | REQ-KISERVE-024 |
| `ETag` | Sent only if the handler sets it | Made from the modification time and size | Finds changes within one second, which `Last-Modified` cannot | REQ-KISERVE-026 |
| Several ranges in one request | Answered with all of them, as `multipart/byteranges` | Answered with the whole file | Simpler. A client that asks for several ranges receives more than it needs | REQ-KISERVE-027 |
| File that changes while it is sent | Not checked | The response is cut short | A client does not take a mix of two versions for a whole file. Only a change of size or modification time is noticed | REQ-KISERVE-028 |

## What Go or chi has and ki does not

- TLS and HTTP/2, by decision: [ADR 0003](adr/0003-tls-at-proxy.md).
- `multipart/form-data`, which browsers use to upload files.
- Trailers. Those of a request are checked against the limits and dropped, and a response cannot have any.
- Taking over a connection (`Hijacker`), and so WebSockets.
- Most of chi's middleware. ki has time and body limits, request IDs, an access log and `require_https`; [PLAN.md](PLAN.md) lists what is planned.
