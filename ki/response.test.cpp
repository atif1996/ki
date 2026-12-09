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

TEST_CASE("text answers 200 with plain text", "[REQ-KIHTTP-001]") {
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

TEST_CASE("a handler that writes nothing still sends 200 when the response finishes", "[REQ-KIHTTP-001]") {
    auto request = ki::test::make_request("GET", "/");
    auto out = Recorder::run([](Request&, Response&) -> asio::awaitable<Result> { co_return Result{}; }, request);
    REQUIRE(out.status == Status::ok);
    REQUIRE(out.head_writes == 1);
    REQUIRE(out.body.empty());
    REQUIRE(out.finished);
}

TEST_CASE("headers cannot change after they are sent", "[REQ-KIHTTP-002]") {
    auto request = ki::test::make_request("GET", "/");
    Result late_set;
    auto out = Recorder::run(
        [&](Request&, Response& res) -> asio::awaitable<Result> {
            REQUIRE(res.set_headers({{"X-Early", "1"}}));
            const auto wrote = co_await res.text("body");
            REQUIRE(wrote);
            late_set = res.set_headers({{"X-Late", "1"}});
            co_return Result{};
        },
        request);

    REQUIRE_FALSE(late_set);
    REQUIRE(out.headers.get("X-Early") == "1");
    REQUIRE_FALSE(out.headers.contains("X-Late"));
}

TEST_CASE("a handler changes a copy of the headers that middleware set, or replaces them all", "[REQ-KISERVE-036]") {
    const ki::Middleware outer = [](ki::Handler next) -> ki::Handler {
        return [next = std::move(next)](Request& req, Response& res) -> asio::awaitable<Result> {
            REQUIRE(res.set_headers({{"Set-Cookie", "session=1"}, {"Cache-Control", "no-store"}, {"X-Debug", "1"}}));
            co_return co_await next(req, res);
        };
    };
    const auto serve = [&](ki::Handler handler) {
        auto request = ki::test::make_request("GET", "/");
        return Recorder::run(outer(std::move(handler)), request);
    };
    const auto changed = serve([](Request&, Response& res) -> asio::awaitable<Result> {
        auto headers = res.headers();
        REQUIRE(headers.get("cache-control") == "no-store");
        REQUIRE(headers.set("cache-control", "max-age=60"));
        REQUIRE(headers.add("set-cookie", "theme=dark"));
        REQUIRE(headers.remove("x-debug") == 1);
        co_return res.set_headers(std::move(headers));
    });
    REQUIRE(changed.result);
    REQUIRE(changed.headers.get_all("Set-Cookie") == std::vector<std::string_view>{"session=1", "theme=dark"});
    REQUIRE(changed.headers.get_all("Cache-Control") == std::vector<std::string_view>{"max-age=60"});
    REQUIRE_FALSE(changed.headers.contains("X-Debug"));

    const auto replaced = serve([](Request&, Response& res) -> asio::awaitable<Result> {
        co_return res.set_headers({{"Vary", "Origin"}, {"Vary", "Accept"}});
    });
    REQUIRE(replaced.headers.size() == 2);
    REQUIRE(replaced.headers.get_all("Vary") == std::vector<std::string_view>{"Origin", "Accept"});
}

TEST_CASE("set_headers refuses an invalid header, and any once they are fixed", "[REQ-KISERVE-036]") {
    auto request = ki::test::make_request("GET", "/");
    auto out = Recorder::run(
        [](Request&, Response& res) -> asio::awaitable<Result> {
            REQUIRE(res.set_headers({{"X-Kept", "yes"}}));
            REQUIRE_FALSE(res.set_headers({{"X-One", "1"}, {"X-Evil", "a\r\nb"}}));
            REQUIRE_FALSE(res.set_headers({{"bad name", "1"}}));
            auto writer = res.writer(Status::ok, ki::mime::csv);
            REQUIRE_FALSE(res.set_headers({{"X-Late", "1"}}));
            REQUIRE_FALSE(res.set_content_type(ki::mime::html));
            co_return co_await writer.write("a,b\n");
        },
        request);
    REQUIRE(out.headers.size() == 2);
    REQUIRE(out.headers.get("X-Kept") == "yes");
    REQUIRE(out.headers.get("Content-Type") == "text/csv; charset=utf-8");
}

TEST_CASE("a response without a body can state a content type", "[REQ-KISERVE-033]") {
    auto request = ki::test::make_request("HEAD", "/");
    auto out = Recorder::run(
        [](Request&, Response& res) -> asio::awaitable<Result> { co_return res.set_content_type(ki::mime::pdf); },
        request);
    REQUIRE(out.headers.get("Content-Type") == "application/pdf");
    REQUIRE(out.body.empty());
}

TEST_CASE("a second write_header is reported and changes nothing", "[REQ-KIHTTP-003]") {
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

TEST_CASE("writing after the response finished fails and finishing again does nothing", "[REQ-KIHTTP-003]") {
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

TEST_CASE("an error returned by a handler reaches the outermost middleware unchanged", "[REQ-KIHTTP-007]") {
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

TEST_CASE("the recorder captures status, headers and body and supplies the request body", "[REQ-KIHTTP-008]") {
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

TEST_CASE("a handler can return what a writer started", "[REQ-KISERVE-037]") {
    auto request = ki::test::make_request("GET", "/");
    const bool flush = GENERATE(false, true);
    auto out = Recorder::run(
        [flush](Request&, Response& res) {
            return flush ? res.writer(Status::created, ki::mime::csv).flush()
                         : res.writer(Status::created, ki::mime::csv).write("a,b\n");
        },
        request);
    REQUIRE(out.result);
    REQUIRE(out.status == Status::created);
    REQUIRE(out.body == (flush ? "" : "a,b\n"));
}

// The test above can pass by luck without a sanitizer; here a writer that changed shows whether it is still used.
TEST_CASE("a call to a writer does not use it once made", "[REQ-KISERVE-037]") {
    auto request = ki::test::make_request("GET", "/");
    const bool flush = GENERATE(false, true);
    auto out = Recorder::run(
        [flush](Request&, Response& res) -> asio::awaitable<Result> {
            auto writer = res.writer(Status::ok, ki::mime::csv);
            auto sending = flush ? writer.flush() : writer.write("a,b\n");
            writer = res.writer(Status::ok, ki::mime::csv);  // cannot start: the headers are fixed
            co_return co_await std::move(sending);
        },
        request);
    REQUIRE(out.result);
    REQUIRE(out.body == (flush ? "" : "a,b\n"));
}

TEST_CASE("a string that the handler gives up is kept until it is sent", "[REQ-KISERVE-037]") {
    auto request = ki::test::make_request("GET", "/");
    const bool plain = GENERATE(false, true);
    const bool constant = GENERATE(false, true);
    const auto send = [plain](Response& res, auto&& body) {
        return plain ? res.text(std::forward<decltype(body)>(body))
                     : res.writer(Status::ok, ki::mime::csv).write(std::forward<decltype(body)>(body));
    };
    auto out = Recorder::run(
        [constant, send](Request&, Response& res) -> asio::awaitable<Result> {
            std::string body(100, 'a');
            auto sending = constant ? send(res, static_cast<const std::string&&>(body)) : send(res, std::move(body));
            body.assign(100, 'b');
            co_return co_await std::move(sending);
        },
        request);
    REQUIRE(out.result);
    REQUIRE(out.body == std::string(100, 'a'));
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

TEST_CASE("a content type names a type and a subtype", "[REQ-KISERVE-033][REQ-KISERVE-034]") {
    auto request = ki::test::make_request("GET", "/");
    const auto starts = [&](std::string_view type) {
        const auto out = Recorder::run(
            [type](Request&, Response& res) -> asio::awaitable<Result> {
                co_return co_await res.writer(Status::ok, ki::ContentType{type}).write("body");
            },
            request);
        REQUIRE(out.body == (out.result ? "body" : ""));
        REQUIRE(out.headers.contains("Content-Type") == out.result.has_value());
        const auto stated = Recorder::run(
            [type](Request&, Response& res) -> asio::awaitable<Result> {
                co_return res.set_content_type(ki::ContentType{type});
            },
            request);
        REQUIRE(stated.result.has_value() == out.result.has_value());
        REQUIRE(stated.headers.contains("Content-Type") == out.result.has_value());
        return out.result.has_value();
    };
    for (const auto* type : {"", " ", "html", "/html", "text/", "text /html", "text/ht ml", "; charset=utf-8"}) {
        CAPTURE(type);
        REQUIRE_FALSE(starts(type));
    }
    for (const auto* type : {"text/html", "text/html;charset=utf-8", "text/html ; charset=utf-8",
                             "application/dicom+json", "multipart/related; type=\"application/dicom\"; boundary=a"}) {
        CAPTURE(type);
        REQUIRE(starts(type));
    }
}

TEST_CASE("read_all rejects a body over its limit", "[REQ-KIHTTP-009]") {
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

TEST_CASE("cancellation reaches a waiting handler as operation_aborted", "[REQ-KIHTTP-010]") {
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

TEST_CASE("a handler that throws leaves the response valid and inspectable", "[REQ-KIHTTP-011]") {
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
