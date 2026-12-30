export module ki:body_limit;

import std;
import :handler;

export namespace ki {

// body_limit replaces ServerOptions::max_body for a route, with a smaller or larger limit. Reading past it fails with
// Status::content_too_large.
[[nodiscard]] Middleware body_limit(std::uint64_t bytes);

}  // namespace ki
