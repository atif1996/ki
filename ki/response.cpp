#include <ki/response.hpp>

#include <string>
#include <utility>

namespace ki {

Response::Response(std::unique_ptr<detail::ResponseTransport> transport) : transport_{std::move(transport)} {}

Result Response::require_pending(std::string_view action) const {
    if (state_ != State::headers_pending) {
        return std::unexpected(Error{.message = std::string{action} + " after the response headers were fixed"});
    }
    return {};
}

Result Response::set_header(std::string_view name, std::string_view value) {
    if (auto pending = require_pending("set_header"); !pending) {
        return pending;
    }
    return headers_.set(name, value);
}

Result Response::add_header(std::string_view name, std::string_view value) {
    if (auto pending = require_pending("add_header"); !pending) {
        return pending;
    }
    return headers_.add(name, value);
}

Result Response::remove_header(std::string_view name) {
    if (auto pending = require_pending("remove_header"); !pending) {
        return pending;
    }
    headers_.remove(name);
    return {};
}

Result Response::replace_headers(Headers headers) {
    if (auto pending = require_pending("set_headers"); !pending) {
        return pending;
    }
    headers_ = std::move(headers);
    return {};
}

Result Response::set_content_type(ContentType type) { return set_header("Content-Type", type.view()); }

Result Response::write_header(Status status) {
    if (auto pending = require_pending("write_header"); !pending) {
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

asio::awaitable<Result> Response::write(std::span<const std::byte> data) {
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

asio::awaitable<Result> Response::flush() {
    if (state_ == State::finished) {
        co_return Result{};
    }
    if (auto head = co_await send_head(); !head) {
        co_return head;
    }
    co_return co_await transport_->flush();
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

asio::awaitable<Result> BodyWriter::write(std::span<const std::byte> data) {
    if (!started_) {
        co_return started_;
    }
    co_return co_await response_->write(data);
}

asio::awaitable<Result> BodyWriter::write(std::string_view text) {
    co_return co_await write(std::as_bytes(std::span{text}));
}

asio::awaitable<Result> BodyWriter::flush() {
    if (!started_) {
        co_return started_;
    }
    co_return co_await response_->flush();
}

}  // namespace ki
