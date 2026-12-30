export module ki:transport;

import std;
import ki.asio;
import ki.http;

export namespace ki::detail {

// A response that ends within whole_response bytes is sent whole, with a Content-Length; a longer one of unknown length
// is chunked. Until then an error can replace it, unless it was flushed.
inline constexpr std::size_t whole_response = std::size_t{4} << 10U;

// BodySource supplies a request body to Request. read returns 0 at the end of the body.
class BodySource {
public:
    BodySource() = default;
    BodySource(const BodySource&) = delete;
    BodySource& operator=(const BodySource&) = delete;
    BodySource(BodySource&&) = delete;
    BodySource& operator=(BodySource&&) = delete;
    virtual ~BodySource() = default;

    virtual asio::awaitable<std::expected<std::size_t, Error>> read(std::span<std::byte> buffer) = 0;
};

// ResponseTransport carries a Response to its destination. write_head is called once, before any body.
class ResponseTransport {
public:
    ResponseTransport() = default;
    ResponseTransport(const ResponseTransport&) = delete;
    ResponseTransport& operator=(const ResponseTransport&) = delete;
    ResponseTransport(ResponseTransport&&) = delete;
    ResponseTransport& operator=(ResponseTransport&&) = delete;
    virtual ~ResponseTransport() = default;

    virtual asio::awaitable<Result> write_head(Status status, const Headers& headers) = 0;
    virtual asio::awaitable<Result> write_body(std::span<const std::byte> data) = 0;
    virtual asio::awaitable<Result> flush() = 0;
    virtual asio::awaitable<Result> finish() = 0;
};

}  // namespace ki::detail
