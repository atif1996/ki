#include <ki/handler.hpp>
#include <ki/test/recorder.hpp>

#include <asio/as_tuple.hpp>
#include <asio/error.hpp>
#include <asio/steady_timer.hpp>
#include <asio/this_coro.hpp>
#include <asio/use_awaitable.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <chrono>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

using ki::Request;
using ki::Response;
using ki::Result;
using ki::Status;
using ki::test::Recorder;

namespace {

Result fail(Status status, std::string message) { return std::unexpected(ki::Error{status, std::move(message)}); }

}  // namespace

// T1.1
TEST_CASE("text answers 200 with plain text") {
    auto request = ki::test::make_request("GET", "/");
    auto out = Recorder::run(
        [](Request&, Response& res) -> asio::awaitable<Result> { co_return co_await res.text("hello"); }, request);

    REQUIRE(out.result);
    REQUIRE(out.status == Status::ok);
    REQUIRE(out.body == "hello");
    REQUIRE(out.head_writes == 1);
    REQUIRE(out.finished);
    REQUIRE(out.bytes_written == 5);
}

TEST_CASE("a handler that writes nothing still sends 200 when the response finishes") {
    auto request = ki::test::make_request("GET", "/");
    auto out = Recorder::run([](Request&, Response&) -> asio::awaitable<Result> { co_return Result{}; }, request);
    REQUIRE(out.status == Status::ok);
    REQUIRE(out.head_writes == 1);
    REQUIRE(out.body.empty());
    REQUIRE(out.finished);
}

// T1.2
TEST_CASE("headers cannot change after they are sent") {
    auto request = ki::test::make_request("GET", "/");
    Result late_set;
    Result late_remove;
    auto out = Recorder::run(
        [&](Request&, Response& res) -> asio::awaitable<Result> {
            REQUIRE(res.set_headers({{"X-Early", "1"}}));
            const auto wrote = co_await res.text("body");
            REQUIRE(wrote);
            late_set = res.set_headers({{"X-Late", "1"}});
            late_remove = res.remove_header("X-Early");
            co_return Result{};
        },
        request);

    REQUIRE_FALSE(late_set);
    REQUIRE_FALSE(late_remove);
    REQUIRE(out.headers.get("X-Early") == "1");
    REQUIRE_FALSE(out.headers.contains("X-Late"));
}

TEST_CASE("set_headers sets every header or none", "[REQ-KISERVE-036]") {
    auto request = ki::test::make_request("GET", "/");
    auto out = Recorder::run(
        [](Request&, Response& res) -> asio::awaitable<Result> {
            REQUIRE(res.set_headers({{"X-One", "1"}, {"X-Two", "2"}}));
            REQUIRE(res.set_headers(std::map<std::string, std::string>{{"x-two", "3"}, {"X-Three", "3"}}));
            REQUIRE_FALSE(res.set_headers({{"X-One", "changed"}, {"X-Evil", "a\r\nb"}}));
            REQUIRE(res.write_header(Status::no_content));
            REQUIRE_FALSE(res.set_headers({{"X-One", "late"}}));
            co_return Result{};
        },
        request);
    REQUIRE(out.headers.get("X-One") == "1");
    REQUIRE(out.headers.get_all("X-Two") == std::vector<std::string_view>{"3"});
    REQUIRE(out.headers.get("X-Three") == "3");
    REQUIRE_FALSE(out.headers.contains("X-Evil"));
}

TEST_CASE("set_headers sends every value of a repeated name, in place of the earlier ones", "[REQ-KISERVE-036]") {
    auto request = ki::test::make_request("GET", "/");
    auto out = Recorder::run(
        [](Request&, Response& res) -> asio::awaitable<Result> {
            REQUIRE(res.set_headers({{"Vary", "Cookie"}, {"Link", "</old>"}, {"X-Kept", "yes"}}));
            REQUIRE(res.set_headers(
                std::vector<std::pair<std::string, std::string>>{{"vary", "Origin"}, {"Vary", "Accept"}}));
            co_return res.set_headers(std::multimap<std::string, std::string>{{"Link", "</b>"}, {"Link", "</a>"}});
        },
        request);
    REQUIRE(out.result);
    REQUIRE(out.headers.get_all("Vary") == std::vector<std::string_view>{"Origin", "Accept"});
    REQUIRE(out.headers.get_all("Link") == std::vector<std::string_view>{"</b>", "</a>"});
    REQUIRE(out.headers.get("X-Kept") == "yes");
}

TEST_CASE("cookies set by middleware and by the handler are all sent", "[REQ-KISERVE-037]") {
    const ki::Middleware session = [](ki::Handler next) -> ki::Handler {
        return [next = std::move(next)](Request& req, Response& res) -> asio::awaitable<Result> {
            REQUIRE(res.set_headers({{"Set-Cookie", "session=1"}}));
            co_return co_await next(req, res);
        };
    };
    auto request = ki::test::make_request("GET", "/");
    auto out = Recorder::run(session([](Request&, Response& res) -> asio::awaitable<Result> {
                                 co_return res.set_headers({{"set-cookie", "theme=dark"}, {"Set-Cookie", "lang=en"}});
                             }),
                             request);
    REQUIRE(out.result);
    REQUIRE(out.headers.get_all("Set-Cookie") == std::vector<std::string_view>{"session=1", "theme=dark", "lang=en"});
}

TEST_CASE("a response without a body can state a content type", "[REQ-KISERVE-033]") {
    auto request = ki::test::make_request("HEAD", "/");
    auto out = Recorder::run(
        [](Request&, Response& res) -> asio::awaitable<Result> { co_return res.set_content_type(ki::mime::pdf); },
        request);
    REQUIRE(out.headers.get("Content-Type") == "application/pdf");
    REQUIRE(out.body.empty());
}

// T1.3
TEST_CASE("a second write_header is reported and changes nothing") {
    auto request = ki::test::make_request("GET", "/");
    Result second;
    auto out = Recorder::run(
        [&](Request&, Response& res) -> asio::awaitable<Result> {
            auto writer = res.writer(Status::created, ki::mime::text);
            second = res.write_header(Status::not_found);
            co_return co_await writer.write("made");
        },
        request);

    REQUIRE_FALSE(second);
    REQUIRE(out.status == Status::created);
    REQUIRE(out.head_writes == 1);
}

TEST_CASE("writing after the response finished fails and finishing again does nothing") {
    auto request = ki::test::make_request("GET", "/");
    Result late_write;
    Result second_finish;
    auto out = Recorder::run(
        [&](Request&, Response& res) -> asio::awaitable<Result> {
            auto writer = res.writer(Status::ok, ki::mime::text);
            const auto wrote = co_await writer.write("done");
            REQUIRE(wrote);
            const auto finished = co_await res.finish();
            REQUIRE(finished);
            late_write = co_await writer.write("more");
            second_finish = co_await res.finish();
            co_return Result{};
        },
        request);

    REQUIRE_FALSE(late_write);
    REQUIRE(second_finish);
    REQUIRE(out.body == "done");
}

// T1.6
TEST_CASE("an error returned by a handler reaches the outermost middleware unchanged") {
    std::string seen_by_outer;
    const ki::Middleware outer = [&](ki::Handler next) -> ki::Handler {
        return [&, next = std::move(next)](Request& req, Response& res) -> asio::awaitable<Result> {
            auto result = co_await next(req, res);
            if (!result) {
                seen_by_outer = result.error().message;
            }
            co_return result;
        };
    };
    const ki::Middleware inner = [](ki::Handler next) -> ki::Handler {
        return [next = std::move(next)](Request& req, Response& res) -> asio::awaitable<Result> {
            co_return co_await next(req, res);
        };
    };
    const ki::Handler handler = [](Request&, Response&) -> asio::awaitable<Result> {
        co_return fail(Status::unprocessable_content, "bad input");
    };

    auto request = ki::test::make_request("POST", "/");
    auto out = Recorder::run(outer(inner(handler)), request);

    REQUIRE_FALSE(out.result);
    REQUIRE(out.result.error().status == Status::unprocessable_content);
    REQUIRE(out.result.error().message == "bad input");
    REQUIRE(seen_by_outer == "bad input");
}

// T1.7
TEST_CASE("the recorder captures status, headers and body and supplies the request body") {
    ki::Headers headers;
    REQUIRE(headers.add("Content-Type", "application/json"));
    auto request = ki::test::make_request("POST", "/echo?x=1", std::move(headers), R"({"a":1})");

    auto out = Recorder::run(
        [](Request& req, Response& res) -> asio::awaitable<Result> {
            auto body = co_await req.read_all(1024);
            if (!body) {
                co_return std::unexpected(body.error());
            }
            REQUIRE(req.method() == "POST");
            REQUIRE(req.path() == "/echo");
            REQUIRE(req.raw_query() == "x=1");
            REQUIRE(req.headers().get("content-type") == "application/json");
            co_return co_await res.text(*body);
        },
        request);

    REQUIRE(out.result);
    REQUIRE(out.status == Status::ok);
    REQUIRE(out.headers.get("Content-Type") == "text/plain; charset=utf-8");
    REQUIRE(out.body == R"({"a":1})");
}

TEST_CASE("a writer sends its status and content type, then each part of the body", "[REQ-KISERVE-033]") {
    auto request = ki::test::make_request("GET", "/");
    const bool flush_first = GENERATE(false, true);
    auto out = Recorder::run(
        [flush_first](Request&, Response& res) -> asio::awaitable<Result> {
            REQUIRE(res.set_content_type(ki::mime::html));
            auto writer = res.writer(Status::created, ki::mime::csv);
            if (flush_first) {
                const auto flushed = co_await writer.flush();
                REQUIRE(flushed);
            }
            const auto first = co_await writer.write("a,b\n");
            REQUIRE(first);
            co_return co_await writer.write("c,d\n");
        },
        request);
    REQUIRE(out.result);
    REQUIRE(out.status == Status::created);
    REQUIRE(out.headers.get_all("Content-Type") == std::vector<std::string_view>{"text/csv; charset=utf-8"});
    REQUIRE(out.body == "a,b\nc,d\n");
    REQUIRE(out.head_writes == 1);
}

TEST_CASE("a response without a body gets no content type", "[REQ-KISERVE-033]") {
    auto request = ki::test::make_request("GET", "/");
    const auto status = GENERATE(Status::ok, Status::no_content, Status::not_modified);
    auto out = Recorder::run(
        [status](Request&, Response& res) -> asio::awaitable<Result> { co_return res.write_header(status); }, request);
    REQUIRE(out.status == status);
    REQUIRE_FALSE(out.headers.contains("Content-Type"));
}

// A body passed as the content type must not compile, nor the reverse, nor a body written without a content type.
static_assert(!std::is_convertible_v<ki::ContentType, std::string_view>);
static_assert(!std::is_convertible_v<std::string_view, ki::ContentType>);
static_assert(!std::is_convertible_v<const char*, ki::ContentType>);
template <class T>
concept Writes = requires(T& to) { to.write(std::string_view{}); };
static_assert(Writes<ki::BodyWriter> && !Writes<Response>);

TEST_CASE("a writer that cannot start the response fails and changes nothing", "[REQ-KISERVE-034]") {
    auto request = ki::test::make_request("POST", "/");
    const bool late = GENERATE(false, true);
    Result written;
    Result flushed;
    auto out = Recorder::run(
        [&](Request&, Response& res) -> asio::awaitable<Result> {
            if (late) {
                REQUIRE(res.write_header(Status::accepted));
            }
            auto writer = res.writer(Status::created, ki::ContentType{late ? "text/html" : "text/html\r\nX-Evil: 1"});
            written = co_await writer.write("body");
            flushed = co_await writer.flush();
            co_return Result{};
        },
        request);
    REQUIRE_FALSE(written);
    REQUIRE_FALSE(flushed);
    REQUIRE(out.status == (late ? Status::accepted : Status::ok));
    REQUIRE_FALSE(out.headers.contains("Content-Type"));
    REQUIRE(out.body.empty());
}

TEST_CASE("read_all rejects a body over its limit") {
    auto request = ki::test::make_request("POST", "/", {}, std::string(100, 'x'));
    auto out = Recorder::run(
        [](Request& req, Response&) -> asio::awaitable<Result> {
            auto body = co_await req.read_all(10);
            if (!body) {
                co_return std::unexpected(body.error());
            }
            co_return Result{};
        },
        request);
    REQUIRE_FALSE(out.result);
    REQUIRE(out.result.error().status == Status::content_too_large);
}

// T1.8
TEST_CASE("cancellation reaches a waiting handler as operation_aborted") {
    std::error_code observed;
    auto request = ki::test::make_request("GET", "/slow");
    const auto started = std::chrono::steady_clock::now();
    auto out = Recorder::run(
        [&](Request&, Response&) -> asio::awaitable<Result> {
            asio::steady_timer timer{co_await asio::this_coro::executor, std::chrono::seconds{10}};
            auto [ec] = co_await timer.async_wait(asio::as_tuple(asio::use_awaitable));
            observed = ec;
            co_return fail(Status::service_unavailable, "cancelled");
        },
        request, std::chrono::milliseconds{10});

    REQUIRE(observed == asio::error::operation_aborted);
    REQUIRE(std::chrono::steady_clock::now() - started < std::chrono::seconds{2});
    REQUIRE_FALSE(out.exception);
    REQUIRE_FALSE(out.result);
    REQUIRE(out.result.error().message == "cancelled");
    REQUIRE(out.finished);
}

// T1.9
TEST_CASE("a handler that throws leaves the response valid and inspectable") {
    auto request = ki::test::make_request("GET", "/");
    auto out = Recorder::run(
        [](Request&, Response& res) -> asio::awaitable<Result> {
            REQUIRE(res.set_headers({{"X-Before", "1"}}));
            const auto wrote = co_await res.text("partial");
            REQUIRE(wrote);
            throw std::runtime_error{"handler bug"};
            co_return Result{};
        },
        request);

    REQUIRE(out.exception);
    REQUIRE_THROWS_AS(std::rethrow_exception(out.exception), std::runtime_error);
    REQUIRE(out.state == Response::State::headers_fixed);
    REQUIRE(out.body == "partial");
    REQUIRE(out.bytes_written == 7);
    REQUIRE(out.headers.get("X-Before") == "1");
    REQUIRE_FALSE(out.finished);
}
