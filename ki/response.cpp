module ki;

import std;
import ki.detail.media_type;

namespace ki {

std::string detail::error_body(const Error& error) {
    if (!error.message.empty()) {
        return error.message + "\n";
    }
    const auto reason = reason_phrase(error_status(error.status));
    return std::format("{}\n", reason.empty() ? "Unnamed" : reason);
}

void detail::ResponseEnd::add(Response& response, Callback callback) {
    response.at_end_.push_back(std::move(callback));
}

void detail::ResponseEnd::run(Response& response, const Sent& sent) noexcept {
    for (const auto& callback : std::exchange(response.at_end_, {})) {
        try {
            callback(sent);
        } catch (...) {  // NOLINT(bugprone-empty-catch): the response is over, so there is nobody left to tell
        }
    }
}

Response::Response(std::unique_ptr<detail::ResponseTransport> transport) : transport_{std::move(transport)} {}

Result Response::require_pending() const {
    if (state_ != State::headers_pending) {
        return std::unexpected(Error{.message = "the response headers were already fixed"});
    }
    return {};
}

Result Response::set_headers(Headers headers) {
    if (auto pending = require_pending(); !pending) {
        return pending;
    }
    for (const auto& [name, value] : headers) {
        if (!valid_header_name(name) || !valid_header_value(value)) {
            return std::unexpected(Error{.message = "invalid header"});
        }
    }
    headers_ = std::move(headers);
    return {};
}

Result Response::set_content_type(ContentType type) {
    if (auto pending = require_pending(); !pending) {
        return pending;
    }
    if (!detail::media_type(type.view())) {
        return std::unexpected(Error{.message = "invalid content type"});
    }
    return headers_.set("Content-Type", type.view());
}

Result Response::write_header(Status status) {
    if (auto pending = require_pending(); !pending) {
        return pending;
    }
    status_ = status;
    state_ = State::headers_fixed;
    return {};
}

asio::awaitable<Result> Response::send_head() {
    if (state_ == State::headers_pending) {
        state_ = State::headers_fixed;
    }
    if (head_sent_) {
        co_return Result{};
    }
    head_sent_ = true;
    co_return co_await transport_->write_head(status_, headers_);
}

asio::awaitable<Result> Response::write(Result started, std::span<const std::byte> data) {
    if (!started) {
        co_return started;
    }
    if (state_ == State::finished) {
        co_return std::unexpected(Error{.message = "write after the response finished"});
    }
    if (auto head = co_await send_head(); !head) {
        co_return head;
    }
    auto written = co_await transport_->write_body(data);
    if (written) {
        bytes_written_ += data.size();
    }
    co_return written;
}

asio::awaitable<Result> Response::flush(Result started) {
    if (!started) {
        co_return started;
    }
    if (state_ == State::finished) {
        co_return Result{};
    }
    if (auto head = co_await send_head(); !head) {
        co_return head;
    }
    co_return co_await transport_->flush();
}

asio::awaitable<Result> Response::write_owned(Result started, std::string text) {
    co_return co_await write(std::move(started), std::as_bytes(std::span{text}));
}

asio::awaitable<Result> Response::finish() {
    if (state_ == State::finished) {
        co_return Result{};
    }
    if (auto head = co_await send_head(); !head) {
        co_return head;
    }
    state_ = State::finished;
    co_return co_await transport_->finish();
}

BodyWriter Response::writer(Status status, ContentType type) {
    auto started = set_content_type(type);
    if (started) {
        started = write_header(status);
    }
    return {*this, std::move(started)};
}

asio::awaitable<Result> Response::text(std::string_view body) {
    co_return co_await writer(Status::ok, mime::text).write(body);
}

asio::awaitable<Result> Response::text_owned(std::string body) { co_return co_await text(std::string_view{body}); }

asio::awaitable<Result> BodyWriter::write(std::span<const std::byte> data) { return response_->write(started_, data); }

asio::awaitable<Result> BodyWriter::write(std::string_view text) { return write(std::as_bytes(std::span{text})); }

asio::awaitable<Result> BodyWriter::write_owned(std::string text) {
    return response_->write_owned(started_, std::move(text));
}

asio::awaitable<Result> BodyWriter::flush() { return response_->flush(started_); }

}  // namespace ki
