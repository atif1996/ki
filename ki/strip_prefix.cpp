#include <ki/strip_prefix.hpp>

#include <ki/detail/strings.hpp>
#include <ki/detail/tree.hpp>
#include <ki/request.hpp>
#include <ki/response.hpp>

#include <string>
#include <utility>

namespace ki {

Handler strip_prefix(std::string_view prefix, Handler next) {
    return [prefix = detail::routing_path(prefix), next = std::move(next)](Request& req,
                                                                           Response& res) -> asio::awaitable<Result> {
        auto& context = req.route();
        const std::string path = context.route_path.empty() ? detail::routing_path(req.raw_path()) : context.route_path;
        if (!path.starts_with(prefix)) {
            auto headers = res.headers();
            (void)headers.set("X-Content-Type-Options", "nosniff");
            (void)res.set_headers(std::move(headers));
            co_return co_await res.writer(Status::not_found, mime::text).write("404 page not found\n");
        }
        const auto rest = detail::sub(path, prefix.size());
        context.route_path = rest.empty() ? std::string{"/"} : std::string{rest};
        // For a handler that goes by what a catch-all matched, such as serve_files.
        context.rest_path =
            context.route_path.starts_with('/') ? std::string{detail::sub(context.route_path, 1)} : context.route_path;
        co_return co_await next(req, res);
    };
}

}  // namespace ki
