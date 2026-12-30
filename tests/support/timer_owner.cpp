module ki.testing.timer_owner;

// Not in the class, which is what the test is about. Not `= default`, for which GCC 15 emits no code here.
TimerOwner::~TimerOwner() {}
