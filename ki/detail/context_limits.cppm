// .cppm, not .ixx, as a workaround for Windows: Visual Studio takes every .ixx file for a public interface.
module ki:detail.context_limits;

import std;
import :context;

namespace ki::detail {

// ContextLimits gives ki::timeout the time limits of a Context, which applications cannot change.
struct ContextLimits {
    // begin starts a time limit inside those that already apply, and returns its number. Until end, the deadline, cause
    // and stop tokens of context are those of the limit.
    [[nodiscard]] static std::size_t begin(Context& context, std::chrono::steady_clock::time_point deadline) {
        return context.begin_limit(deadline);
    }
    // end ends the limit that began last.
    static void end(Context& context) { context.end_limit(); }
    // cancel cancels the limit with this number and any that began after it.
    static void cancel(Context& context, std::size_t number, CancelCause cause) { context.cancel_limit(number, cause); }
};

}  // namespace ki::detail
