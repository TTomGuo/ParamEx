#include "desktop.h"
#include "core/utf.h"
#include "platform/dialogs.h"
#include "platform/files.h"
#include "platform/surface.h"
#include "ui/studio.h"
#include "ui/workspace.h"
#include "platform/updater.h"
#include <windows.h>
#include <objbase.h>
#include <windowsx.h>
#include <shellapi.h>
#include <cmath>

namespace px {
namespace {
constexpr UINT finished = WM_APP + 1;
constexpr UINT updateFinished = WM_APP + 2;
constexpr UINT_PTR updateTimer = 1;
using Action = StudioAction;
struct Job {
    HWND owner{};
    HANDLE thread{};
    Action action = Action::none;
    Action afterSave = Action::none;
    Vector<Text> paths;
    Text error, importOutcome, savedFingerprint;
    Workspace next;
    const Workspace* source = nullptr;
    ~Job() {
        if (thread) CloseHandle(thread);
    }
    bool execute() {
        const auto& path = paths.front();
        switch (action) {
        case Action::loadFiles: return (containsSession(paths) || next.seedFrom(*source, error)) && next.load(paths, error, {}, &importOutcome);
        case Action::save: return source->save(path, error, &savedFingerprint);
        case Action::bundle: return source->bundle(path, error);
        case Action::csv:
        case Action::xlsx: return source->exportTable(path, error);
        default: return false;
        }
    }
    static DWORD WINAPI run(void* arg) noexcept {
        auto& j = *static_cast<Job*>(arg);
        if (!j.execute() && j.error.empty()) j.error = "The operation did not complete";
        PostMessageW(j.owner, finished, 0, 0);
        return 0;
    }
};
INT_PTR CALLBACK saveDecision(HWND dialog, UINT msg, WPARAM wp, LPARAM) {
    if (msg == WM_COMMAND && (LOWORD(wp) == IDYES || LOWORD(wp) == IDNO || LOWORD(wp) == IDCANCEL)) {
        EndDialog(dialog, LOWORD(wp));
        return TRUE;
    }
    return FALSE;
}
struct Desktop {
    HWND hwnd = nullptr, editor = nullptr;
    HFONT font = nullptr;
    unsigned dpi = 96;
    int wheelRemainder = 0;
    bool titleDirty = false, pressed = false, portable = false;
    Studio studio;
    Surface surface{studio.measurer()};
    Workspace data;
    std::unique_ptr<Job> job;
    Text exePath;
    HANDLE updateThread = nullptr, cancelUpdate = nullptr;
    Text installedVersion;
    UpdateResult updateResult = UpdateResult::Failed;
    Vector<Vector<Text>> queue;
    ~Desktop() {
        if (updateThread) {
            SetEvent(cancelUpdate);
            WaitForSingleObject(updateThread, INFINITE);
            CloseHandle(updateThread);
        }
        if (cancelUpdate) CloseHandle(cancelUpdate);
        // A quit posted by the host must keep worker data alive until it exits.
        if (job) WaitForSingleObject(job->thread, INFINITE);
        if (font) DeleteObject(font);
    }
    int px(float dip) const { return int(std::lround(dip * dpi / 96)); }
    float dip(int physical) const { return physical * 96.f / dpi; }
    void refresh() {
        if (titleDirty != data.dirty()) sessionTitle();
        InvalidateRect(hwnd, nullptr, FALSE);
    }
    static DWORD WINAPI runUpdate(void* arg) noexcept {
        auto& d = *static_cast<Desktop*>(arg);
        d.updateResult = checkUpdate(d.exePath, d.cancelUpdate, d.installedVersion);
        PostMessageW(d.hwnd, updateFinished, 0, 0);
        return 0;
    }
    void startUpdate() {
        if (updateThread || !studio.updateVersion.empty()) return;
        SetTimer(hwnd, updateTimer, 6 * 60 * 60 * 1000, nullptr);
        if (!cancelUpdate) cancelUpdate = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (cancelUpdate && !exePath.empty())
            updateThread = CreateThread(nullptr, 0, runUpdate, this, 0, nullptr);
        studio.updateState = updateThread ? UpdateView::checking : UpdateView::failed;
        studio.invalidate();
        refresh();
    }
    void finishUpdate() {
        if (!updateThread) return;
        WaitForSingleObject(updateThread, INFINITE);
        CloseHandle(updateThread);
        updateThread = nullptr;
        switch (updateResult) {
        case UpdateResult::Installed:
            studio.updateVersion = std::move(installedVersion);
            KillTimer(hwnd, updateTimer);
            break;
        case UpdateResult::Current: studio.updateState = UpdateView::current; break;
        case UpdateResult::NotWritable: studio.updateState = UpdateView::notWritable; break;
        case UpdateResult::Failed: studio.updateState = UpdateView::failed; break;
        }
        studio.invalidate();
        refresh();
    }
    void restart() {
        if (studio.updateVersion.empty()) return;
        const auto& sessionPath = data.loadedSession;
        Vector<Text> args;
        if (portable) args.emplace_back("--portable");
        if (!sessionPath.empty()) args.push_back(sessionPath);
        if (!launchStudio(exePath, args)) {
            report("Could not start the updated Studio");
            return;
        }
        DestroyWindow(hwnd);
    }
    void report(Text text) {
        studio.message = std::move(text);
        studio.invalidate();
        refresh();
    }
    void sessionTitle() {
        titleDirty = data.dirty();
        studio.sessionName = fileName(data.loadedSession);
        if (titleDirty) studio.sessionName = studio.sessionName.empty() ? "Unsaved *" : "* " + studio.sessionName;
        Text error;
        auto title = wideText(studio.sessionName.empty() ? "ParamEx · Studio" : studio.sessionName + " · ParamEx", error);
        if (error.empty()) SetWindowTextW(hwnd, title.data());
        studio.invalidate();
    }
    void placeEditor() {
        auto r = studio.editRect;
        SetWindowPos(editor, HWND_TOP, px(r.x), px(r.y), px(r.w), px(r.h), SWP_NOACTIVATE);
    }
    void setEditorFont() {
        auto next = CreateFontW(-px(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        if (!next) return;
        SendMessageW(editor, WM_SETFONT, reinterpret_cast<WPARAM>(next), TRUE);
        if (font) DeleteObject(font);
        font = next;
    }
    void edit() {
        if (editor) {
            DestroyWindow(editor);
            editor = nullptr;
        }
        Text error;
        auto value = wideText(studio.editValue, error);
        if (!error.empty()) {
            report(std::move(error));
            return;
        }
        editor = CreateWindowExW(0, L"EDIT", value.data(),
                                 WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL, 0, 0, 0, 0, hwnd,
                                 nullptr, nullptr, nullptr);
        if (!editor) {
            report("Could not open the editor");
            return;
        }
        setEditorFont();
        placeEditor();
        SetFocus(editor);
        SendMessageW(editor, EM_SETSEL, 0, -1);
    }
    bool endEdit(bool apply) {
        if (!editor) return true;
        if (apply) {
            Vector<wchar_t> value(size_t(GetWindowTextLengthW(editor)) + 1);
            const auto used = GetWindowTextW(editor, value.data(), int(value.size()));
            Text error;
            auto text = utf8(std::u16string(value.begin(), value.begin() + used), error);
            if (!error.empty() || !studio.commit(data, text, error)) {
                report(error);
                SetFocus(editor);
                return false;
            }
        } else
            studio.cancel();
        HWND old = editor;
        editor = nullptr;
        DestroyWindow(old);
        SetFocus(hwnd);
        refresh();
        return true;
    }
    void frame(bool sync) {
        Text error;
        if (!surface.paint(
                hwnd, float(dpi),
                [](Painter& p, float w, float h, void* arg) {
                    auto& d = *static_cast<Desktop*>(arg);
                    d.studio.resize(w, h);
                    d.studio.paint(p, d.data);
                },
                this, error, sync)) {
            if (error.empty()) {
                refresh();
                return;
            }
            Text conversion;
            auto title = wideText("ParamEx · " + error, conversion);
            SetWindowTextW(hwnd, conversion.empty() ? title.data() : L"ParamEx · Rendering failed");
            return;
        }
        if (editor) placeEditor();
    }
    void start(Action action, Vector<Text> paths, Action afterSave = Action::none, Workspace next = {}) {
        auto task = std::make_unique<Job>();
        task->owner = hwnd;
        task->source = &data;
        task->action = action;
        task->afterSave = afterSave;
        task->next = std::move(next);
        task->paths = std::move(paths);
        task->thread = CreateThread(nullptr, 0, Job::run, task.get(), 0, nullptr);
        if (!task->thread) {
            report("Could not start background work");
            return;
        }
        job = std::move(task);
        studio.readOnly = true;
        report(action == Action::loadFiles ? "Loading measurements…"
               : action == Action::save    ? "Saving session…"
                                           : "Exporting…");
    }
    void load(Vector<Text> paths) {
        if (paths.empty() || !endEdit(true)) return;
        if (!IsWindowEnabled(hwnd) || (job && job->afterSave != Action::none)) {
            report("Finish the current session action first");
            return;
        }
        if (job) {
            queue.push_back(std::move(paths));
            report("Load queued");
        } else
            start(Action::loadFiles, std::move(paths));
    }
    void apply(Action action, Workspace next, Text outcome = {}) {
        if (action == Action::restartUpdate) {
            restart();
            return;
        }
        if (action == Action::close) {
            DestroyWindow(hwnd);
            return;
        }
        data = std::move(next);
        studio.resetWorkspace(data);
        sessionTitle();
        report(action == Action::loadFiles && outcome.empty() ? "Session opened" : std::move(outcome));
    }
    // Replacement reaches this gate only after the load has completed and validated.
    void request(Action action, Workspace next = {}) {
        if (!IsWindowEnabled(hwnd)) return;
        if (job) { report("Wait for the current operation, then try again"); return; }
        const bool restartWouldChangeSession = action == Action::restartUpdate &&
            (!data.loadedSession.empty() || !data.session.cohorts.empty()) && !data.matchesSavedSession(data.loadedSession);
        if (data.dirty() || restartWouldChangeSession) {
            auto choice = DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(102), hwnd, saveDecision, 0);
            if (choice == IDYES) {
                Text error;
                auto paths = data.loadedSession.empty() ? pickPaths(hwnd, Picker::session, error) : Vector<Text>{data.loadedSession};
                if (paths.empty() || !error.empty()) { report(error.empty() ? "Session unchanged" : error); return; }
                // Saving over the document being opened supersedes that pre-save snapshot.
                if (action == Action::loadFiles && samePath(paths.front(), next.loadedSession, error)) action = Action::none;
                if (!error.empty()) { report(std::move(error)); return; }
                start(Action::save, std::move(paths), action, std::move(next));
                return;
            }
            if (choice != IDNO) { report(choice == -1 ? "Could not open save prompt" : "Session unchanged"); return; }
        }
        apply(action, std::move(next));
    }
    void complete() {
        if (!job) return;
        // Worker posts only after publishing its result. Join before reading or freeing it.
        WaitForSingleObject(job->thread, INFINITE);
        auto done = std::move(job);
        studio.readOnly = false;
        if (!done->error.empty()) {
            if (done->action == Action::loadFiles && containsSession(done->paths))
                report("Session not opened: " + done->error);
            else report(std::move(done->error));
        } else if (done->action == Action::loadFiles) {
            if (containsSession(done->paths)) request(Action::loadFiles, std::move(done->next));
            else apply(Action::loadFiles, std::move(done->next), std::move(done->importOutcome));
        } else {
            if (done->action == Action::save) {
                data.markSaved(done->paths.front(), std::move(done->savedFingerprint));
                sessionTitle();
            }
            if (done->afterSave != Action::none) apply(done->afterSave, std::move(done->next));
            else report("Saved " + fileName(done->paths.front()));
        }
        if (!job && !queue.empty() && IsWindow(hwnd)) {
            auto next = std::move(queue.front());
            queue.erase(queue.begin());
            start(Action::loadFiles, std::move(next));
        }
    }
    void act(Action a) {
        if (a == Action::none) return;
        if (a == Action::checkUpdate) { startUpdate(); return; }
        if (a == Action::clear) { request(a); return; }
        if (job) {
            report("An operation is in progress");
            return;
        }
        if (a == Action::confirmRemove) {
            Text error;
            const auto prompt = wideText(studio.removalPrompt, error);
            const bool confirmed = error.empty() && MessageBoxW(hwnd, prompt.data(), L"Remove from session",
                MB_OKCANCEL | MB_DEFBUTTON2 | MB_ICONQUESTION) == IDOK;
            studio.finishRemoval(data, confirmed);
            if (!error.empty()) report(std::move(error));
            return;
        }
        if (a == Action::edit) {
            edit();
            return;
        }
        if (a == Action::loadFolder || a == Action::loadFiles) {
            Text error;
            auto paths = pickPaths(hwnd, a == Action::loadFolder ? Picker::folder : Picker::files, error);
            if (!error.empty())
                report(std::move(error));
            else
                load(std::move(paths));
            return;
        }
        if (a == Action::restartUpdate) {
            if (!studio.updateVersion.empty()) request(a);
            return;
        }
        const bool saving = a == Action::save || a == Action::saveAs;
        if (saving ? !data.hasDocument() : data.results.empty()) {
            report(saving ? "Open a session or load measurements first" : "Load measurements first");
            return;
        }
        if (a == Action::save && !data.loadedSession.empty()) {
            start(Action::save, {data.loadedSession});
            return;
        }
        auto kind = saving                ? Picker::session
                    : a == Action::bundle ? Picker::folder
                                          : a == Action::csv ? Picker::csv : Picker::xlsx;
        Text error;
        auto paths = pickPaths(hwnd, kind, error);
        if (!error.empty())
            report(std::move(error));
        else if (!paths.empty())
            start(saving ? Action::save : a, std::move(paths));
    }
    void drop(HDROP value) {
        struct Finish {
            HDROP h;
            ~Finish() { DragFinish(h); }
        } cleanup{value};
        Vector<Text> files;
        const UINT n = DragQueryFileW(value, 0xffffffff, nullptr, 0);
        for (UINT i = 0; i < n; ++i) {
            Vector<wchar_t> p(size_t(DragQueryFileW(value, i, nullptr, 0)) + 1);
            const auto used = DragQueryFileW(value, i, p.data(), UINT(p.size()));
            Text error;
            files.push_back(narrowPath({p.data(), used}, error));
            if (!error.empty()) {
                report(std::move(error));
                return;
            }
        }
        load(std::move(files));
    }
    LRESULT message(UINT msg, WPARAM wp, LPARAM lp) {
        const float x = dip(GET_X_LPARAM(lp)), y = dip(GET_Y_LPARAM(lp));
        switch (msg) {
        case WM_CREATE:
            dpi = GetDpiForWindow(hwnd);

            DragAcceptFiles(hwnd, TRUE);
            return 0;
        case WM_TIMER:
            if (wp == updateTimer) startUpdate();
            return 0;
        case updateFinished:
            finishUpdate();
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd, &ps);
            frame(false);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_GETMINMAXINFO: {
            RECT r{0, 0, px(1024), px(680)};
            AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
            auto* bounds = reinterpret_cast<MINMAXINFO*>(lp);
            bounds->ptMinTrackSize = {r.right - r.left, r.bottom - r.top};
            return 0;
        }
        case WM_DPICHANGED: {
            dpi = HIWORD(wp);
            if (editor) setEditorFont();
            auto& r = *reinterpret_cast<RECT*>(lp);
            SetWindowPos(hwnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
                         SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW);
            studio.invalidate();
            refresh();
            return 0;
        }
        case WM_SIZE:
            if (wp != SIZE_MINIMIZED) {
                ValidateRect(hwnd, nullptr);
                frame(true);
            }
            return 0;
        case WM_CONTEXTMENU: {
            if (editor) break;
            POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            if (lp != -1) ScreenToClient(hwnd, &p);
            auto name = studio.identityAt(data, dip(p.x), dip(p.y));
            if (!name.empty()) {
                Text error;
                auto title = wideText(name, error);
                if (error.empty()) MessageBoxW(hwnd, title.data(), L"Measurement identity", MB_OK);
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            if (!endEdit(true)) return 0;
            SetFocus(hwnd);
            pressed = true;
            SetCapture(hwnd);
            const auto a = studio.down(data, x, y);
            if (a != Action::none) {
                pressed = false;
                ReleaseCapture();
                act(a);
            }
            refresh();
            return 0;
        }
        case WM_MOUSEMOVE:
            if (pressed) {
                act(studio.move(data, x, y));
                refresh();
            } else {
                TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tracking);
                if (studio.hover(x, y)) refresh();
            }
            return 0;
        case WM_MOUSELEAVE:
            if (studio.hover(-1, -1)) refresh();
            return 0;
        case WM_LBUTTONUP:
            if (pressed) {
                pressed = false;
                auto a = studio.up(data, x, y);
                ReleaseCapture();
                act(a);

                refresh();
            }
            return 0;
        case WM_CAPTURECHANGED:
            if (pressed) {
                pressed = false;
                studio.cancel();
                refresh();
            }
            return 0;
        case WM_MOUSEWHEEL: {
            POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(hwnd, &p);
            wheelRemainder += GET_WHEEL_DELTA_WPARAM(wp);
            studio.wheel(data, dip(p.x), dip(p.y), wheelRemainder / WHEEL_DELTA);
            wheelRemainder %= WHEEL_DELTA;
            refresh();
            return 0;
        }
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) {
                pressed = false;
                studio.cancel();
                if (GetCapture() == hwnd) ReleaseCapture();
                refresh();
                return 0;
            }
            act(studio.key(data, unsigned(wp), GetKeyState(VK_CONTROL) < 0, GetKeyState(VK_SHIFT) < 0));
            refresh();
            return 0;
        case WM_DROPFILES:
            drop(reinterpret_cast<HDROP>(wp));
            return 0;
        case finished:
            complete();
            return 0;
        case WM_CLOSE:
            if (IsWindowEnabled(hwnd) && endEdit(true)) request(Action::close);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
};
LRESULT CALLBACK procedure(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) noexcept {
    auto* desktop = reinterpret_cast<Desktop*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        desktop = static_cast<Desktop*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        desktop->hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(desktop));
    }
    if (!desktop) return DefWindowProcW(hwnd, msg, wp, lp);
    return desktop->message(msg, wp, lp);
}
} // namespace
int runStudio(Vector<Text> initial, bool portable, Text& error) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) {
        error = "Could not initialize the Windows desktop";
        return 1;
    }
    struct Apartment {
        ~Apartment() { CoUninitialize(); }
    } apartment;
    auto exe = updateExePath();
    if (!portable && handoffStudio(exe, initial)) return 0;
    cleanupUpdate(exe);
    Desktop d;
    d.exePath = std::move(exe);
    d.portable = portable;
    auto module = GetModuleHandleW(nullptr);
    WNDCLASSW wc{};
    wc.lpfnWndProc = procedure;
    wc.hInstance = module;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(module, MAKEINTRESOURCEW(101));
    wc.lpszClassName = L"ParamEx.Studio";
    if (!RegisterClassW(&wc)) {
        error = "Could not register the Studio window";
        return 1;
    }
    const UINT dpi = GetDpiForSystem();
    RECT r{0, 0, MulDiv(1280, dpi, 96), MulDiv(820, dpi, 96)}, area{};
    AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
    // Native EDIT children need a redirected GDI surface above the composition visual.
    HWND w = CreateWindowExW(0, wc.lpszClassName, L"ParamEx · Studio",
                             WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                             (std::min)(r.right - r.left, area.right - area.left),
                             (std::min)(r.bottom - r.top, area.bottom - area.top), nullptr, nullptr, module, &d);
    if (!w) {
        error = "Could not open the Studio";
        return 1;
    }
    ShowWindow(w, SW_SHOWNORMAL);
    UpdateWindow(w);
    SetTimer(w, updateTimer, 2500, nullptr);
    if (!initial.empty()) d.load(std::move(initial));
    MSG m{};
    BOOL status;
    while ((status = GetMessageW(&m, nullptr, 0, 0)) > 0) {
        if (d.editor && m.hwnd == d.editor && m.message == WM_KEYDOWN &&
            (m.wParam == VK_RETURN || m.wParam == VK_ESCAPE || m.wParam == VK_TAB)) {
            d.endEdit(m.wParam != VK_ESCAPE);
            continue;
        }
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    if (status < 0) {
        error = "Could not read the Studio message queue";
        return 1;
    }
    return int(m.wParam);
}
} // namespace px
