export module ki:router;

import std;
import ki.asio;
import ki.http;
import :handler;
import :request;
import :response;
import :route_context;

export namespace ki {

namespace detail {
struct RouterState;
}

class Router;

// RouteEndpoint is one method's handler on a route. handler is endpoint wrapped in middlewares.
struct RouteEndpoint {
    Handler handler{};
    Handler endpoint{};
    std::vector<Middleware> middlewares{};
};

struct Route {
    std::string pattern{};
    // handlers maps each method to its endpoint. "*" stands for every method.
    std::map<std::string, RouteEndpoint, std::less<>> handlers{};
    // subroutes is the router mounted on this route, if any.
    std::shared_ptr<const Router> subroutes{};
};

// Router routes requests by method and path, with middleware, inline groups and mounted sub-routers, like chi's Mux.
// Copies share the same routes, and a Router is itself a Handler.
//
// A rejected registration changes nothing and is reported by errors(). A server does not start with a router that has
// errors.
class Router {
public:
    Router();

    // use appends middlewares to this router's stack. It must come before any route.
    void use(std::initializer_list<Middleware> middlewares);

    // with returns an inline router that adds middlewares to the routes registered through it.
    [[nodiscard]] Router with(std::initializer_list<Middleware> middlewares);
    // group calls fn with an inline router that has its own copy of the middleware stack.
    Router group(const std::function<void(Router&)>& fn);
    // route builds a sub-router with fn and mounts it at pattern.
    Router route(std::string_view pattern, const std::function<void(Router&)>& fn);
    // mount attaches a handler or router at pattern and everything below it.
    void mount(std::string_view pattern, Handler handler);
    void mount(std::string_view pattern, const Router& router);

    // subtree routes pattern, which must end in '/', and every path below it to handler, like Go's ServeMux. The path
    // without the slash redirects to it, unless it has a route of its own. A pattern such as "POST /files/" limits it
    // to one method.
    void subtree(std::string_view pattern, Handler handler);

    // handle registers handler for every method, or for one with a pattern such as "GET /path".
    void handle(std::string_view pattern, Handler handler);
    void method(std::string_view method, std::string_view pattern, Handler handler);
    void connect(std::string_view pattern, Handler handler) { method("CONNECT", pattern, std::move(handler)); }
    void del(std::string_view pattern, Handler handler) { method("DELETE", pattern, std::move(handler)); }
    void get(std::string_view pattern, Handler handler) { method("GET", pattern, std::move(handler)); }
    void head(std::string_view pattern, Handler handler) { method("HEAD", pattern, std::move(handler)); }
    void options(std::string_view pattern, Handler handler) { method("OPTIONS", pattern, std::move(handler)); }
    void patch(std::string_view pattern, Handler handler) { method("PATCH", pattern, std::move(handler)); }
    void post(std::string_view pattern, Handler handler) { method("POST", pattern, std::move(handler)); }
    void put(std::string_view pattern, Handler handler) { method("PUT", pattern, std::move(handler)); }
    void query(std::string_view pattern, Handler handler) { method("QUERY", pattern, std::move(handler)); }
    void trace(std::string_view pattern, Handler handler) { method("TRACE", pattern, std::move(handler)); }

    // register_method adds a custom method this router can route, such as "LINK".
    void register_method(std::string_view method);

    // not_found and method_not_allowed replace the default 404 and 405 responses, also in mounted routers that do not
    // set their own.
    void not_found(Handler handler);
    void method_not_allowed(Handler handler);

    [[nodiscard]] std::vector<Route> routes() const;
    [[nodiscard]] std::vector<Middleware> middlewares() const;

    // find returns the full pattern that would serve method and path, and records the matched parameters in context.
    [[nodiscard]] std::optional<std::string> find(std::string_view method, std::string_view path,
                                                  RouteContext& context) const;
    [[nodiscard]] std::optional<std::string> find(std::string_view method, std::string_view path) const {
        RouteContext context{};
        return find(method, path, context);
    }
    [[nodiscard]] bool match(std::string_view method, std::string_view path) const {
        return find(method, path).has_value();
    }

    // errors returns the rejected registrations of this router and those mounted in it.
    [[nodiscard]] std::vector<Error> errors() const;

    // freeze rejects further registration, here and in mounted routers. The server calls it before serving.
    void freeze();

    asio::awaitable<Result> operator()(Request& request, Response& response) const;

private:
    friend class HostRouter;  // tells whether two handles are of one router
    explicit Router(std::shared_ptr<detail::RouterState> state) : state_{std::move(state)} {}

    std::shared_ptr<detail::RouterState> state_{};
};

// chain wraps endpoint in middlewares, the first outermost.
[[nodiscard]] Handler chain(std::span<const Middleware> middlewares, Handler endpoint);

// HostRouter sends each request to the handler for its host, then to fallback, and otherwise answers 404. It ignores
// case and the port. "*.example.com" matches any subdomain, and the longest match wins.
//
// Copies share the same routes. errors() reports rejected registrations, also those of its routers.
class HostRouter {
public:
    HostRouter();

    void route(std::string_view host, Handler handler);
    void route(std::string_view host, const Router& router);
    void fallback(Handler handler);
    void fallback(const Router& router);
    [[nodiscard]] std::vector<Error> errors() const;

    // freeze rejects further registration, here and in its routers. The server calls it before serving.
    void freeze();

    asio::awaitable<Result> operator()(Request& request, Response& response) const;

private:
    struct State;
    std::shared_ptr<State> state_;
};

// WalkFn receives each route's method, full pattern, endpoint handler and the middlewares that apply to it.
using WalkFn = std::function<Result(std::string_view method, std::string_view route, const Handler& handler,
                                    std::span<const Middleware> middlewares)>;

// walk visits every route of router and the routers mounted in it, stopping at the first error fn returns.
Result walk(const Router& router, const WalkFn& fn);

}  // namespace ki
