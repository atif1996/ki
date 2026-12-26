// libFuzzer target for the HTTP parser: no input may crash it, and how input is split must not change what it means.

#include "parser_support.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>

namespace {

// same leaves out which error it was: input with two faults may be refused for either.
bool same(const ki::testing::Outcome& a, const ki::testing::Outcome& b) {
    return a.messages == b.messages && a.error.has_value() == b.error.has_value() && a.waiting == b.waiting;
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if (size == 0) {
        return 0;
    }
    std::string text;
    for (const auto byte : std::span{data, size}.subspan(1)) {
        text.push_back(static_cast<char>(byte));
    }
    const auto whole = ki::testing::read_all(text);
    if (!same(ki::testing::read_all(text, std::size_t{*data} + 1), whole) ||
        !same(ki::testing::read_all(text, 1), whole)) {
        std::abort();
    }
    return 0;
}
