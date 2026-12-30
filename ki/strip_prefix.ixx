export module ki:strip_prefix;

import std;
import :handler;

export namespace ki {

// strip_prefix returns a handler that calls next with prefix removed from the path to match, like Go's
// http.StripPrefix. It answers 404 if the path does not start with prefix. The remaining path is in req.route().
[[nodiscard]] Handler strip_prefix(std::string_view prefix, Handler next);

}  // namespace ki
