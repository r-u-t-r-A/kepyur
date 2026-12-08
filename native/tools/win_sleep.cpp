// Windows: precise std::this_thread::sleep_for for the whole program, wifi-sdr/devourer included.
//
// MinGW's libstdc++ sleeps with Win32 Sleep() in whole milliseconds, and Windows 11 wakes a process that has not
// raised its own timer resolution only on its ~15.6 ms tick. devourer's 8822B bring-up sleeps 1 us after each of
// ~22,000 BB/RF register writes, so on Windows the adapter took ~6 minutes to start (about 2 s on Linux): the page
// gave up on "open" and tried again, over and over (2026-12-08, Cudy WU1400 on Windows 11).
//
// The linker sends every call of libstdc++'s std::this_thread::__sleep_for (what sleep_for calls) here instead
// (-Wl,--wrap, native/CMakeLists.txt), so wifi-sdr itself is unchanged: under 1 ms it waits on the performance
// counter (these are short waits between USB transfers), longer on a high-resolution waitable timer.
#include <windows.h>

#include <chrono>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x2
#endif

namespace {

long long qpc() {
  LARGE_INTEGER t;
  QueryPerformanceCounter(&t);
  return t.QuadPart;
}

long long qpf() {
  static const long long f = [] {
    LARGE_INTEGER v;
    QueryPerformanceFrequency(&v);
    return v.QuadPart;
  }();
  return f;
}

HANDLE timer() {  // one per thread (Windows 10 1803+; null before: Sleep then)
  thread_local HANDLE t = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
  return t;
}

}  // namespace

// the wrapped function: void std::this_thread::__sleep_for(chrono::seconds, chrono::nanoseconds)
void kp_sleep_for(std::chrono::seconds s, std::chrono::nanoseconds ns) __asm__(
    "__wrap__ZNSt11this_thread11__sleep_forENSt6chrono8durationIxSt5ratioILx1ELx1EEEENS1_IxS2_ILx1ELx1000000000EEEE");

void kp_sleep_for(std::chrono::seconds s, std::chrono::nanoseconds ns) {
  const long long total = s.count() * 1000000000LL + ns.count();
  if (total <= 0) return;
  if (total < 1000000) {
    const long long end = qpc() + (total * qpf() + 999999999LL) / 1000000000LL;
    while (qpc() < end) YieldProcessor();
    return;
  }
  if (HANDLE t = timer()) {
    LARGE_INTEGER due;
    due.QuadPart = -(total / 100);  // relative, in 100 ns
    if (SetWaitableTimer(t, &due, 0, nullptr, nullptr, FALSE) && WaitForSingleObject(t, INFINITE) == WAIT_OBJECT_0) return;
  }
  Sleep(static_cast<DWORD>((total + 999999) / 1000000));
}
