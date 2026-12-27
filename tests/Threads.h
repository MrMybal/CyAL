#pragma once
#include "Test.h"
#include <functional>
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
namespace test {
// Time spent by the processors on this process, which does not count the other programs.
inline double workSeconds() {
    FILETIME created, ended, kernel, user;
    GetProcessTimes(GetCurrentProcess(), &created, &ended, &kernel, &user);
    const auto seconds = [](const FILETIME& t) {
        return (4294967296.0 * t.dwHighDateTime + t.dwLowDateTime) * 1e-7;
    };
    return seconds(kernel) + seconds(user);
}
// Runs the work on a thread with little stack, as some hosts do. An excess ends the process.
inline void onSmallStack(std::size_t kilobytes, std::function<void()> work) {
#ifdef __SANITIZE_ADDRESS__
    kilobytes *= 4; // Each variable takes more room.
#endif
    const auto thread = CreateThread(
        nullptr, kilobytes * 1024,
        [](void* f) -> DWORD {
            (*static_cast<std::function<void()>*>(f))();
            return 0;
        },
        &work, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    CHECK(thread != nullptr);
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
}
} // namespace test
