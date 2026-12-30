// A shared library on the other side of a library boundary from the tests, for T1.5.
export module ki.testing.probe;

import std;
import ki;

export {
    inline constexpr ki::ContextKey<std::string> probe_key{"test.probe"};
    inline constexpr ki::ContextKey<int> probe_mismatch_key{"test.mismatch"};

    void probe_set(ki::Request& request, std::string value);
    std::optional<std::string> probe_get(const ki::Request& request);
    void probe_set_mismatch(ki::Request& request, int value);
}
