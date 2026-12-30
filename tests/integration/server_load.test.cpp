// Many connections over several threads (plan T5.14).

#include "server_support.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <format>
#include <set>
#include <string>
#include <string_view>
#include <system_error>

#if !defined(_WIN32)
#include <sys/resource.h>
#endif
#if defined(__APPLE__)
#include <sys/sysctl.h>
#endif

using namespace ki::testing;
using ki::Request;
using ki::Response;
using ki::Result;
using Task = asio::awaitable<Result>;

namespace {

// allow_open_files raises this process's limit and returns how many connections it can hold both ends of.
std::size_t allow_open_files(std::size_t connections) {
#if defined(_WIN32)
    return connections;
#else
    rlimit limit{};
    const rlim_t wanted = connections * 2 + 100;
    (void)getrlimit(RLIMIT_NOFILE, &limit);
    if (limit.rlim_cur < wanted) {
        limit.rlim_cur = std::min(wanted, limit.rlim_max);
        (void)setrlimit(RLIMIT_NOFILE, &limit);
        (void)getrlimit(RLIMIT_NOFILE, &limit);
    }
    auto allowed = static_cast<std::size_t>(limit.rlim_cur);
#if defined(__APPLE__)
    // macOS accepts a higher limit than it honors.
    int per_process = 0;
    std::size_t size = sizeof per_process;
    if (sysctlbyname("kern.maxfilesperproc", &per_process, &size, nullptr, 0) == 0) {
        allowed = std::min(allowed, static_cast<std::size_t>(per_process));
    }
#endif
    return std::min(connections, (allowed - 100) / 2);
#endif
}

struct Tally {
    std::atomic<std::size_t> connected = 0;
    std::atomic<std::size_t> answered = 0;
    std::atomic<std::size_t> failed = 0;
    std::set<std::string> errors;  // used by the one thread that runs the clients

    void fail(std::string_view step, const std::error_code& error) {
        ++failed;
        errors.insert(std::format("{}: {}", step, error.message()));
    }
};

// visit connects, waits until everyone has, and makes three requests.
asio::awaitable<void> visit(tcp::endpoint endpoint, std::size_t id, std::size_t everyone, Tally& tally) {
    constexpr auto checked = asio::as_tuple(asio::use_awaitable);
    tcp::socket socket{co_await asio::this_coro::executor};
    if (auto [error] = co_await socket.async_connect(endpoint, checked); error) {
        tally.fail("connect", error);
        ++tally.connected;
        co_return;
    }
    ++tally.connected;
    while (tally.connected < everyone) {
        co_await pause(20ms);
    }
    for (int n = 0; n < 3; ++n) {
        const auto name = std::to_string(id) + "-" + std::to_string(n);
        const auto request = get("/" + name);
        if (auto [error, sent] = co_await asio::async_write(socket, asio::buffer(request), checked); error) {
            tally.fail("write", error);
            co_return;
        }
        std::string reply;
        std::array<char, 1024> part{};
        while (!reply.ends_with("\r\n\r\n/" + name)) {
            auto [error, got] = co_await socket.async_read_some(asio::buffer(part), checked);
            if (error) {
                tally.fail("read", error);
                co_return;
            }
            reply.append(part.data(), got);
        }
    }
    ++tally.answered;
}

}  // namespace

TEST_CASE("5,000 connections are served at once by several threads", "[REQ-KISERVE-007]") {
    // Windows has about 16,000 ports for clients and holds each for a while after use: this leaves room for a rerun.
    constexpr std::size_t wanted = 5'000;
    const auto count = allow_open_files(wanted);
    if (count < wanted) {
        WARN("this system allows only " << count << " connections");
    }
    TestServer server{[](Request& req, Response& res) -> Task { co_return co_await res.text(req.path()); },
                      {.header_timeout = 5min},
                      4};
    asio::io_context io;
    Tally tally;
    asio::co_spawn(
        io,
        [&]() -> asio::awaitable<void> {
            const auto executor = co_await asio::this_coro::executor;
            for (std::size_t id = 0; id < count; ++id) {
                asio::co_spawn(executor, visit(server.endpoint, id, count, tally), asio::detached);
                // Not faster than the server accepts: a system's queue of waiting connections is short.
                while (id > tally.connected + 50) {
                    co_await pause(1ms);
                }
            }
        },
        asio::detached);
    io.run();
    CAPTURE(tally.errors);
    REQUIRE(tally.failed == 0);
    REQUIRE(tally.answered == count);
    REQUIRE(server.errors().empty());
}

TEST_CASE("one connection's requests never overlap, on any number of threads", "[REQ-KISERVE-007]") {
    std::atomic<int> inside = 0;
    std::atomic<bool> overlapped = false;
    TestServer server{[&](Request& req, Response& res) -> Task {
                          overlapped = overlapped || ++inside > 1;
                          co_await pause(1ms);
                          --inside;
                          co_return co_await res.text(req.path());
                      },
                      {},
                      8};
    Client client{server.endpoint};
    std::string all;
    for (int n = 0; n < 200; ++n) {
        all += get("/" + std::to_string(n));
    }
    client.send(all);
    for (int n = 0; n < 200; ++n) {
        REQUIRE(client.read().body == "/" + std::to_string(n));
    }
    REQUIRE_FALSE(overlapped);
}
