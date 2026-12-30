module ki;

import std;
import :detail.connection;
import ki.detail.client_address;
import ki.detail.deadline;

namespace ki {
namespace {

using asio::ip::tcp;
using detail::Connection;
using detail::Listener;
using detail::ServerState;
constexpr auto checked = asio::as_tuple(asio::use_awaitable);

std::expected<detail::ProxyTrust, Error> make_trust(const ClientAddress& choice) {
    if (const auto* sender = std::get_if<TrustSender>(&choice)) {
        return detail::ProxyTrust::sender(sender->proxies);
    }
    if (const auto* proxies = std::get_if<TrustedProxies>(&choice)) {
        return detail::ProxyTrust::ranges(proxies->ranges);
    }
    return detail::ProxyTrust{};
}

std::shared_ptr<ServerState> make_state(Handler handler, ServerOptions options) {
    auto state = std::make_shared<ServerState>();
    if (!handler) {
        state->registration_errors = [] { return std::vector<Error>{{.message = "the server has no handler"}}; };
    }
    state->handler =
        options.request_timeout ? timeout(*options.request_timeout)(std::move(handler)) : std::move(handler);
    if (auto trust = make_trust(options.client_address)) {
        state->trust = std::move(*trust);
    } else {
        state->invalid_option = std::move(trust.error());
    }
    state->options = std::move(options);
    return state;
}

// add registers a connection, unless the server is stopping.
std::shared_ptr<Connection> add(const std::shared_ptr<ServerState>& state, tcp::socket socket,
                                const tcp::endpoint& peer) {
    const std::scoped_lock lock{state->mutex};
    if (state->stopping) {
        return {};
    }
    const auto id = state->next_id++;
    auto connection = std::make_shared<Connection>(state, std::move(socket), peer, id);
    state->connections.emplace(id, connection);
    return connection;
}

asio::awaitable<void> accept(std::shared_ptr<ServerState> state, std::shared_ptr<Listener> listener) {
    co_await asio::this_coro::throw_if_cancelled(false);
    constexpr std::chrono::milliseconds first_wait{5};
    constexpr std::chrono::milliseconds longest_wait{1000};
    auto wait = first_wait;
    while (!state->stopping) {
        // From accepting, because a client that has already left has no address to ask the socket for.
        tcp::endpoint peer;
        auto [error, socket] = co_await listener->acceptor.async_accept(
            asio::any_io_executor{asio::make_strand(listener->executor)}, peer, checked);
        if (state->stopping || error == asio::error::operation_aborted) {
            break;
        }
        if (error == asio::error::connection_aborted) {
            continue;
        }
        if (error) {
            // Most likely too many open files, which passes as connections close.
            state->report({.message = "cannot accept a connection", .cause = error});
            listener->retry.expires_after(wait);
            (void)co_await listener->retry.async_wait(checked);
            wait = std::min(wait * 2, longest_wait);
            continue;
        }
        wait = first_wait;
        std::error_code ignored;
        (void)socket.set_option(tcp::no_delay{true}, ignored);
        if (auto connection = add(state, std::move(socket), peer)) {
            const auto executor = connection->executor();
            asio::co_spawn(executor, Connection::run(std::move(connection)), asio::detached);
        }
    }
}

// live returns the connections or listeners that still exist.
std::vector<std::shared_ptr<Connection>> live_connections(ServerState& state) {
    std::vector<std::shared_ptr<Connection>> live;
    const std::scoped_lock lock{state.mutex};
    for (const auto& [id, weak] : state.connections) {
        if (auto connection = weak.lock()) {
            live.push_back(std::move(connection));
        }
    }
    return live;
}

std::vector<std::shared_ptr<Listener>> live_listeners(ServerState& state) {
    std::vector<std::shared_ptr<Listener>> live;
    const std::scoped_lock lock{state.mutex};
    for (const auto& weak : state.listeners) {
        if (auto listener = weak.lock()) {
            live.push_back(std::move(listener));
        }
    }
    return live;
}

bool is_idle(ServerState& state) {
    const std::scoped_lock lock{state.mutex};
    return state.connections.empty() && std::ranges::all_of(state.listeners, &std::weak_ptr<Listener>::expired);
}

}  // namespace

Server::Server(const Router& router, ServerOptions options) : state_{make_state(router, std::move(options))} {
    state_->registration_errors = [router] { return router.errors(); };
    Router{router}.freeze();
}

Server::Server(const HostRouter& router, ServerOptions options) : state_{make_state(router, std::move(options))} {
    state_->registration_errors = [router] { return router.errors(); };
    HostRouter{router}.freeze();
}

Server::Server(Handler handler, ServerOptions options) : state_{make_state(std::move(handler), std::move(options))} {}

std::expected<tcp::endpoint, Error> Server::listen(asio::any_io_executor executor, const tcp::endpoint& endpoint) {
    if (state_->registration_errors) {
        if (auto errors = state_->registration_errors(); !errors.empty()) {
            return std::unexpected(std::move(errors.front()));
        }
    }
    if (state_->invalid_option) {
        return std::unexpected(*state_->invalid_option);
    }
    if (state_->stopping) {
        return std::unexpected(Error{.message = "the server was shut down"});
    }
    const auto strand = asio::make_strand(executor);
    auto listener = std::make_shared<Listener>(Listener{
        .executor = std::move(executor), .acceptor = tcp::acceptor{strand}, .retry = asio::steady_timer{strand}});
    auto& acceptor = listener->acceptor;
    std::error_code error;
    const auto failed = [&error](std::string_view what) {
        return std::unexpected(Error{.message = std::string{what} + ": " + error.message(), .cause = error});
    };
    if (acceptor.open(endpoint.protocol(), error); error) {
        return failed("cannot open a socket");
    }
#if !defined(_WIN32)
    // Lets a restarted server take its port back at once. On Windows it would let another program take it.
    if (acceptor.set_option(asio::socket_base::reuse_address{true}, error); error) {
        return failed("cannot set a socket option");
    }
#endif
    if (acceptor.bind(endpoint, error); error) {
        return failed("cannot bind the address");
    }
    if (acceptor.listen(asio::socket_base::max_listen_connections, error); error) {
        return failed("cannot listen");
    }
    auto bound = acceptor.local_endpoint(error);
    if (error) {
        return failed("cannot read the address");
    }
    {
        const std::scoped_lock lock{state_->mutex};
        state_->listeners.push_back(listener);
    }
    asio::co_spawn(strand, accept(state_, std::move(listener)), asio::detached);
    return bound;
}

asio::awaitable<Result> Server::shutdown(std::chrono::steady_clock::duration limit) {
    const auto state = state_;
    const auto deadline = detail::deadline_after(limit);
    {
        // Under the lock, so that no connection is added after those below are listed.
        const std::scoped_lock lock{state->mutex};
        state->stopping = true;
    }
    for (auto& listener : live_listeners(*state)) {
        const auto executor = listener->acceptor.get_executor();
        asio::post(executor, [listener = std::move(listener)] {
            std::error_code ignored;
            (void)listener->acceptor.close(ignored);
            listener->retry.cancel();
        });
    }
    for (auto& connection : live_connections(*state)) {
        const auto executor = connection->executor();
        asio::post(executor, [connection = std::move(connection)] { connection->drain(); });
    }

    // Polling, as Go's Shutdown does, needs no signal from every connection's strand to this one.
    asio::steady_timer timer{co_await asio::this_coro::executor};
    std::chrono::steady_clock::duration wait = std::chrono::milliseconds{1};
    while (!is_idle(*state)) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            for (auto& connection : live_connections(*state)) {
                const auto executor = connection->executor();
                asio::post(executor, [connection = std::move(connection)] { connection->stop(); });
            }
            co_return std::unexpected(Error{.status = Status::service_unavailable,
                                            .message = "requests were still in progress at the deadline",
                                            .cause = std::make_error_code(std::errc::timed_out)});
        }
        timer.expires_after(std::min(wait, deadline - now));
        if (const auto [error] = co_await timer.async_wait(checked); error) {
            co_return std::unexpected(Error{.message = "shutdown was cancelled", .cause = error});
        }
        wait = std::min<std::chrono::steady_clock::duration>(wait * 2, std::chrono::milliseconds{50});
    }
    co_return Result{};
}

}  // namespace ki
