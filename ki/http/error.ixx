export module ki.http:error;

import std;
import :status;

export namespace ki {

// Error is an expected failure. The client receives status and message, so message must be safe to show. cause is for
// logs only.
struct Error {
    Status status = Status::internal_server_error;
    std::string message{};
    std::error_code cause{};
};

using Result = std::expected<void, Error>;

}  // namespace ki
