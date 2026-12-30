export module ki:request;

import std;
import ki.asio;
import :context;
import ki.http;
import :mime;
import :query;
import :route_context;
import :transport;

export namespace ki {

struct FormOptions {
    // max_body limits the size of a URL-encoded form.
    std::size_t max_body = std::size_t{10} << 20U;
    QueryOptions query{};
};

struct ParsedForm {
    QueryValues form{};
    QueryValues post_form{};
    std::optional<Error> error{};
};

// Request is one HTTP request as seen by handlers and middleware.
class Request {
public:
    Request(std::string method, std::string target, Headers headers = {}, std::unique_ptr<detail::BodySource> body = {},
            asio::ip::tcp::endpoint peer = {});

    [[nodiscard]] std::string_view method() const noexcept { return method_; }
    // target is the request target as received, including any query.
    [[nodiscard]] std::string_view target() const noexcept { return target_; }
    [[nodiscard]] url::TargetForm target_form() const noexcept { return form_; }
    // target_error is set if the target is malformed. The server answers such a request with 400 before any handler
    // runs.
    [[nodiscard]] const std::optional<Error>& target_error() const noexcept { return target_error_; }

    // path is the decoded path. raw_path is the path as received.
    [[nodiscard]] std::string_view path() const noexcept {
        return decoded_path_ ? std::string_view{*decoded_path_} : raw_path();
    }
    [[nodiscard]] std::string_view raw_path() const noexcept { return raw_path_; }
    // raw_query is the undecoded text after the first '?'.
    [[nodiscard]] std::string_view raw_query() const noexcept { return raw_query_; }
    // authority is the host and port in the target. It is empty for a target such as "/path".
    [[nodiscard]] std::string_view authority() const noexcept { return authority_; }

    // peer returns the address and port of the connected client. Behind a proxy that is the proxy, not the user. An
    // IPv4 client of an IPv6 listener has an IPv4-mapped address. See client for the user.
    [[nodiscard]] const asio::ip::tcp::endpoint& peer() const noexcept { return peer_; }

    // client returns the user's address, as ServerOptions::client_address says how to find it, or that of peer. It is
    // empty if a trusted proxy did not give an address. IPv4-mapped addresses are IPv4, and IPv6 ones have no zone.
    [[nodiscard]] const std::optional<asio::ip::address>& client() const noexcept { return client_; }
    // set_client replaces what client returns, for tests and for middleware that knows better.
    void set_client(std::optional<asio::ip::address> address) noexcept { client_ = std::move(address); }
    // is_https reports whether a trusted proxy said that the user came over HTTPS.
    [[nodiscard]] bool is_https() const noexcept { return https_; }
    void set_https(bool https) noexcept { https_ = https; }

    // id returns the request's ID, or an empty string if neither ki::request_id nor set_id gave it one.
    [[nodiscard]] std::string_view id() const noexcept { return id_; }
    void set_id(std::string id) noexcept { id_ = std::move(id); }

    // query returns the decoded query parameters. query_error returns the first malformed pair, if any; query leaves
    // those out.
    [[nodiscard]] const QueryValues& query() const;
    [[nodiscard]] const std::optional<Error>& query_error() const;

    // route is the request's routing state, filled in by routers.
    [[nodiscard]] RouteContext& route() noexcept { return route_; }
    [[nodiscard]] const RouteContext& route() const noexcept { return route_; }
    // path_value returns the value of the route parameter named key, or an empty string.
    [[nodiscard]] std::string_view path_value(std::string_view key) const noexcept { return route_.url_param(key); }
    void set_path_value(std::string_view key, std::string_view value);
    // route_pattern returns the full pattern that matched, such as "/users/{id}".
    [[nodiscard]] std::string route_pattern() const { return route_.route_pattern(); }

    [[nodiscard]] Headers& headers() noexcept { return headers_; }
    [[nodiscard]] const Headers& headers() const noexcept { return headers_; }
    // has_content_type reports whether the body is declared to be of type, ignoring case and parameters. A missing or
    // malformed Content-Type matches nothing.
    [[nodiscard]] bool has_content_type(ContentType type) const;

    [[nodiscard]] Context& context() noexcept { return context_; }
    [[nodiscard]] const Context& context() const noexcept { return context_; }

    template <typename T, typename U = T>
        requires std::constructible_from<T, U&&>
    void set(const ContextKey<T>& key, U&& value) {
        context_.set(key, std::forward<U>(value));
    }

    template <typename T>
    [[nodiscard]] std::optional<std::reference_wrapper<const T>> get(const ContextKey<T>& key) const noexcept {
        return context_.get(key);
    }

    template <typename T>
    [[nodiscard]] T value_or(const ContextKey<T>& key, std::type_identity_t<T> fallback) const {
        return context_.value_or(key, std::move(fallback));
    }

    template <typename T, std::invocable<const T&> F>
    bool with(const ContextKey<T>& key, F&& f) const {
        return context_.with(key, std::forward<F>(f));
    }

    // limit_body makes read fail with Status::content_too_large once the body exceeds limit bytes, or at once if its
    // Content-Length does.
    void limit_body(std::uint64_t limit) noexcept { body_limit_ = limit; }

    // read fills buffer with the next bytes of the body and returns how many, or 0 at its end.
    asio::awaitable<std::expected<std::size_t, Error>> read(std::span<std::byte> buffer);

    // read_all returns the whole body, or Status::content_too_large if it exceeds limit bytes.
    asio::awaitable<std::expected<std::string, Error>> read_all(std::size_t limit);

    // read_form parses a URL-encoded form body, like Go's Request.ParseForm. Only POST, PUT and PATCH have one. form
    // holds the body's values before the query's, and post_form the body's alone.
    asio::awaitable<ParsedForm> read_form(FormOptions options = {});

private:
    [[nodiscard]] const ParsedQuery& parsed_query() const;

    std::string method_{};
    std::string target_{};
    url::TargetForm form_ = url::TargetForm::origin;
    std::string raw_path_{};
    std::string raw_query_{};
    std::string authority_{};
    asio::ip::tcp::endpoint peer_{};
    std::optional<asio::ip::address> client_{};
    bool https_ = false;
    std::string id_{};
    std::optional<Error> target_error_{};
    std::optional<std::string> decoded_path_{};
    mutable std::optional<ParsedQuery> query_;
    Headers headers_{};
    Context context_{};
    RouteContext route_{};
    std::unique_ptr<detail::BodySource> body_{};
    std::uint64_t body_limit_ = std::numeric_limits<std::uint64_t>::max();
    std::uint64_t body_read_ = 0;
};

}  // namespace ki
