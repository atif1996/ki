#pragma once

#include <ki/detail/http1_parser.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ki::testing {

inline constexpr detail::ParserLimits parser_limits{
    .max_header_bytes = 1024, .max_header_count = 20, .max_target = 256};

struct Message {
    std::string method{};
    std::string target{};
    std::vector<std::string> headers{};
    std::string body{};
    bool keep_alive = false;
    bool operator==(const Message&) const = default;
};

struct Outcome {
    std::vector<Message> messages{};
    std::optional<Status> error{};
    bool waiting = false;
    bool operator==(const Outcome&) const = default;
};

// read_all parses input given in pieces of at most step bytes, as a connection does.
inline Outcome read_all(std::string_view input, std::size_t step = std::string_view::npos) {
    Outcome out;
    detail::Http1Parser parser{parser_limits};
    std::string body;
    std::size_t at = 0;
    bool started = false;
    while (true) {
        const auto piece = input.substr(at, step);
        const auto [event, used] = parser.parse(piece, body);
        at += used;
        started = started || used > 0;
        if (event == detail::Http1Parser::Event::failed) {
            out.error = parser.error_status();
            return out;
        }
        if (event == detail::Http1Parser::Event::complete) {
            auto& head = parser.head();
            Message message{.method = head.method, .target = head.target, .body = body, .keep_alive = head.keep_alive};
            for (const auto& field : head.headers) {
                message.headers.push_back(field.name + "=" + field.value);
            }
            out.messages.push_back(std::move(message));
            body.clear();
            parser.reset();
            started = false;
            if (!out.messages.back().keep_alive) {
                return out;
            }
        }
        if (at == input.size() && event != detail::Http1Parser::Event::head) {
            // A request without a body completes only when parsed on.
            out.waiting = started;
            return out;
        }
        if (at == input.size() && event == detail::Http1Parser::Event::head) {
            const auto last = parser.parse({}, body);
            if (last.event != detail::Http1Parser::Event::complete) {
                out.waiting = true;
                return out;
            }
        }
    }
}

}  // namespace ki::testing
