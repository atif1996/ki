// Blocking work on Asio's own thread pool, as the README shows it.

#include "server_support.hpp"

#include <asio/cancel_after.hpp>
#include <asio/co_spawn.hpp>
#include <asio/strand.hpp>
#include <asio/thread_pool.hpp>
#include <catch2/catch_test_macros.hpp>

#include <stdexcept>

using namespace ki::testing;
using ki::Request;
using ki::Response;
using ki::Result;
using Task = asio::awaitable<Result>;

TEST_CASE("blocking work gives its result to the handler", "[REQ-KISERVE-029]") {
    asio::thread_pool pool{1};
    TestServer server{[&](Request& req, Response& res) -> Task {
        const auto before = co_await asio::this_coro::executor;
        std::thread::id worker;
        const auto text = co_await asio::co_spawn(
            asio::make_strand(pool),
            [&]() -> asio::awaitable<std::string> {
                worker = std::this_thread::get_id();
                if (req.path() == "/throw") {
                    throw std::runtime_error("slow work failed");
                }
                co_return "result";
            },
            asio::use_awaitable);
        const bool back = before == co_await asio::this_coro::executor && worker != std::this_thread::get_id();
        co_return co_await res.text(back ? text : "on the wrong thread");
    }};
    Client client{server.endpoint};
    REQUIRE(client.request(get("/")).body == "result");
    REQUIRE(client.request(get("/throw")).status == 500);
    REQUIRE(server.errors().at(0).message.find("slow work failed") != std::string::npos);
}

TEST_CASE("other requests are answered while the pool is blocked", "[REQ-KISERVE-029]") {
    asio::thread_pool pool{1};
    std::promise<void> release;
    std::atomic<int> waiting = 0;
    TestServer server{[&](Request& req, Response& res) -> Task {
                          if (req.path() == "/slow") {
                              ++waiting;
                              co_await asio::co_spawn(
                                  asio::make_strand(pool),
                                  [&]() -> asio::awaitable<void> {
                                      release.get_future().wait();
                                      co_return;
                                  },
                                  asio::use_awaitable);
                          }
                          co_return co_await res.text("done");
                      },
                      {},
                      1};
    Client slow{server.endpoint};
    slow.send(get("/slow"));
    REQUIRE(eventually([&] { return waiting == 1; }));
    Client quick{server.endpoint};
    for (int n = 0; n < 10; ++n) {
        REQUIRE(quick.request(get("/")).body == "done");
    }
    release.set_value();
    REQUIRE(slow.read().body == "done");
}

TEST_CASE("a cancelled handler waits for blocking work that is using its request", "[REQ-KISERVE-029]") {
    asio::thread_pool pool{2};
    std::atomic<bool> started = false;
    std::atomic<bool> work_done = false;
    std::atomic<bool> handler_first = false;
    std::string seen;
    TestServer server{[&](Request& req, Response&) -> Task {
        co_await asio::co_spawn(
            asio::make_strand(pool),
            [&, stop = req.context().stop_token()]() -> asio::awaitable<void> {
                started = true;
                while (!stop.stop_requested()) {
                    std::this_thread::sleep_for(1ms);
                }
                std::this_thread::sleep_for(50ms);
                seen = req.path();  // the request must still exist
                work_done = true;
                co_return;
            },
            asio::use_awaitable);
        handler_first = !work_done;
        co_return Result{};
    }};
    Client client{server.endpoint};
    client.send(get("/still-here"));
    REQUIRE(eventually([&] { return started.load(); }));
    client.close();
    REQUIRE(eventually([&] { return work_done.load(); }));
    pool.join();
    REQUIRE(seen == "/still-here");
    REQUIRE_FALSE(handler_first);
}

TEST_CASE("one call in a handler can have its own time limit", "[REQ-KISERVE-023]") {
    TestServer server{[](Request&, Response& res) -> Task {
        const auto [exception, error] =
            co_await asio::co_spawn(co_await asio::this_coro::executor, pause(1h),
                                    asio::cancel_after(20ms, asio::as_tuple(asio::use_awaitable)));
        co_return co_await res.text(exception || error ? "gave up" : "waited");
    }};
    Client client{server.endpoint};
    REQUIRE(client.request(get("/")).body == "gave up");
}
