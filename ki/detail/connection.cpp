module ki;

import std;
import :detail.connection;
import :detail.cancellable;
import ki.detail.deadline;
import ki.detail.http_date;
import ki.detail.strings;

namespace ki::detail {
namespace {

using asio::ip::tcp;
constexpr auto checked = asio::as_tuple(asio::use_awaitable);

// How long a closing connection goes on taking in what the client still sends. Closing at once would reset it, and
// the client could lose the response telling it why.
constexpr std::chrono::milliseconds linger_time{500};
// The most to send at once. Windows reports a send only when it has taken all of it, so a slow client would seem to
// stall during a larger one.
#if defined(_WIN32)
constexpr std::size_t most_sent = std::size_t{64} << 10U;
#else
constexpr std::size_t most_sent = std::size_t{1} << 30U;
#endif

Error cancelled() {
    return {.status = Status::service_unavailable, .message = "cancelled", .cause = asio::error::operation_aborted};
}

asio::awaitable<bool> is_cancelled() {
    const auto state = co_await asio::this_coro::cancellation_state;
    co_return state.cancelled() != asio::cancellation_type::none;
}

std::string_view reason_or_unnamed(Status status) {
    const auto reason = reason_phrase(status);
    return reason.empty() ? "Unnamed" : reason;
}

// has_token is whether a comma-separated header names token. With arguments, it may have one, as in
// private="Set-Cookie".
bool has_token(const Headers& headers, std::string_view name, std::string_view token, bool arguments = false) {
    for (auto rest : headers.get_all(name)) {
        while (!rest.empty()) {
            const auto comma = std::min(rest.find(','), rest.size());
            auto item = sub(rest, 0, comma);
            rest = sub(rest, comma + 1);
            const auto first = std::min(item.find_first_not_of(" \t"), item.size());
            item = sub(item, first, item.find_last_not_of(" \t") + 1 - first);
            if (arguments) {
                item = sub(item, 0, item.find('='));
            }
            if (equals_ignore_case(item, token)) {
                return true;
            }
        }
    }
    return false;
}

// EndOfResponse runs a response's callbacks when the request's coroutine ends, also when the executor destroys it.
class EndOfResponse {
public:
    EndOfResponse(Response& response, const Sent& sent) : response_{response}, sent_{sent} {}
    EndOfResponse(const EndOfResponse&) = delete;
    EndOfResponse& operator=(const EndOfResponse&) = delete;
    EndOfResponse(EndOfResponse&&) = delete;
    EndOfResponse& operator=(EndOfResponse&&) = delete;
    ~EndOfResponse() { ResponseEnd::run(response_, sent_); }

private:
    Response& response_;
    const Sent& sent_;
};

}  // namespace

// Body gives a handler the current request's body as it arrives.
class Connection::Body final : public BodySource {
public:
    explicit Body(Connection& connection) : c_{connection} {}

    asio::awaitable<std::expected<std::size_t, Error>> read(std::span<std::byte> to) override {
        if (co_await is_cancelled()) {
            co_return std::unexpected(cancelled());
        }
        while (c_.body_taken_ == c_.body_.size()) {
            c_.body_.clear();
            c_.body_taken_ = 0;
            if (c_.request_complete_) {
                co_return std::size_t{0};
            }
            // Before waiting, as this also reports what an earlier parse found malformed.
            if (auto parsed = c_.parse_body(); !parsed) {
                co_return std::unexpected(std::move(parsed.error()));
            }
            if (c_.body_.empty() && !c_.request_complete_) {
                if (std::exchange(c_.expects_continue_, false)) {
                    std::array parts{asio::buffer(std::string_view{"HTTP/1.1 100 Continue\r\n\r\n"})};
                    if (auto sent = co_await c_.write_all(parts); !sent) {
                        co_return std::unexpected(std::move(sent.error()));
                    }
                }
                c_.set_deadline(c_.read_deadline_, c_.server_->options.stall_timeout);
                auto more = co_await c_.more_body();
                c_.read_deadline_.reset();
                if (!more) {
                    co_return std::unexpected(std::move(more.error()));
                }
            }
        }
        const auto part = std::as_bytes(std::span{c_.body_}).subspan(c_.body_taken_);
        const auto n = std::min(part.size(), to.size());
        std::ranges::copy(part.first(n), to.begin());
        c_.body_taken_ += n;
        co_return n;
    }

private:
    Connection& c_;
};

// Writer sends one response. It holds the head back until the body outgrows whole_response, is flushed or ends, so
// that it can say how long a short response is and an error can still replace it.
class Connection::Writer final : public ResponseTransport {
public:
    Writer(Connection& connection, bool is_head, bool& keep_alive, bool& sent, Sent& on_wire)
        : c_{connection}, is_head_{is_head}, keep_alive_{keep_alive}, sent_{sent}, on_wire_{on_wire} {}

    asio::awaitable<Result> write_head(Status status, const Headers& headers) override {
        const auto code = static_cast<unsigned>(status);
        if (code < 200 || code > 999) {
            co_return broken("a response's status must be from 200 to 999");
        }
        status_ = status;
        headers_ = headers;
        bodiless_ = status == Status::no_content || status == Status::not_modified;
        const auto lengths = headers.get_all("Content-Length");
        if (!lengths.empty()) {
            std::uint64_t length = 0;
            const auto text = lengths.front();
            const auto end = std::to_address(text.end());
            const auto [stop, error] = std::from_chars(std::to_address(text.begin()), end, length);
            if (lengths.size() > 1 || error != std::errc{} || stop != end) {
                co_return broken("invalid Content-Length set by the handler");
            }
            declared_ = length;
        }
        co_return Result{};
    }

    asio::awaitable<Result> write_body(std::span<const std::byte> data) override {
        if (failure_) {
            co_return std::unexpected(*failure_);
        }
        written_ += data.size();
        if (bodiless_ && !data.empty()) {
            co_return broken("this status allows no body");
        }
        if (declared_ && written_ > *declared_) {
            co_return broken("the handler wrote more than its Content-Length");
        }
        if (is_head_ || data.empty()) {
            co_return Result{};
        }
        if (!sent_ && pending_.size() + data.size() <= whole_response) {
            const auto before = pending_.size();
            pending_.resize(before + data.size());
            std::ranges::copy(data, std::as_writable_bytes(std::span{pending_}).subspan(before).begin());
            co_return Result{};
        }
        co_return co_await send(data, false);
    }

    asio::awaitable<Result> flush() override {
        if (failure_) {
            co_return std::unexpected(*failure_);
        }
        co_return sent_&& pending_.empty() ? Result{} : co_await send({}, false);
    }

    asio::awaitable<Result> finish() override {
        if (failure_) {
            co_return std::unexpected(*failure_);
        }
        if (declared_ && written_ < *declared_ && !is_head_ && !bodiless_) {
            co_return broken("the handler wrote less than its Content-Length");
        }
        co_return co_await send({}, true);
    }

private:
    Result broken(std::string_view why) {
        failure_ = Error{.message = std::string{why}, .cause = std::make_error_code(std::errc::protocol_error)};
        return std::unexpected(*failure_);
    }

    asio::awaitable<Result> send(std::span<const std::byte> data, bool last) {
        std::string head;
        if (!sent_) {
            if (co_await c_.must_stop()) {
                failure_ = cancelled();
                co_return std::unexpected(*failure_);
            }
            head = commit(last);
        }
        const auto size = pending_.size() + data.size();
        std::string chunk;
        std::string_view end;
        if (chunked_) {
            if (size > 0) {
                chunk = std::format("{:x}\r\n", size);
            }
            end = size > 0 ? (last ? "\r\n0\r\n\r\n" : "\r\n") : (last ? "0\r\n\r\n" : "");
        }
        std::array parts{asio::const_buffer{asio::buffer(head)}, asio::const_buffer{asio::buffer(chunk)},
                         asio::const_buffer{asio::buffer(pending_)}, asio::const_buffer{data.data(), data.size()},
                         asio::const_buffer{asio::buffer(end)}};
        Progress progress{
            .sent = on_wire_, .status = status_, .framing_left = head.size() + chunk.size(), .body_left = size};
        auto sent = co_await c_.write_all(parts, &progress);
        pending_.clear();
        if (!sent) {
            failure_ = sent.error();
        }
        co_return sent;
    }

    // commit decides how the body's end is marked and whether the connection goes on, and returns the head.
    std::string commit(bool last) {
        // What has arrived of the request may be all of it. If not, reading the rest could take forever.
        if (!c_.request_complete_ && (!c_.parse_body() || !c_.request_complete_)) {
            keep_alive_ = false;
        }
        if (c_.server_->stopping || has_token(headers_, "Connection", "close")) {
            keep_alive_ = false;
        }
        c_.expects_continue_ = false;

        if (status_ == Status::no_content) {
            headers_.remove("Content-Length");
        } else if (!declared_ && !bodiless_) {
            if (last && (!is_head_ || written_ > 0)) {
                (void)headers_.set("Content-Length", std::to_string(written_));
            } else if (!is_head_) {
                chunked_ = true;
            }
        }
        headers_.remove("Connection");
        headers_.remove("Transfer-Encoding");
        if (!headers_.contains("Date")) {
            (void)headers_.set("Date",
                               http_date(std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now())));
        }

        auto head = std::format("HTTP/1.1 {} {}\r\n", static_cast<unsigned>(status_), reason_or_unnamed(status_));
        for (const auto& [name, value] : headers_) {
            head.append(name).append(": ").append(value).append("\r\n");
        }
        if (chunked_) {
            head += "Transfer-Encoding: chunked\r\n";
        }
        if (!keep_alive_) {
            head += "Connection: close\r\n";
        }
        head += "\r\n";
        sent_ = true;
        return head;
    }

    Connection& c_;
    bool is_head_;
    bool& keep_alive_;
    bool& sent_;  // whether the head is on its way
    Sent& on_wire_;
    Status status_ = Status::ok;
    Headers headers_{};
    std::string pending_{};
    std::optional<std::uint64_t> declared_{};
    std::uint64_t written_ = 0;
    bool bodiless_ = false;
    bool chunked_ = false;
    // Why the response cannot go on. Everything after fails with it, since ending the response as usual would make it
    // look complete.
    std::optional<Error> failure_{};
};

asio::awaitable<void> Connection::run(std::shared_ptr<Connection> self) {
    co_await asio::this_coro::throw_if_cancelled(false);
    auto next = Next::request;
    while (next == Next::request) {
        next = co_await self->read_head() ? co_await self->serve_request() : Next::close;
    }
    co_await self->close();
    self->read_deadline_.reset();
    self->watchdog_.cancel();
}

asio::awaitable<bool> Connection::read_head() {
    parser_.reset();
    body_.clear();
    body_taken_ = 0;
    request_complete_ = false;
    idle_ = input_.empty();
    const bool first = std::exchange(first_, false);
    if (idle_) {
        if (server_->stopping) {
            co_return false;
        }
        set_deadline(read_deadline_, first ? server_->options.header_timeout : server_->options.idle_timeout);
        if (!co_await more_input()) {
            co_return false;
        }
    }
    if (!first) {
        set_deadline(read_deadline_, server_->options.header_timeout);
    }
    while (true) {
        const auto [event, used] = parser_.parse(input_, body_);
        input_ = sub(input_, used);
        if (event == Http1Parser::Event::head) {
            read_deadline_.reset();
            co_return true;
        }
        if (event != Http1Parser::Event::need_input) {
            read_deadline_.reset();
            co_await refuse(parser_.error_status());
            co_return false;
        }
        if (!co_await more_input()) {
            co_return false;
        }
    }
}

asio::awaitable<Connection::Next> Connection::serve_request() {
    const auto head = std::move(parser_.head());
    // Taking in what came with the head tells whether the request is complete, and so whether the client leaving can
    // be seen while the handler works. A malformed body is the handler's to find, if it reads that far.
    (void)parse_body();
    expects_continue_ = head.has_body && has_token(head.headers, "Expect", "100-continue");

    Request request{head.method, head.target, head.headers, std::make_unique<Body>(*this), peer_};
    if (request.target_error()) {
        co_await refuse(Status::bad_request);
        co_return Next::close;
    }
    request.limit_body(server_->options.max_body);
    find_client(request);

    bool keep_alive = head.keep_alive && server_->options.keep_alive;
    bool sent = false;
    Sent on_wire;
    Response response{std::make_unique<Writer>(*this, head.method == "HEAD", keep_alive, sent, on_wire)};
    const EndOfResponse at_end{response, on_wire};
    context_ = request.context();
    auto ended = co_await run_cancellable(server_->handler, request, response, cancel_);
    context_.reset();
    late_cause_.reset();
    // Only for a response that was not sent: a client may leave as soon as it has all of it.
    const auto record_late_cause = [&] {
        if (late_cause_) {
            request.context().cancel(*late_cause_);
        }
    };

    if (ended.exception) {
        std::string what = "the handler threw an exception";
        try {
            std::rethrow_exception(ended.exception);
        } catch (const std::exception& e) {
            what = std::format("the handler threw an exception: {}", e.what());
        } catch (...) {  // NOLINT(bugprone-empty-catch): what already says all there is to say
        }
        server_->report({.message = std::move(what)});
        ended.result = std::unexpected(Error{});
        keep_alive = false;
    } else if (ended.result) {
        ended.result = co_await response.finish();
        if (!ended.result) {
            record_late_cause();
        }
    }
    if (!ended.result && !ended.exception) {
        // What a client did to its own request is not news, unless it cut a response short by stalling.
        const auto& cause = ended.result.error().cause;
        const bool by_client =
            (client_left_ || (timed_out_ && !sent)) && (!cause || cause == std::errc::operation_canceled);
        if ((cause || sent) && !by_client) {
            server_->report(ended.result.error());
        }
    }
    if (timed_out_) {
        co_return Next::close;
    }
    if (!ended.result) {
        if (sent) {
            co_return Next::close;
        }
        if (!co_await answer(head, response.headers(), ended.result.error(), keep_alive, on_wire)) {
            record_late_cause();
            co_return Next::close;
        }
        co_return keep_alive ? Next::request : Next::close;
    }
    co_return keep_alive && !client_left_ ? Next::request : Next::close;
}

void Connection::find_client(Request& request) {
    const auto& choice = server_->options.client_address;
    const auto& peer = peer_.address();
    const auto client = server_->trust.client(peer, request.headers());
    request.set_client(client.address);
    request.set_https(client.https);

    if (std::holds_alternative<DirectClients>(choice) || server_->trust.trusts(peer) ||
        !request.headers().contains("X-Forwarded-For") || server_->warned_of_proxy.exchange(true)) {
        return;
    }
    const auto why = std::holds_alternative<std::monostate>(choice)
                         ? "ServerOptions::client_address is not set. If it is from your proxy, set ki::TrustSender or "
                           "ki::TrustedProxies"
                         : "that address is not in ki::TrustedProxies. If it is your proxy, add it";
    server_->report({.message = std::format("X-Forwarded-For from {} is not used, because {}. See "
                                            "docs/behind-a-proxy.md",
                                            plain(peer).to_string(), why)});
}

asio::awaitable<bool> Connection::answer(const RequestHead& head, const Headers& prepared, const Error& error,
                                         bool& keep_alive, Sent& on_wire) {
    bool sent = false;
    Response response{std::make_unique<Writer>(*this, head.method == "HEAD", keep_alive, sent, on_wire)};
    // Headers from middleware still apply, but not those that described the response being replaced.
    auto headers = prepared;
    const bool secret =
        has_token(prepared, "Cache-Control", "no-store", true) || has_token(prepared, "Cache-Control", "private", true);
    for (const auto* name :
         {"Content-Length", "Content-Encoding", "Content-Range", "Content-Disposition", "Content-Location",
          "Content-Language", "Content-Digest", "Repr-Digest", "Digest", "Accept-Ranges", "ETag", "Last-Modified",
          "Cache-Control", "CDN-Cache-Control", "Expires"}) {
        headers.remove(name);
    }
    if (secret) {
        (void)headers.set("Cache-Control", "no-store");
    }
    (void)headers.set("X-Content-Type-Options", "nosniff");
    (void)response.set_headers(std::move(headers));
    auto out = response.writer(error_status(error.status), mime::text);
    co_return co_await out.write(error_body(error)) && co_await response.finish();
}

asio::awaitable<void> Connection::refuse(Status status) {
    const auto body = std::format("{} {}\n", static_cast<unsigned>(status), reason_or_unnamed(status));
    const auto text = std::format(
        "HTTP/1.1 {} {}\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Length: {}\r\nConnection: "
        "close\r\n\r\n{}",
        static_cast<unsigned>(status), reason_or_unnamed(status), body.size(), body);
    std::array parts{asio::buffer(std::string_view{text})};
    request_complete_ = false;
    (void)co_await write_all(parts);
}

asio::awaitable<void> Connection::close() {
    std::error_code ignored;
    if (socket_.is_open() && !read_error_) {
        (void)socket_.shutdown(tcp::socket::shutdown_send, ignored);
        // Closing with input unread resets the connection, and the client can lose the response.
        if ((!request_complete_ || !input_.empty()) && !idle_) {
            set_deadline(read_deadline_, linger_time);
            do {
                input_ = {};
            } while (co_await more_input());
        }
    }
    (void)socket_.close(ignored);
}

// The one outstanding read is not tied to who waits for it: while a handler works on a request that has fully arrived,
// the same read notices the client leaving or takes in the next request.
void Connection::start_read() {
    if (reading_ || read_error_ || !input_.empty()) {
        return;
    }
    reading_ = true;
    socket_.async_read_some(asio::buffer(buffer_), [self = shared_from_this()](std::error_code error, std::size_t n) {
        self->reading_ = false;
        self->read_error_ = error;
        if (!error) {
            self->input_ = std::string_view{self->buffer_.data(), n};
            self->idle_ = false;
        } else if (error != asio::error::operation_aborted && !self->timed_out_) {
            self->client_left_ = true;
            self->cancel_request(CancelCause::client_left);
        }
        self->read_done_.cancel();
    });
}

asio::awaitable<Result> Connection::more_input() { return wait_for_input(false); }

asio::awaitable<Result> Connection::more_body() { return wait_for_input(true); }

asio::awaitable<Result> Connection::wait_for_input(bool for_body) {
    const auto parsed_meanwhile = [&] { return for_body && (request_complete_ || !body_.empty()); };
    start_read();
    while (reading_ && !parsed_meanwhile()) {
        (void)co_await read_done_.async_wait(checked);
        if (reading_ && co_await is_cancelled()) {
            co_return std::unexpected(cancelled());
        }
    }
    if (read_error_ && !parsed_meanwhile()) {
        const bool was_cancelled = context_ && context_->get().cause();
        co_return std::unexpected(Error{.status = timed_out_ ? Status::request_timeout : Status::bad_request,
                                        .message = "the client stopped sending",
                                        .cause = was_cancelled ? cancelled().cause : read_error_});
    }
    co_return Result{};
}

Result Connection::parse_body() {
    const auto [event, used] = parser_.parse(input_, body_);
    input_ = sub(input_, used);
    if (event == Http1Parser::Event::failed) {
        return std::unexpected(Error{.status = parser_.error_status(), .message = "malformed request body"});
    }
    if (event == Http1Parser::Event::complete) {
        request_complete_ = true;
        start_read();
    }
    return {};
}

std::optional<std::chrono::steady_clock::duration> Connection::time_left() const {
    const auto deadline = context_ ? context_->get().deadline() : std::nullopt;
    return deadline ? std::optional{*deadline - std::chrono::steady_clock::now()} : std::nullopt;
}

bool Connection::out_of_time() const {
    const auto left = time_left();
    return left && *left <= std::chrono::steady_clock::duration::zero();
}

asio::awaitable<bool> Connection::must_stop() {
    if (!client_left_) {
        co_return co_await is_cancelled();
    }
    // A client that closed only its sending side, which looks the same as leaving, still gets its response in the
    // time allowed.
    co_return out_of_time();
}

asio::awaitable<Result> Connection::write_all(std::span<asio::const_buffer> parts, Progress* progress) {
    while (asio::buffer_size(parts) > 0) {
        if (co_await must_stop()) {
            co_return std::unexpected(cancelled());
        }
        const auto stall = server_->options.stall_timeout;
        set_deadline(write_deadline_, std::min(stall, time_left().value_or(stall)));
        asio::const_buffer start;
        std::span<const asio::const_buffer> next = parts;
        if (asio::buffer_size(parts) > most_sent) {
            const auto first = std::ranges::find_if(parts, [](const auto& part) { return part.size() > 0; });
            start = asio::buffer(*first, most_sent);
            next = {&start, 1};
        }
        // Not cancelled with the handler, as a client that closed only its sending side cancels that too.
        auto [error, n] =
            co_await socket_.async_write_some(next, asio::bind_cancellation_slot(asio::cancellation_slot{}, checked));
        write_deadline_.reset();
        if (progress != nullptr && n > 0) {
            progress->add(n);
        }
        if (error && context_ && context_->get().cause()) {
            // On Windows, closing the socket ends the send as if the client had reset the connection.
            co_return std::unexpected(cancelled());
        }
        if (error) {
            co_return std::unexpected(Error{.message = "the client stopped receiving", .cause = error});
        }
        for (auto& part : parts) {
            const auto used = std::min(n, part.size());
            part += used;
            n -= used;
        }
    }
    co_return Result{};
}

void Connection::set_deadline(Deadline& deadline, std::chrono::steady_clock::duration limit) {
    deadline = deadline_after(limit);
    // Moving a timer costs more than letting it wake early and look again.
    if (!watching_ || watchdog_.expiry() > *deadline) {
        wait_until(*deadline);
    }
}

Connection::Deadline Connection::next_deadline() const {
    if (read_deadline_ && write_deadline_) {
        return std::min(*read_deadline_, *write_deadline_);
    }
    return read_deadline_ ? read_deadline_ : write_deadline_;
}

void Connection::wait_until(std::chrono::steady_clock::time_point time) {
    watching_ = true;
    watchdog_.expires_at(time);
    watchdog_.async_wait([self = shared_from_this()](std::error_code error) {
        if (error) {
            return;
        }
        self->watching_ = false;
        const auto deadline = self->next_deadline();
        if (!deadline) {
            return;
        }
        if (std::chrono::steady_clock::now() < *deadline) {
            self->wait_until(*deadline);
            return;
        }
        self->timed_out_ = true;
        self->cancel_request(self->out_of_time() ? CancelCause::deadline_passed : CancelCause::client_stalled);
        (void)self->socket_.close(error);
    });
}

void Connection::cancel_request(CancelCause cause) {
    if (context_) {
        context_->get().cancel(cause);
        cancel_.emit(asio::cancellation_type::terminal);
    } else if (!late_cause_) {
        late_cause_ = cause;
    }
}

void Connection::drain() {
    if (idle_) {
        std::error_code ignored;
        (void)socket_.close(ignored);
    }
}

void Connection::stop() {
    cancel_request(CancelCause::server_stopping);
    std::error_code ignored;
    (void)socket_.close(ignored);
}

}  // namespace ki::detail
