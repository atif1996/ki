#pragma once

#include <ki/export.hpp>
#include <ki/handler.hpp>

#include <cstdint>

namespace ki {

// body_limit replaces ServerOptions::max_body for a route, with a smaller or larger limit. Reading past it fails with
// Status::content_too_large.
[[nodiscard]] KI_EXPORT Middleware body_limit(std::uint64_t bytes);

}  // namespace ki
