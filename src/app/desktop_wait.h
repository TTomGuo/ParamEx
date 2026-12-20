#pragma once
#include <windows.h>
#include <initializer_list>

namespace px {
enum class DesktopWake { input, job, update, frame, failed };

// Thread handles stay signaled until the UI consumes the result. Completion
// needs no space in the window's message queue and cannot target a reused HWND.
inline DesktopWake waitForDesktop(HANDLE job, HANDLE update, HANDLE frame) {
    HANDLE handles[3];
    DWORD count = 0;
    for (auto handle : {job, update, frame})
        if (handle) handles[count++] = handle;
    auto wake = MsgWaitForMultipleObjectsEx(count, handles, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    if (wake == WAIT_OBJECT_0 + count) {
        // MWMO_INPUTAVAILABLE can report queued input ahead of signaled handles.
        if (!count) return DesktopWake::input;
        wake = WaitForMultipleObjects(count, handles, FALSE, 0);
        if (wake == WAIT_TIMEOUT) return DesktopWake::input;
    }
    if (wake >= WAIT_OBJECT_0 + count) return DesktopWake::failed;
    const auto ready = handles[wake - WAIT_OBJECT_0];
    if (ready == job) return DesktopWake::job;
    return ready == update ? DesktopWake::update : DesktopWake::frame;
}
} // namespace px
