module ki.access_log;

import std;

namespace ki {
namespace {

std::string_view name_of(CancelCause cause) {
    switch (cause) {
        case CancelCause::client_left: return "client_left";
        case CancelCause::client_stalled: return "client_stalled";
        case CancelCause::deadline_passed: return "deadline_passed";
        case CancelCause::server_stopping: return "server_stopping";
    }
    return "unknown";
}

void write_record(const log::Logger& logger, const Request& req, const detail::Sent& sent,
                  std::chrono::steady_clock::duration took) {
    const auto route = req.route_pattern();
    const auto peer = req.peer().address().to_string();
    const auto client = req.client() ? req.client()->to_string() : std::string{};
    const auto ms = std::chrono::duration<double, std::milli>{took}.count();
    const auto cause = detail::RequestCause::of(req.context());
    const auto to = cause ? logger.with({{.key = "cancelled", .value = name_of(*cause)}}) : logger;
    to.info("request", {{.key = "method", .value = req.method()},
                        {.key = "path", .value = req.raw_path()},
                        {.key = "route", .value = route},
                        {.key = "status", .value = sent.status ? static_cast<unsigned>(*sent.status) : 0U},
                        {.key = "bytes", .value = sent.body_bytes},
                        {.key = "duration_ms", .value = ms},
                        {.key = "request_id", .value = req.id()},
                        {.key = "client", .value = client},
                        {.key = "peer", .value = peer}});
}

}  // namespace

Middleware access_log(log::Logger logger) {
    return [logger = std::move(logger)](Handler next) -> Handler {
        return [logger, next = std::move(next)](Request& req, Response& res) -> asio::awaitable<Result> {
            if (logger.enabled(log::Level::info)) {
                const auto start = std::chrono::steady_clock::now();
                detail::ResponseEnd::add(res, [logger, &req, start](const detail::Sent& sent) {
                    write_record(logger, req, sent, std::chrono::steady_clock::now() - start);
                });
            }
            co_return co_await next(req, res);
        };
    };
}

}  // namespace ki
