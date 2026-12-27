#pragma once

#include <ki/export.hpp>
#include <ki/handler.hpp>

#include <cstdint>

namespace ki {

// body_limit replaces ServerOptions::max_body for the routes it is used on, with a smaller or a larger limit in
// bytes. Reading past it fails with Status::content_too_large, as http.MaxBytesReader does in Go.
[[nodiscard]] KI_EXPORT Middleware body_limit(std::uint64_t bytes);

}  // namespace ki
