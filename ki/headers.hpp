#pragma once

#include <ki/error.hpp>
#include <ki/export.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ki {

// valid_header_name reports whether name is a non-empty RFC 9110 token.
KI_EXPORT bool valid_header_name(std::string_view name) noexcept;

// valid_header_value reports whether value holds only visible characters, spaces, tabs and obs-text. CR, LF,
// NUL and the other control characters are rejected because they allow header injection.
KI_EXPORT bool valid_header_value(std::string_view value) noexcept;

// Headers is an ordered multimap of header fields with case-insensitive names. add keeps the values a name already has,
// as Set-Cookie needs, and set replaces them. Both validate their input and change nothing when they fail. Once a
// response has fixed its headers, both fail, and remove and assignment do nothing.
class Headers {
public:
    struct Field {
        std::string name{};
        std::string value{};
    };

    [[nodiscard]] KI_EXPORT Result add(std::string_view name, std::string_view value);
    [[nodiscard]] KI_EXPORT Result set(std::string_view name, std::string_view value);
    KI_EXPORT std::size_t remove(std::string_view name) noexcept;

    [[nodiscard]] KI_EXPORT std::optional<std::string_view> get(std::string_view name) const noexcept;
    [[nodiscard]] KI_EXPORT std::vector<std::string_view> get_all(std::string_view name) const;
    [[nodiscard]] KI_EXPORT bool contains(std::string_view name) const noexcept;

    [[nodiscard]] std::size_t size() const noexcept { return fields_.list.size(); }
    [[nodiscard]] bool empty() const noexcept { return fields_.list.empty(); }
    [[nodiscard]] auto begin() const noexcept { return fields_.list.begin(); }
    [[nodiscard]] auto end() const noexcept { return fields_.list.end(); }

private:
    friend class Response;

    // Fields holds the list and whether a response has fixed it, which a copy does not take over.
    struct Fields {
        std::vector<Field> list{};
        bool fixed = false;

        Fields() = default;
        Fields(const Fields& other) : list{other.list} {}
        Fields(Fields&& other) noexcept : list{std::move(other.list)} {}
        Fields& operator=(Fields other) noexcept {
            if (!fixed) {
                list = std::move(other.list);
            }
            return *this;
        }
        ~Fields() = default;
    };

    [[nodiscard]] Result validate(std::string_view name, std::string_view value) const;

    Fields fields_{};
};

}  // namespace ki
