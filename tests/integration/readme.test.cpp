// The examples from README.md, compiled and run so the documentation stays accurate.

#include "server_support.hpp"

#include <ki/ki.hpp>
#include <ki/test/recorder.hpp>

#include <asio/co_spawn.hpp>
#include <asio/detached.hpp>
#include <asio/io_context.hpp>
#include <asio/signal_set.hpp>
#include <asio/strand.hpp>
#include <asio/thread_pool.hpp>
#include <asio/use_awaitable.hpp>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <csignal>
#include <cstdio>
#include <print>
#include <string>
#include <thread>
#include <utility>

namespace {

// --- README example begins ---
struct User {
    int id;
    std::string name;
};

inline constexpr ki::ContextKey<User> user_key{"myapp.user"};

ki::Handler authenticate(ki::Handler next) {
    return [next = std::move(next)](ki::Request& req, ki::Response& res) -> asio::awaitable<ki::Result> {
        req.set(user_key, User{.id = 42, .name = "ada"});
        co_return co_await next(req, res);
    };
}

asio::awaitable<ki::Result> greet(ki::Request& req, ki::Response& res) {
    if (auto user = req.get(user_key)) {
        co_return co_await res.text("hello " + user->get().name);
    }
    co_return std::unexpected(ki::Error{ki::Status::unauthorized, "sign in first"});
}
// --- README example ends ---

// --- README response example begins ---
asio::awaitable<ki::Result> create_user(ki::Request& req, ki::Response& res) {
    const auto name = co_await req.read_all(100);
    if (!name) {
        co_return std::unexpected(name.error());
    }
    if (*name == "ada") {
        co_return std::unexpected(ki::Error{ki::Status::conflict, "that name is taken"});
    }
    co_return co_await res.send(ki::Status::created, "application/json", R"({"id":43})");
}
// --- README response example ends ---

std::string slow_query() { return "report"; }

// --- README server example begins ---
ki::Router make_router(asio::thread_pool& pool) {
    ki::Router router;
    router.subtree("/", ki::serve_files("web", pool.get_executor()));
    router.get("/hello/{name}", [](ki::Request& req, ki::Response& res) -> asio::awaitable<ki::Result> {
        co_return co_await res.text("hello " + std::string{req.path_value("name")});
    });
    router.with({ki::timeout(std::chrono::seconds{5})})
        .get("/report", [&pool](ki::Request&, ki::Response& res) -> asio::awaitable<ki::Result> {
            const auto text = co_await asio::co_spawn(
                asio::make_strand(pool), []() -> asio::awaitable<std::string> { co_return slow_query(); },
                asio::use_awaitable);
            co_return co_await res.text(text);
        });
    return router;
}

asio::awaitable<void> stop_on_signal(ki::Server server) {
    asio::signal_set signals{co_await asio::this_coro::executor, SIGINT, SIGTERM};
    co_await signals.async_wait(asio::use_awaitable);
    (void)co_await server.shutdown(std::chrono::seconds{10});
}

int serve(asio::ip::port_type port) {
    asio::thread_pool pool{4};  // for files and other blocking work
    asio::io_context io;
    ki::Server server{make_router(pool), {.on_error = [](const ki::Error& error) {
                          std::println(stderr, "{} {}", error.message, error.cause.message());
                      }}};
    const auto address = server.listen(io.get_executor(), {asio::ip::address_v4::loopback(), port});
    if (!address) {
        std::println(stderr, "cannot listen: {}", address.error().cause.message());
        return 1;
    }
    asio::co_spawn(io, stop_on_signal(server), asio::detached);
    io.run();  // on as many threads as you like
    return 0;
}
// --- README server example ends ---

}  // namespace

TEST_CASE("README: middleware stores a value and the handler reads it") {
    auto request = ki::test::make_request("GET", "/hello");
    auto out = ki::test::Recorder::run(authenticate(greet), request);
    REQUIRE(out.status == ki::Status::ok);
    REQUIRE(out.body == "hello ada");
}

TEST_CASE("README: without the middleware the value is absent") {
    auto request = ki::test::make_request("GET", "/hello");
    auto out = ki::test::Recorder::run(greet, request);
    REQUIRE_FALSE(out.result);
    REQUIRE(out.result.error().status == ki::Status::unauthorized);
}

TEST_CASE("README: value_or and with") {
    auto request = ki::test::make_request("GET", "/hello");
    REQUIRE(request.value_or(user_key, User{.id = 0, .name = "guest"}).name == "guest");
    request.set(user_key, User{.id = 7, .name = "lin"});
    std::string seen;
    REQUIRE(request.with(user_key, [&](const User& u) { seen = u.name; }));
    REQUIRE(seen == "lin");
}

TEST_CASE("README: send answers with a status, content type and body", "[REQ-KISERVE-034]") {
    auto request = ki::test::make_request("POST", "/users", {}, "grace");
    const auto out = ki::test::Recorder::run(create_user, request);
    REQUIRE(out.status == ki::Status::created);
    REQUIRE(out.headers.get("Content-Type") == "application/json");
    REQUIRE(out.body == R"({"id":43})");

    auto taken = ki::test::make_request("POST", "/users", {}, "ada");
    REQUIRE(ki::test::Recorder::run(create_user, taken).result.error().status == ki::Status::conflict);
}

TEST_CASE("README: the server answers until it is told to stop") {
    using namespace ki::testing;
    asio::ip::tcp::endpoint address;
    {
        asio::io_context io;
        const asio::ip::tcp::acceptor free{io, {asio::ip::address_v4::loopback(), 0}};
        address = free.local_endpoint();
    }
    int code = -1;
    std::thread thread{[&] { code = serve(address.port()); }};
    std::string hello;
    std::string report;
    const bool answered = eventually([&] {
        try {
            hello = Client{address}.request(get("/hello/ada")).body;
            report = Client{address}.request(get("/report")).body;
            return true;
        } catch (const std::exception&) {  // not listening yet
            return false;
        }
    });
    (void)std::raise(SIGTERM);
    thread.join();
    REQUIRE(answered);
    REQUIRE(hello == "hello ada");
    REQUIRE(report == "report");
    REQUIRE(code == 0);
}
