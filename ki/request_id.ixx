export module ki:request_id;

import std;
import :handler;

export namespace ki {

// request_id gives each request an ID, which Request::id returns, like chi's middleware.RequestID. It takes the ID from
// X-Request-Id if that is sent once and has 1 to 128 letters, digits and characters of "-_.:/+=@", and otherwise makes
// a unique one. An ID that the request already has is kept.
//
// A client can choose its ID unless a proxy sets the header, so do not rely on IDs being unique or secret.
[[nodiscard]] Middleware request_id();

}  // namespace ki
