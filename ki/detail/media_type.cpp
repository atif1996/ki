#include <ki/detail/media_type.hpp>

#include <ki/detail/strings.hpp>

#include <algorithm>

namespace ki::detail {
namespace {

bool is_token_char(char c) noexcept {
    const auto u = static_cast<unsigned char>(c);
    return (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9') ||
           std::string_view{"!#$%&'*+-.^_`|~"}.find(c) != std::string_view::npos;
}

std::size_t token_length(std::string_view text) noexcept {
    return static_cast<std::size_t>(std::ranges::find_if_not(text, is_token_char) - text.begin());
}

void skip_whitespace(std::string_view& text) noexcept {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
        text.remove_prefix(1);
    }
}

}  // namespace

std::expected<std::string, Error> media_type(std::string_view value) {
    const auto bad = std::unexpected(Error{.status = Status::bad_request, .message = "invalid Content-Type"});
    skip_whitespace(value);
    const auto type = token_length(value);
    if (type == 0 || type >= value.size() || value[type] != '/') {
        return bad;
    }
    const auto subtype = token_length(sub(value, type + 1));
    if (subtype == 0) {
        return bad;
    }
    std::string essence{sub(value, 0, type + 1 + subtype)};
    std::ranges::transform(essence, essence.begin(),
                           [](char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; });

    auto rest = sub(value, type + 1 + subtype);
    for (;;) {
        skip_whitespace(rest);
        if (rest.empty()) {
            return essence;
        }
        if (rest.front() != ';') {
            return bad;
        }
        rest.remove_prefix(1);
        skip_whitespace(rest);
        if (rest.empty()) {
            return essence;
        }
        const auto name = token_length(rest);
        if (name == 0 || name >= rest.size() || rest[name] != '=') {
            return bad;
        }
        rest.remove_prefix(name + 1);
        if (!rest.empty() && rest.front() == '"') {
            std::size_t i = 1;
            while (i < rest.size() && rest[i] != '"') {
                i += rest[i] == '\\' ? 2 : 1;
            }
            if (i >= rest.size()) {
                return bad;
            }
            rest.remove_prefix(i + 1);
        } else {
            const auto length = token_length(rest);
            if (length == 0) {
                return bad;
            }
            rest.remove_prefix(length);
        }
    }
}

}  // namespace ki::detail
