export module ki.test;

import std;
import ki;

export namespace ki::test {

// Recorded is what a client would have received, and how the handler ended.
struct Recorded {
    Status status = Status::ok;
    Headers headers{};
    std::string body{};
    std::size_t head_writes = 0;
    std::size_t flushes = 0;
    bool finished = false;
    Response::State state = Response::State::headers_pending;
    std::uint64_t bytes_written = 0;
    // result is what the handler returned. It is meaningful only if exception is empty.
    Result result{};
    std::exception_ptr exception{};  // NOLINT(bugprone-throw-keyword-missing): a member, not a forgotten throw
};

// make_request returns a request with an in-memory body, for use with Recorder. peer is what Request::peer returns.
Request make_request(std::string method, std::string target, Headers headers = {}, std::string body = {},
                     const asio::ip::tcp::endpoint& peer = {});

// Recorder runs a handler without a socket, like Go's httptest.ResponseRecorder.
class Recorder {
public:
    static Recorded run(const Handler& handler, Request& request);

    // With cancel_after, run cancels what the handler awaits after that time, as when a client disconnects.
    static Recorded run(const Handler& handler, Request& request, std::chrono::milliseconds cancel_after);

private:
    static Recorded run_impl(const Handler& handler, Request& request,
                             std::optional<std::chrono::milliseconds> cancel_after);
};

}  // namespace ki::test
