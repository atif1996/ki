#pragma once

#include <ki/export.hpp>
#include <ki/handler.hpp>

#include <string_view>

namespace ki {

// strip_prefix returns a handler that calls next with prefix removed from the path to match, like Go's
// http.StripPrefix. It answers 404 if the path does not start with prefix. The remaining path is in req.route().
[[nodiscard]] KI_EXPORT Handler strip_prefix(std::string_view prefix, Handler next);

}  // namespace ki
