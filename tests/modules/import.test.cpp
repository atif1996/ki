// The libraries used through import, with no ki header included. Asio's headers are: a module keeps only the
// parts of a header it names itself, and handler code instantiates Asio templates that need the rest.

#include <asio/awaitable.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/tcp.hpp>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>

import ki;
import ki.log;
import ki.test;

namespace {

struct User {
    std::string name;
};

inline constexpr ki::ContextKey<User> user_key{"test.user"};

}  // namespace

TEST_CASE("a router built through the module routes a request", "[REQ-KIBLD-009]") {
    ki::Router router;
    router.get("/hello/{name}", [](ki::Request& req, ki::Response& res) -> asio::awaitable<ki::Result> {
        req.set(user_key, User{.name = std::string{req.path_value("name")}});
        co_return co_await res.text("hello " + req.get(user_key)->get().name);
    });
    auto request = ki::test::make_request("GET", "/hello/ada");
    const auto out = ki::test::Recorder::run(router, request);
    REQUIRE(out.status == ki::Status::ok);
    REQUIRE(out.body == "hello ada");
    REQUIRE(ki::reason_phrase(ki::Status::not_found) == "Not Found");
    REQUIRE_FALSE(ki::version().empty());
    REQUIRE(ki::mime::json.view() == "application/json");
    REQUIRE_FALSE(request.has_content_type(ki::ContentType{"text/csv"}));
}

TEST_CASE("a server and its middleware are set up through the module", "[REQ-KIBLD-009]") {
    asio::io_context io;
    ki::Router router;
    router.with({ki::timeout(std::chrono::seconds{5}), ki::body_limit(10)})
        .get("/", [&](ki::Request& req, ki::Response& res) -> asio::awaitable<ki::Result> {
            REQUIRE(req.context().cause() != ki::CancelCause::client_left);
            co_return co_await ki::send_file(req, res, "missing", io.get_executor(), ki::FileOptions{});
        });
    router.subtree("/files/", ki::serve_files("missing", io.get_executor()));
    ki::ServerOptions options;
    options.keep_alive = true;
    ki::Server server{router, options};
    REQUIRE(server.listen(io.get_executor(), {asio::ip::address_v4::loopback(), 0}).has_value());
}

TEST_CASE("a logger built through the module writes a record", "[REQ-KIBLD-009][REQ-KILOG-002]") {
    std::string written;
    auto sink = std::make_shared<ki::log::TextSink>([&](std::string_view line) {
        written += line;
        return std::error_code{};
    });
    ki::log::Logger{sink}.info("started");
    REQUIRE(written.find("started") != std::string::npos);
}
