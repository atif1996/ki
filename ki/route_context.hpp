#pragma once

#include <ki/export.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ki {

struct RouteParams {
    std::vector<std::string> keys{};
    std::vector<std::string> values{};

    void add(std::string_view key, std::string_view value) {
        keys.emplace_back(key);
        values.emplace_back(value);
    }
};

// RouteContext is a request's routing state, like chi's Context. Middleware may set route_path or route_method to
// change what the next router matches.
struct RouteContext {
    // route_path is the path the next router matches, or empty for the request's own. Escapes are decoded, except those
    // of '%', '/', '{', '}' and '*'.
    std::string route_path{};
    // route_method is the method routers match, or empty for the request's own.
    std::string route_method{};
    // url_params holds every parameter matched so far, across mounted routers.
    RouteParams url_params{};
    // route_patterns holds the pattern matched by each router, outermost first.
    std::vector<std::string> route_patterns{};
    // route_params holds the parameters of the most recent router's match.
    RouteParams route_params{};
    // rest_path is what the last router's catch-all matched, or what strip_prefix left, without its leading slash and
    // escaped like route_path. It has no value if the route has no catch-all.
    std::optional<std::string> rest_path{};
    // active is true once a router has started on the request.
    bool active = false;

    // url_param returns the value of the most recently matched parameter named key, or empty.
    [[nodiscard]] KI_EXPORT std::string_view url_param(std::string_view key) const noexcept;

    // route_pattern joins route_patterns into the full matched pattern, such as "/users/{id}".
    [[nodiscard]] KI_EXPORT std::string route_pattern() const;
};

}  // namespace ki
