module ki;

import std;

namespace ki {
namespace {

// IdSource makes IDs from a random number, which differs between processes, and a count.
class IdSource {
public:
    std::string next() { return std::format("{:016x}-{:06}", prefix_, ++count_); }

private:
    static std::uint64_t random() {
        std::random_device device;
        return (std::uint64_t{device()} << 32U) | device();
    }

    std::uint64_t prefix_ = random();
    std::atomic<std::uint64_t> count_ = 0;
};

bool is_usable(std::string_view id) {
    constexpr std::size_t longest = 128;
    constexpr std::string_view allowed = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-_.:/+=@";
    return !id.empty() && id.size() <= longest && id.find_first_not_of(allowed) == std::string_view::npos;
}

}  // namespace

Middleware request_id() {
    return [ids = std::make_shared<IdSource>()](Handler next) -> Handler {
        return [ids, next = std::move(next)](Request& req, Response& res) -> asio::awaitable<Result> {
            if (req.id().empty()) {
                const auto sent = req.headers().get_all("X-Request-Id");
                req.set_id(sent.size() == 1 && is_usable(sent.front()) ? std::string{sent.front()} : ids->next());
            }
            co_return co_await next(req, res);
        };
    };
}

}  // namespace ki
