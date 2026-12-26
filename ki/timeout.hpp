#pragma once

#include <ki/export.hpp>
#include <ki/handler.hpp>

#include <chrono>

namespace ki {

// timeout cancels a handler that runs longer than limit, as chi's middleware.Timeout and Go's context.WithTimeout
// do. The handler sees std::errc::operation_canceled from what it awaits, and the request's Context has the deadline,
// the cause and a stopped token. If the handler sent nothing, the client gets a 503; a response still being sent is cut
// short, so give a route that sends large files enough time.
//
// A nested timeout can only bring the deadline forward. A handler that blocks its thread is not interrupted.
[[nodiscard]] KI_EXPORT Middleware timeout(std::chrono::steady_clock::duration limit);

}  // namespace ki
