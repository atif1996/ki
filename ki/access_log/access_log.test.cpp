#include <catch2/catch_test_macros.hpp>

import std;
import ki;
import ki.access_log;
import ki.log;
import ki.test;

namespace {

using Task = asio::awaitable<ki::Result>;

// Log keeps the lines that a logger writes as text.
struct Log {
    std::string text;
    ki::log::Logger logger{std::make_shared<ki::log::TextSink>([this](std::string_view line) {
        text += line;
        return std::error_code{};
    })};

    [[nodiscard]] bool has(std::string_view part) const { return text.contains(part); }
    [[nodiscard]] auto lines() const { return std::ranges::count(text, '\n'); }
};

Task hello(ki::Request&, ki::Response& res) { co_return co_await res.text("hello"); }

}  // namespace

TEST_CASE("the access log describes a request and its response", "[REQ-KISERVE-039][REQ-KISERVE-041]") {
    Log log;
    ki::Router router;
    router.use({ki::request_id(), ki::access_log(log.logger)});
    router.get("/users/{id}", hello);
    auto request = ki::test::make_request("GET", "/users/42?token=secret", {{"X-Request-Id", "abc"}}, {},
                                          {asio::ip::make_address("192.0.2.7"), 5000});
    REQUIRE(ki::test::Recorder::run(router, request).body == "hello");
    REQUIRE(log.lines() == 1);
    REQUIRE(log.has("level=INFO msg=request method=GET path=/users/42 route=/users/{id} status=200 bytes=5 "));
    REQUIRE(log.has(" duration_ms="));
    REQUIRE(log.has(" request_id=abc client=192.0.2.7 peer=192.0.2.7\n"));
    REQUIRE_FALSE(log.has("secret"));
    REQUIRE_FALSE(log.has("cancelled"));
}

TEST_CASE("the access log covers requests that no route matches", "[REQ-KISERVE-041]") {
    Log log;
    ki::Router router;
    router.use({ki::access_log(log.logger)});
    router.get("/", hello);
    auto request = ki::test::make_request("GET", "/missing");
    (void)ki::test::Recorder::run(router, request);
    REQUIRE(log.lines() == 1);
    REQUIRE(log.has("path=/missing"));
    REQUIRE(log.has("status=404"));
}

TEST_CASE("the access log covers requests that fail", "[REQ-KISERVE-041]") {
    Log log;
    const auto run = [&log](const ki::Handler& handler) {
        log.text.clear();
        auto request = ki::test::make_request("GET", "/");
        (void)ki::test::Recorder::run(ki::access_log(log.logger)(handler), request);
        return log.lines() == 1;
    };
    REQUIRE(run([](ki::Request&, ki::Response&) -> Task {
        co_return std::unexpected(ki::Error{.status = ki::Status::conflict});
    }));
    REQUIRE(log.has("status=409"));
    REQUIRE(run([](ki::Request&, ki::Response&) -> Task {
        throw std::runtime_error("oops");
        co_return ki::Result{};
    }));
    REQUIRE(log.has("status=500"));
}

TEST_CASE("the recorder logs what a server would have sent", "[REQ-KISERVE-041]") {
    Log log;
    const auto run = [&log](const ki::Handler& handler, std::string method = "GET") {
        log.text.clear();
        auto request = ki::test::make_request(std::move(method), "/");
        (void)ki::test::Recorder::run(ki::access_log(log.logger)(handler), request);
    };
    // Little enough that the server has not sent it, so the error replaces it.
    run([](ki::Request&, ki::Response& res) -> Task {
        (void)co_await res.text("not sent");
        co_return std::unexpected(ki::Error{.status = ki::Status::conflict, .message = "taken"});
    });
    REQUIRE(log.has("status=409 bytes=6 "));
    const auto fails = [](ki::Request&, ki::Response&) -> Task {
        co_return std::unexpected(ki::Error{.status = ki::Status::conflict});
    };
    run(fails);
    REQUIRE(log.has("status=409 bytes=9 "));  // "Conflict\n"
    run(fails, "HEAD");
    REQUIRE(log.has("status=409 bytes=0 "));
    run([](ki::Request&, ki::Response& res) -> Task {
        (void)co_await res.text(std::string(10000, 'x'));
        co_return std::unexpected(ki::Error{.status = ki::Status::conflict});
    });
    REQUIRE(log.has("status=200 bytes=10000 "));
    run([](ki::Request&, ki::Response& res) -> Task {
        auto out = res.writer(ki::Status::created, ki::mime::text);
        (void)co_await out.write("part");
        if (co_await out.flush()) {
            throw std::runtime_error("oops");
        }
        co_return ki::Result{};
    });
    REQUIRE(log.has("status=201 bytes=4 "));
    run(hello, "HEAD");
    REQUIRE(log.has("status=200 bytes=0 "));
}

TEST_CASE("control characters in the access log appear escaped", "[REQ-KISERVE-041]") {
    Log log;
    auto request = ki::test::make_request("GET", "/a%0Astatus=200%1b");
    (void)ki::test::Recorder::run(ki::access_log(log.logger)(hello), request);
    REQUIRE(log.lines() == 1);
    REQUIRE(log.has("%0A"));

    log.text.clear();
    auto raw = ki::test::make_request("G\nT", "/a\nb\x1b");
    (void)ki::test::Recorder::run(ki::access_log(log.logger)(hello), raw);
    REQUIRE(log.lines() == 1);
    REQUIRE(log.has("\\n"));
    REQUIRE_FALSE(log.has("\x1b"));
}

TEST_CASE("a logger that drops the level writes no access log", "[REQ-KISERVE-041]") {
    std::string text;
    const ki::log::Logger logger{std::make_shared<ki::log::TextSink>([&text](std::string_view line) {
                                     text += line;
                                     return std::error_code{};
                                 }),
                                 ki::log::Level::warn};
    auto request = ki::test::make_request("GET", "/");
    REQUIRE(ki::test::Recorder::run(ki::access_log(logger)(hello), request).body == "hello");
    REQUIRE(text.empty());
}
