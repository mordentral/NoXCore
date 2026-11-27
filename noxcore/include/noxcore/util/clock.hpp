// The tools' millisecond clock (the bot manager's, the servers'): 32 bits that start a day in at the
// process's first call, the same in every file of a program. Their timers compare with a signed
// difference (static_cast<std::int32_t>(now - at) >= 0) and many start at 0, "due now": right only while
// the clock is under 2^31 ms. The steady clock's own count is the machine's time since boot on Linux, so
// past 24.8 days of uptime every such timer read as far in the future (the bot manager's XWIS login never
// started after a restart; its servers' XWIS records were never refreshed). From the process's start,
// it's under 2^31 for 23.8 days of the process's own running, and a day in, a timer last done "at 0" is
// due at once as before.
#pragma once

#include <chrono>
#include <cstdint>

namespace nox::util {

inline std::uint32_t processMs()
{
    using namespace std::chrono;
    static const steady_clock::time_point start = steady_clock::now() - hours(24);
    return static_cast<std::uint32_t>(duration_cast<milliseconds>(steady_clock::now() - start).count());
}

} // namespace nox::util
