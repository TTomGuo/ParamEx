#include "test.h"
#include "app/desktop_wait.h"
#include "platform/dialogs.h"
#include "platform/files.h"
#include "platform/win32.h"
#include "platform/window_placement.h"

namespace {
void checkDesktopWait() {
    using namespace px;
    // An unread message must neither hide a completion nor be consumed by it.
    constexpr UINT ping = WM_APP + 42;
    MSG msg{};
    PeekMessageW(&msg, nullptr, ping, ping, PM_NOREMOVE);
    CHECK(PostThreadMessageW(GetCurrentThreadId(), ping, 0, 0));
    UniqueHandle job(CreateThread(nullptr, 0, [](void*) -> DWORD { return 0; }, nullptr, 0, nullptr));
    UniqueHandle update(CreateEventW(nullptr, TRUE, TRUE, nullptr));
    UniqueHandle frame(CreateEventW(nullptr, TRUE, TRUE, nullptr));
    CHECK(job && update && frame && WaitForSingleObject(job.get(), 5000) == WAIT_OBJECT_0);
    CHECK(waitForDesktop(job.get(), update.get(), frame.get()) == DesktopWake::job);
    CHECK(waitForDesktop(nullptr, update.get(), frame.get()) == DesktopWake::update);
    CHECK(waitForDesktop(nullptr, nullptr, frame.get()) == DesktopWake::frame);
    CHECK(ResetEvent(update.get()));
    CHECK(waitForDesktop(nullptr, update.get(), nullptr) == DesktopWake::input);
    CHECK(PeekMessageW(&msg, nullptr, ping, ping, PM_REMOVE) && msg.message == ping);
}
} // namespace

void checkWindowing(const px::Text& directory) {
    using namespace px;
    checkDesktopWait();
    const RECT hd{0, 0, 1920, 1040}, laptop{0, 0, 1920, 1008}, uhd{0, 0, 3840, 2160};
    const RECT left{-2560, -120, 0, 1280};
    const POINT minimum{1040, 688}; // 1024 x 680 client with an 8 px frame.
    auto launch = [&](RECT work, UINT dpi, RECT expected, bool maximize) {
        const POINT target{minimum.x * long(dpi) / 96, minimum.y * long(dpi) / 96};
        const auto p = placeWindow(work, dpi, target, {});
        CHECK(EqualRect(&expected, &p.normal) && p.maximized == maximize && p.dpi == dpi);
        return p;
    };
    launch(hd, 96, {192, 104, 1728, 936}, false);
    launch(laptop, 144, {180, 0, 1740, 1008}, true);
    const auto track = minimumTrack(laptop, {1560, 1032});
    CHECK(track.x == 1560 && track.y == 1008 && track.y * 96 / 144 == 672);
    launch({0, 0, 2560, 1440}, 120, {280, 144, 2280, 1296}, false);
    launch(uhd, 144, {720, 345, 3120, 1815}, false);
    launch(uhd, 192, {384, 216, 3456, 1944}, false);
    launch({0, 40, 3440, 1440}, 96, {920, 250, 2520, 1230}, false);
    launch({0, 0, 1120, 720}, 96, {40, 16, 1080, 704}, false);
    launch({0, 0, 1119, 720}, 96, {39, 16, 1079, 704}, true);
    launch({40, 0, 940, 600}, 96, {40, 0, 940, 600}, true);
    auto secondary = launch(left, 120, {-2280, 20, -280, 1140}, false);
    const auto same = placeWindow(left, 120, {1300, 860}, secondary);
    CHECK(EqualRect(&same.normal, &secondary.normal) && !same.maximized);
    secondary.maximized = true;
    // MonitorFromRect now resolves to the only connected display.
    const auto recovered = placeWindow(hd, 96, minimum, secondary);
    const RECT shifted{0, 20, 1600, 916};
    CHECK(EqualRect(&recovered.normal, &shifted) && recovered.maximized);
    const auto smaller = placeWindow(laptop, 144, {1560, 1032}, secondary);
    CHECK(EqualRect(&smaller.normal, &laptop) && smaller.maximized);
    const auto offscreen = placeWindow(hd, 96, minimum, WindowPlacement{{5000, 2000, 5050, 2120}, 96, false});
    const RECT limited{880, 352, 1920, 1040};
    CHECK(EqualRect(&offscreen.normal, &limited) && !offscreen.maximized);

    const auto file = directory + "/prefs/window.json";
    CHECK(!loadPlacement(file) && !loadPlacement({}));
    savePlacement(file, secondary);
    const auto saved = loadPlacement(file);
    CHECK(saved && EqualRect(&saved->normal, &secondary.normal) && saved->dpi == 120 && saved->maximized);
    for (auto bad : {"{", "[]", "{}", R"({"left":0,"top":0,"right":10,"bottom":10,"dpi":0,"maximized":false})",
                     R"({"left":0,"top":0,"right":-1,"bottom":10,"dpi":96,"maximized":false})",
                     R"({"left":0,"top":0,"right":1e30,"bottom":10,"dpi":96,"maximized":true})",
                     R"({"left":0,"top":0,"right":10,"bottom":10,"dpi":96,"maximized":1})"}) {
        Text error;
        CHECK(writeBytes(file, bad, error) && !loadPlacement(file));
    }
    constexpr Picker pickers[]{Picker::files, Picker::folder, Picker::session, Picker::xlsx};
    constexpr std::wstring_view titles[]{L"Open Measurement Files", L"Open Measurement Folder",
                                         L"Save ParamEx Session", L"Export Excel Workbook"};
    for (size_t i = 0; i < std::size(pickers); ++i) {
        const auto& settings = pickerSettings(pickers[i]);
        CHECK(settings.client != GUID{} && settings.title == titles[i]);
        for (size_t j = 0; j < i; ++j) CHECK(settings.client != pickerSettings(pickers[j]).client);
    }
}
