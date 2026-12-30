// A class with an Asio member whose destructor is in another file.
export module ki.testing.timer_owner;

import std;
import ki;

export struct TimerOwner {
    explicit TimerOwner(asio::io_context& io) : timer{io} {}
    TimerOwner(const TimerOwner&) = delete;
    TimerOwner& operator=(const TimerOwner&) = delete;
    TimerOwner(TimerOwner&&) = delete;
    TimerOwner& operator=(TimerOwner&&) = delete;
    ~TimerOwner();

    asio::steady_timer timer;
};
