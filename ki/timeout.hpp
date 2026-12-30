#pragma once

#include <ki/export.hpp>
#include <ki/handler.hpp>

#include <chrono>

namespace ki {

// timeout cancels a handler that runs longer than limit, like chi's middleware.Timeout. The client gets a 503 if
// nothing was sent. Otherwise the response is cut short, so allow enough time for large files.
//
// A nested timeout can only shorten the limit. A handler that blocks its thread is not interrupted.
[[nodiscard]] KI_EXPORT Middleware timeout(std::chrono::steady_clock::duration limit);

}  // namespace ki
