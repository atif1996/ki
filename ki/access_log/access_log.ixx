export module ki.access_log;

import std;
import ki;
import ki.log;

export namespace ki {

// access_log writes a record to logger, at level info, when a request's response has ended, like chi's
// middleware.Logger. It covers requests that fail, time out or are cancelled, but not those the server refuses before
// any handler runs. Put it outside the middleware and routes it should cover.
//
// The message is "request" and the attributes are:
//
//   - method and path, as received. The query is left out, because it can hold secrets.
//   - route, the pattern that matched, or empty.
//   - status, or 0 if no response was sent.
//   - bytes, how much of the body was sent.
//   - duration_ms, until the response was sent.
//   - request_id, from Request::id.
//   - client, the user's address, from Request::client, or empty.
//   - peer, the address of Request::peer. Behind a proxy that is the proxy's.
//   - cancelled, only if the request, or a part of it under ki::timeout, was: client_left, client_stalled,
//   deadline_passed or server_stopping.
[[nodiscard]] Middleware access_log(log::Logger logger);

}  // namespace ki
