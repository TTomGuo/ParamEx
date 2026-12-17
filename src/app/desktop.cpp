#include "entry.h"
#include "core/utf.h"
#include "platform/dialogs.h"
#include "platform/files.h"
#include "platform/surface.h"
#include "ui/studio.h"
#include "ui/workspace.h"
#include "platform/updater.h"
#include "platform/win32.h"
#include "platform/window_placement.h"
#include <windows.h>
#include <dwmapi.h>
#include <ole2.h>
#include <wrl/implements.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>

namespace px {
namespace {
constexpr UINT finished = WM_APP + 1;
constexpr UINT updateFinished = WM_APP + 2;
constexpr UINT_PTR updateTimer = 1, copyTimer = 2, caretTimer = 3, animTimer = 4;
using Action = StudioAction;
enum class EditEnd { cancel, commit, blur };
UINT monitorDpi(const RECT& work) {
    // A hidden top-level window inherits the target monitor's PerMonitorV2 DPI.
    const HWND probe = CreateWindowExW(0, L"STATIC", nullptr, WS_POPUP, work.left, work.top, 1, 1, nullptr,
                                       nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!probe) return 0;
    const UINT dpi = GetDpiForWindow(probe);
    DestroyWindow(probe);
    return dpi;
}
void syncMenuTheme(bool dark) {
    // UxTheme ordinal 135 had a different signature before Windows 10 1903.
    const auto theme = GetModuleHandleW(L"uxtheme.dll");
    if (!theme) return;
    using GetVersion = LONG(WINAPI*)(OSVERSIONINFOW*);
    auto version = std::bit_cast<GetVersion>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"));
    OSVERSIONINFOW os{};
    os.dwOSVersionInfoSize = sizeof(os);
    if (!version || version(&os) != 0 || os.dwBuildNumber < 18362) return;

    enum class AppMode { system, allowDark, forceDark, forceLight };
    using SetPreferredAppMode = AppMode(WINAPI*)(AppMode);
    using FlushMenuThemes = void(WINAPI*)();
    auto set = std::bit_cast<SetPreferredAppMode>(GetProcAddress(theme, MAKEINTRESOURCEA(135)));
    auto flush = std::bit_cast<FlushMenuThemes>(GetProcAddress(theme, MAKEINTRESOURCEA(136)));
    if (!set || !flush) return;
    HIGHCONTRASTW contrast{};
    contrast.cbSize = sizeof(contrast);
    if (!SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0)) return;
    set((contrast.dwFlags & HCF_HIGHCONTRASTON) ? AppMode::system
        : dark                                  ? AppMode::forceDark
                                                : AppMode::forceLight);
    flush();
}
bool animationPreference() {
    if (!GetSystemMetrics(SM_REMOTESESSION)) {
        BOOL enabled = FALSE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0);
        return enabled != FALSE;
    }
    // Remote sessions can suppress the SPI value independently of the user's setting.
    BYTE mask[16];
    DWORD bytes = sizeof mask;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"UserPreferencesMask", RRF_RT_REG_BINARY,
                     nullptr, mask, &bytes) != ERROR_SUCCESS)
        return true;
    return remoteAnimationsEnabled({mask, bytes});
}
// The UI owns the job and freezes its source until the worker has joined. Only the UI installs next.
struct Job {
    HWND owner{};
    UniqueHandle thread;
    Action action = Action::none;
    Action afterSave = Action::none;
    Vector<Text> paths;
    Text error, importOutcome, savedFingerprint;
    Workspace next;
    const Workspace* source = nullptr;
    bool execute() {
        const auto& path = paths.front();
        switch (action) {
        case Action::loadFiles:
            return (containsSession(paths) || next.seedFrom(*source, error)) &&
                   next.load(paths, error, {}, &importOutcome);
        case Action::save:
            return source->save(path, error, &savedFingerprint);
        case Action::bundle:
            return source->bundle(path, error);
        case Action::xlsx:
            return source->exportTable(path, error);
        default:
            return false;
        }
    }
    static DWORD WINAPI run(void* arg) noexcept {
        auto& j = *static_cast<Job*>(arg);
        if (!j.execute() && j.error.empty()) j.error = "The operation did not complete";
        PostMessageW(j.owner, finished, 0, 0);
        return 0;
    }
};
bool copyText(HWND owner, const Vector<wchar_t>& text) {
    const auto bytes = text.size() * sizeof(wchar_t); // Includes the terminator.
    auto memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!memory) return false;
    if (auto dest = GlobalLock(memory)) {
        std::memcpy(dest, text.data(), bytes);
        GlobalUnlock(memory);
        if (OpenClipboard(owner)) {
            const bool copied = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, memory);
            CloseClipboard();
            if (copied) return true; // Clipboard owns memory now.
        }
    }
    GlobalFree(memory);
    return false;
}
struct Desktop;
struct DropTarget final
    : Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IDropTarget> {
    explicit DropTarget(Desktop& owner) : desktop(owner) {}
    Desktop& desktop;
    FORMATETC format{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    bool hasFiles = false;
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject*, DWORD, POINTL, DWORD*) override;
    HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL, DWORD*) override;
    HRESULT STDMETHODCALLTYPE DragLeave() override;
    HRESULT STDMETHODCALLTYPE Drop(IDataObject*, DWORD, POINTL, DWORD*) override;
};
// The message loop owns Desktop. HWND callbacks borrow it from WM_NCCREATE through destruction.
struct Desktop {
    HWND hwnd = nullptr, editor = nullptr;
    HFONT font = nullptr;
    int editorHeight = 0;
    unsigned dpi = 96;
    CaptionButton captionPress = CaptionButton::none;
    UINT wheelLines = 3;
    bool frameDark = false, animRunning = false;
    UniqueHandle frameTimer{
        CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS)};
    LARGE_INTEGER frequency{};
    bool titleDirty = false, clientCapture = false, portable = false;
    bool caretRunning = false;
    Studio studio;
    Surface surface{studio.measurer()};
    Workspace data;
    Action pendingAction = Action::none;
    Workspace pendingNext;
    std::unique_ptr<Job> job;
    Text exePath, recentFile, themeFile, placementFile;
    UniqueHandle updateThread, cancelUpdate;
    Text installedVersion;
    UpdateResult updateResult = UpdateResult::Failed;
    Vector<Vector<Text>> queue;
    ~Desktop() {
        if (updateThread) {
            SetEvent(cancelUpdate.get());
            WaitForSingleObject(updateThread.get(), INFINITE);
        }
        // A quit posted by the host must keep worker data alive until it exits.
        if (job) WaitForSingleObject(job->thread.get(), INFINITE);
        if (font) DeleteObject(font);
    }
    int px(float dip) const { return int(std::lround(dip * dpi / 96)); }
    float dip(int physical) const { return physical * 96.f / dpi; }
    int frameInset() const {
        return GetSystemMetricsForDpi(SM_CXFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
    }
    POINT windowSize(float width, float height) const {
        const int inset = frameInset();
        return {px(width) + 2 * inset, px(height) + inset};
    }
    void rememberWindow() const {
        if (placementFile.empty() || IsIconic(hwnd)) return;
        WINDOWPLACEMENT state{};
        state.length = sizeof(state);
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        if (!GetWindowPlacement(hwnd, &state) ||
            !GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor))
            return;
        // WINDOWPLACEMENT uses workspace coordinates for a non-tool window.
        OffsetRect(&state.rcNormalPosition, monitor.rcWork.left - monitor.rcMonitor.left,
                   monitor.rcWork.top - monitor.rcMonitor.top);
        savePlacement(placementFile, {state.rcNormalPosition, dpi, state.showCmd == SW_SHOWMAXIMIZED});
    }
    int hitTest(LPARAM lp) {
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(hwnd, &pt);
        return clientHit(pt);
    }
    int clientHit(POINT pt) {
        if (!IsZoomed(hwnd)) {
            RECT client{};
            GetClientRect(hwnd, &client);
            const int inset = frameInset();
            const bool left = pt.x < inset, right = pt.x >= client.right - inset;
            if (pt.y < inset) return left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP;
            if (pt.y >= client.bottom) return left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
            if (pt.x < 0) return HTLEFT;
            if (pt.x >= client.right) return HTRIGHT;
        }
        const float x = dip(pt.x), y = dip(pt.y);
        switch (studio.captionAt(x, y)) {
        case CaptionButton::minimize:
            return HTMINBUTTON;
        case CaptionButton::maximize:
            return HTMAXBUTTON;
        case CaptionButton::close:
            return HTCLOSE;
        default:
            return studio.isCaptionDrag(data, x, y) ? HTCAPTION : HTCLIENT;
        }
    }
    static void setCursor(Cursor cursor) {
        static const HCURSOR cursors[]{LoadCursorW(nullptr, IDC_ARROW),  LoadCursorW(nullptr, IDC_IBEAM),
                                       LoadCursorW(nullptr, IDC_SIZEWE), LoadCursorW(nullptr, IDC_SIZENS),
                                       LoadCursorW(nullptr, IDC_HAND),   LoadCursorW(nullptr, IDC_CROSS),
                                       LoadCursorW(nullptr, IDC_SIZEALL)};
        SetCursor(cursors[size_t(cursor)]);
    }
    // Only the client press owns this capture. Caption buttons and system move/size loops
    // can independently capture the same HWND.
    void releaseClient() {
        if (!clientCapture) return;
        clientCapture = false;
        if (GetCapture() == hwnd) ReleaseCapture();
    }
    void cancelClient() {
        if (!clientCapture) return;
        studio.cancelPress();
        releaseClient();
        refresh();
    }
    std::optional<POINT> clientPointer() const {
        POINT p{};
        if (studio.dragHover || !IsWindowEnabled(hwnd) || !GetCursorPos(&p)) return {};
        if (const HWND capture = GetCapture()) {
            if (capture != hwnd || !clientCapture) return {};
        } else {
            const HWND under = WindowFromPoint(p);
            if (under != hwnd && (!editor || under != editor)) return {};
        }
        if (!ScreenToClient(hwnd, &p)) return {};
        return p;
    }
    void refreshCursor(POINT p) {
        if (!clientCapture) {
            if (editor && ChildWindowFromPointEx(hwnd, p, CWP_SKIPINVISIBLE) == editor)
                return setCursor(Cursor::ibeam);
            const int hit = clientHit(p);
            if (hit != HTCLIENT) {
                DefWindowProcW(hwnd, WM_SETCURSOR, reinterpret_cast<WPARAM>(hwnd), MAKELPARAM(hit, WM_MOUSEMOVE));
                return;
            }
        }
        setCursor(studio.cursorAt(data, dip(p.x), dip(p.y)));
    }
    static CaptionButton captionButton(WPARAM hit) {
        return hit == HTMINBUTTON   ? CaptionButton::minimize
               : hit == HTMAXBUTTON ? CaptionButton::maximize
               : hit == HTCLOSE     ? CaptionButton::close
                                    : CaptionButton::none;
    }
    void hoverCaption(CaptionButton button) {
        if (std::exchange(studio.captionHover, button) != button) InvalidateRect(hwnd, nullptr, FALSE);
    }
    CaptionButton capturedButton(float x, float y) const {
        if (!studio.maximized && y < dip(frameInset())) return CaptionButton::none;
        return studio.captionAt(x, y);
    }
    void releaseCaption(CaptionButton button) {
        const auto down = std::exchange(captionPress, CaptionButton::none);
        if (GetCapture() == hwnd) ReleaseCapture();
        hoverCaption(CaptionButton::none);
        if (button != down || down == CaptionButton::none) return;
        const auto command = down == CaptionButton::close      ? SC_CLOSE
                             : down == CaptionButton::minimize ? SC_MINIMIZE
                             : IsZoomed(hwnd)                  ? SC_RESTORE
                                                               : SC_MAXIMIZE;
        SendMessageW(hwnd, WM_SYSCOMMAND, command, 0);
    }
    void stopCaret() {
        if (caretRunning) KillTimer(hwnd, caretTimer);
        caretRunning = false;
    }
    static COLORREF colorRef(uint32_t rgb) { return RGB(rgb >> 16, rgb >> 8, rgb); }
    void updateFrame() {
        // Keep down-level DWM attributes optional and out of the static import table.
        frameDark = studio.dark;
        syncMenuTheme(frameDark);
        HMODULE dwm = LoadLibraryExW(L"dwmapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!dwm) return;
        if (auto extend = std::bit_cast<decltype(&DwmExtendFrameIntoClientArea)>(
                GetProcAddress(dwm, "DwmExtendFrameIntoClientArea"))) {
            const MARGINS margins{0, 0, 1, 0};
            extend(hwnd, &margins);
        }
        if (auto set =
                std::bit_cast<decltype(&DwmSetWindowAttribute)>(GetProcAddress(dwm, "DwmSetWindowAttribute"))) {
            const BOOL dark = frameDark;
            const auto colors = studio.editorColors();
            const COLORREF caption = colorRef(colors.background), ink = colorRef(colors.foreground);
            const COLORREF border = colorRef(colors.border);
            const auto corners = DWMWCP_ROUND;
            set(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof dark);
            set(hwnd, DWMWA_CAPTION_COLOR, &caption, sizeof caption);
            set(hwnd, DWMWA_TEXT_COLOR, &ink, sizeof ink);
            set(hwnd, DWMWA_BORDER_COLOR, &border, sizeof border);
            set(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof corners);
        }
        FreeLibrary(dwm);
    }
    void animationTimer(bool run) {
        if (animRunning == run) return;
        animRunning = run;
        if (!run) {
            if (frameTimer)
                CancelWaitableTimer(frameTimer.get());
            else
                KillTimer(hwnd, animTimer);
            return;
        }
        constexpr int intervalMs = 8;
        if (frameTimer) {
            LARGE_INTEGER due;
            due.QuadPart = -intervalMs * 10000LL; // Relative, in 100 ns units.
            if (SetWaitableTimer(frameTimer.get(), &due, intervalMs, nullptr, nullptr, FALSE)) return;
            frameTimer.reset();
        }
        if (!SetTimer(hwnd, animTimer, intervalMs, nullptr)) {
            animRunning = false;
            studio.animationsEnabled = false;
            studio.invalidate();
            InvalidateRect(hwnd, nullptr, FALSE);
        }
    }
    void settings() {
        SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &wheelLines, 0);
        studio.animationsEnabled = animationPreference();
        if (!studio.animationsEnabled) animationTimer(false);
        studio.invalidate();
    }
    void refresh() {
        if (frameDark != studio.dark) {
            updateFrame();
            saveTheme(themeFile, studio.dark);
        }
        if (caretRunning && !studio.searchFocused()) stopCaret();
        if (titleDirty != data.dirty()) sessionTitle();
        InvalidateRect(hwnd, nullptr, FALSE);
    }
    void refreshAfterInput() {
        if (studio.searchFocused()) {
            studio.caretVisible = GetFocus() == hwnd;
            const UINT interval = GetCaretBlinkTime();
            // Replacing the timer gives each edit a full visible interval.
            if (studio.caretVisible && interval && interval != INFINITE)
                caretRunning = SetTimer(hwnd, caretTimer, interval, nullptr) != 0;
            else
                stopCaret();
        }
        refresh();
    }
    static DWORD WINAPI runUpdate(void* arg) noexcept {
        auto& d = *static_cast<Desktop*>(arg);
        d.updateResult = checkUpdate(d.exePath, d.cancelUpdate.get(), d.installedVersion);
        PostMessageW(d.hwnd, updateFinished, 0, 0);
        return 0;
    }
    void startUpdate() {
        if (updateThread || !studio.updateVersion.empty()) return;
        SetTimer(hwnd, updateTimer, 6 * 60 * 60 * 1000, nullptr);
        if (!cancelUpdate) cancelUpdate.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        if (cancelUpdate && !exePath.empty())
            updateThread.reset(CreateThread(nullptr, 0, runUpdate, this, 0, nullptr));
        studio.updateState = updateThread ? UpdateView::checking : UpdateView::failed;
        studio.invalidate();
        refresh();
    }
    void finishUpdate() {
        if (!updateThread) return;
        WaitForSingleObject(updateThread.get(), INFINITE);
        updateThread.reset();
        switch (updateResult) {
        case UpdateResult::Installed:
            studio.updateVersion = std::move(installedVersion);
            KillTimer(hwnd, updateTimer);
            break;
        case UpdateResult::Current:
            studio.updateState = UpdateView::current;
            break;
        case UpdateResult::NotWritable:
            studio.updateState = UpdateView::notWritable;
            break;
        case UpdateResult::Failed:
            studio.updateState = UpdateView::failed;
            break;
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
            report("Could not start the updated ParamEx");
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
        if (titleDirty) studio.sessionName = studio.sessionName.empty() ? "• Unsaved" : "• " + studio.sessionName;
        Text error;
        auto title = wideText(studio.sessionName.empty() ? "ParamEx" : studio.sessionName + " — ParamEx", error);
        if (error.empty()) SetWindowTextW(hwnd, title.data());
        studio.invalidate();
    }
    void recent(const Text& path, bool snapshot = false) {
        if (path.empty()) return;
        if (!snapshot) recordRecentSession(recentFile, studio.recentSessions, path);
        Text error;
        auto fullPath = widePath(absolutePath(path, error), error);
        if (error.empty()) {
            std::ranges::replace(fullPath, L'/', L'\\');
            SHAddToRecentDocs(SHARD_PATHW, fullPath.data());
        }
    }
    bool inInspector() const { return studio.layout.inspector.contains(studio.editRect.x, studio.editRect.y); }
    void placeEditor() {
        auto r = studio.editRect;
        const float inset = inInspector() ? 0.f : 3.f;
        const int left = px(r.x + inset), top = px(r.y), height = px(r.y + r.h) - top;
        const int textHeight = std::min(height, editorHeight);
        SetWindowPos(editor, HWND_TOP, left, top + (height - textHeight) / 2, px(r.x + r.w - inset) - left,
                     textHeight, SWP_NOACTIVATE);
    }
    void setEditorFont() {
        auto next =
            CreateFontW(-px(12), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                        CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        if (next) {
            SendMessageW(editor, WM_SETFONT, reinterpret_cast<WPARAM>(next), TRUE);
            if (inInspector()) SendMessageW(editor, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
            if (font) DeleteObject(font);
            font = next;
        }
        HDC dc = GetDC(editor);
        auto previous = SelectObject(dc, font);
        TEXTMETRICW metrics{};
        editorHeight = GetTextMetricsW(dc, &metrics) ? metrics.tmHeight : px(16);
        SelectObject(dc, previous);
        ReleaseDC(editor, dc);
    }
    void edit() {
        if (!studio.editRect.w || !studio.editRect.h) return;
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
        const auto align = inInspector() ? ES_LEFT : ES_RIGHT;
        editor =
            CreateWindowExW(0, L"EDIT", value.data(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | align,
                            0, 0, 0, 0, hwnd, nullptr, nullptr, nullptr);
        if (!editor) {
            studio.dismissTransient();
            report("Could not open the editor");
            return;
        }
        setEditorFont();
        placeEditor();
        SetFocus(editor);
        SendMessageW(editor, EM_SETSEL, 0, -1);
    }
    void endEdit(EditEnd how) {
        if (!editor) return;
        if (how != EditEnd::cancel) {
            Vector<wchar_t> value(size_t(GetWindowTextLengthW(editor)) + 1);
            const auto used = GetWindowTextW(editor, value.data(), int(value.size()));
            Text error;
            auto text = narrowPath({value.data(), size_t(used)}, error);
            if (!error.empty() || !studio.commit(data, text, error)) {
                if (how == EditEnd::commit) {
                    report(std::move(error));
                    SetFocus(editor);
                    return;
                }
                // An invalid draft cannot veto the action that moved focus away.
                how = EditEnd::cancel;
            }
        }
        if (how == EditEnd::cancel) studio.cancel();
        HWND old = editor;
        editor = nullptr;
        DestroyWindow(old);
        SetFocus(hwnd);
        refresh();
    }
    void frame(bool sync) {
        // Sample once before layout. Reuse the same client point after editor placement.
        const auto pointer = clientPointer();
        if (!clientCapture) studio.hover(pointer ? dip(pointer->x) : -1, pointer ? dip(pointer->y) : -1);
        Text error;
        if (!surface.paint(
                hwnd, float(dpi),
                [](Painter& p, float w, float h, void* arg) {
                    auto& d = *static_cast<Desktop*>(arg);
                    LARGE_INTEGER now;
                    QueryPerformanceCounter(&now);
                    d.studio.advanceAnimations(now.QuadPart * 1000.0 / d.frequency.QuadPart);
                    d.studio.resize(w, h);
                    d.studio.paint(p, d.data);
                },
                this, error, sync)) {
            if (error.empty()) {
                refresh();
                return;
            }
            animationTimer(false);
            Text conversion;
            auto title = wideText("ParamEx · " + error, conversion);
            SetWindowTextW(hwnd, conversion.empty() ? title.data() : L"ParamEx · Rendering failed");
            return;
        }
        animationTimer(studio.animating() && !IsIconic(hwnd));
        if (!studio.hasPress()) releaseClient();
        if (editor) {
            if (studio.editRect.w > 0 && studio.editRect.h > 0)
                placeEditor();
            else
                endEdit(EditEnd::cancel);
        }
        if (pointer) refreshCursor(*pointer);
    }
    void start(Action action, Vector<Text> paths, Action afterSave = Action::none, Workspace next = {}) {
        auto task = std::make_unique<Job>();
        task->owner = hwnd;
        task->source = &data;
        task->action = action;
        task->afterSave = afterSave;
        task->next = std::move(next);
        task->paths = std::move(paths);
        task->thread.reset(CreateThread(nullptr, 0, Job::run, task.get(), 0, nullptr));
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
        if (paths.empty()) return;
        endEdit(EditEnd::blur);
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
    void show(Workspace next, Text outcome) {
        data = std::move(next);
        studio.resetWorkspace(data);
        sessionTitle();
        report(std::move(outcome));
    }
    void apply(Action action, Workspace next) {
        if (action == Action::restartUpdate) {
            restart();
            return;
        }
        if (action == Action::close) {
            DestroyWindow(hwnd);
            return;
        }
        if (action == Action::loadFiles) recent(next.loadedSession);
        show(std::move(next), action == Action::loadFiles ? "Session opened" : "");
    }
    // Replacement reaches this gate only after the load has completed and validated.
    void request(Action action, Workspace next = {}) {
        if (studio.savePrompt || !IsWindowEnabled(hwnd)) return;
        if (job) {
            report("Wait for the current operation, then try again");
            return;
        }
        endEdit(EditEnd::blur);
        const bool restartWouldChangeSession = action == Action::restartUpdate &&
                                               (!data.loadedSession.empty() || !data.session.cohorts.empty()) &&
                                               !data.matchesSavedSession(data.loadedSession);
        if (data.dirty() || restartWouldChangeSession) {
            EndMenu();
            studio.dismissTransient();
            releaseClient();
            pendingAction = action;
            pendingNext = std::move(next);
            studio.savePrompt = true;
            studio.invalidate();
            refresh();
            return;
        }
        apply(action, std::move(next));
    }
    void resolvePrompt(Action choice) {
        auto action = std::exchange(pendingAction, Action::none);
        auto next = std::exchange(pendingNext, Workspace{});
        studio.savePrompt = false;
        studio.invalidate();
        if (choice == Action::confirmCancel) {
            report("Session unchanged");
        } else if (choice == Action::confirmDiscard) {
            apply(action, std::move(next));
        } else {
            refresh(); // Remove the in-app modal before opening the Save As picker, if needed.
            Text error;
            auto paths = data.loadedSession.empty() ? pickPaths(hwnd, Picker::session, error)
                                                    : Vector<Text>{data.loadedSession};
            if (paths.empty() || !error.empty()) {
                report(error.empty() ? "Session unchanged" : error);
                return;
            }
            // Saving over the document being opened supersedes that pre-save snapshot.
            if (action == Action::loadFiles && samePath(paths.front(), next.loadedSession, error))
                action = Action::none;
            if (!error.empty()) {
                report(std::move(error));
                return;
            }
            start(Action::save, std::move(paths), action, std::move(next));
        }
    }
    void resumeLoads() {
        if (job || studio.savePrompt || queue.empty() || !IsWindow(hwnd)) return;
        auto next = std::move(queue.front());
        queue.erase(queue.begin());
        start(Action::loadFiles, std::move(next));
    }
    void complete() {
        if (!job) return;
        // Worker posts only after publishing its result. Join before reading or freeing it.
        WaitForSingleObject(job->thread.get(), INFINITE);
        auto done = std::move(job);
        studio.readOnly = false;
        if (!done->error.empty()) {
            if (done->action == Action::loadFiles && containsSession(done->paths))
                report("Session not opened: " + done->error);
            else
                report(std::move(done->error));
        } else if (done->action == Action::loadFiles) {
            if (containsSession(done->paths))
                request(Action::loadFiles, std::move(done->next));
            else
                show(std::move(done->next), std::move(done->importOutcome));
        } else {
            if (done->action == Action::save) {
                data.markSaved(done->paths.front(), std::move(done->savedFingerprint));
                recent(data.loadedSession);
                sessionTitle();
            }
            if (done->afterSave != Action::none)
                apply(done->afterSave, std::move(done->next));
            else
                report("Saved " + fileName(done->paths.front()));
        }
        resumeLoads();
    }
    void exportFile(Action action, const char* extension) {
        if (data.base.empty()) {
            report("Open a lot before exporting.");
            return;
        }
        Text error;
        const Text dir = data.base + "/ParamEx exports";
        if (!makeDirectories(dir, error)) {
            report(std::move(error));
            return;
        }
        Text name;
        if (studio.selected < data.results.size()) {
            const auto& row = data.results[studio.selected];
            name = row.device.empty() ? row.cohort : row.device;
        }
        if (name.empty()) name = "Lot";
        if (name.size() > 200) name.resize(utf8Floor(name, 200));
        for (char& c : name)
            if (static_cast<unsigned char>(c) < 32 || std::strchr("<>:\"/\\|?*.", c)) c = '_';
        SYSTEMTIME now;
        GetLocalTime(&now);
        char stamp[24];
        std::snprintf(stamp, sizeof(stamp), "-%04d%02d%02d-%02d%02d%02d", now.wYear, now.wMonth, now.wDay,
                      now.wHour, now.wMinute, now.wSecond);
        const Text stem = dir + "/" + name + stamp;
        Text path = stem + extension;
        for (unsigned n = 2; exists(path, error); ++n) path = stem + "-" + std::to_string(n) + extension;
        if (error.empty() && studio.exportView(data, action, path, error)) {
            if (action == Action::session) recent(path, true);
            report("Saved " + path);
        } else
            report(std::move(error));
    }
    void act(Action a) {
        if (a == Action::none) return;
        if (studio.savePrompt) {
            if (a == Action::confirmSave || a == Action::confirmDiscard || a == Action::confirmCancel) {
                resolvePrompt(a);
                resumeLoads();
            }
            return;
        }
        if (a == Action::checkUpdate) {
            startUpdate();
            return;
        }
        if (a == Action::clear) {
            request(a);
            return;
        }
        if (a == Action::removeRecent) {
            removeRecentSession(recentFile, studio.recentSessions, studio.openRecentPath);
            studio.invalidate();
            return;
        }
        if (job) {
            report("An operation is in progress");
            return;
        }
        switch (a) {
        case Action::png:
            return exportFile(a, ".png");
        case Action::svg:
            return exportFile(a, ".svg");
        case Action::tsv:
            return exportFile(a, ".tsv");
        case Action::csv:
            return exportFile(a, ".csv");
        case Action::session:
            return exportFile(a, ".paramex");
        default:
            break;
        }
        if (a == Action::copy) {
            Text error;
            const auto text = wideText(studio.resultsTsv(data), error);
            studio.copied = error.empty() && text.size() > 1 && copyText(hwnd, text);
            if (studio.copied)
                SetTimer(hwnd, copyTimer, 1600, nullptr);
            else
                report("Could not copy results");
            studio.invalidate();
            return;
        }
        if (a == Action::edit) {
            edit();
            return;
        }
        if (a == Action::openRecent) {
            const auto& path = studio.openRecentPath;
            Text error;
            if (!std::filesystem::is_regular_file(fileStatus(path, error)) && error.empty()) {
                removeRecentSession(recentFile, studio.recentSessions, path);
                report("Removed missing session from Recent: " + fileName(path));
            } else {
                load({path});
            }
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
        auto kind = saving ? Picker::session : a == Action::bundle ? Picker::folder : Picker::xlsx;
        Text error;
        auto paths = pickPaths(hwnd, kind, error);
        if (!error.empty())
            report(std::move(error));
        else if (!paths.empty())
            start(saving ? Action::save : a, std::move(paths));
    }
    void contextMenu(LPARAM lp) {
        cancelClient();
        if (studio.dismissMenu()) {
            refresh();
            return;
        }
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (lp != -1) ScreenToClient(hwnd, &p);
        auto target = studio.contextAt(data, dip(p.x), dip(p.y));
        if (!target) return;
        refresh();
        UpdateWindow(hwnd);
        if (target->path.empty() && studio.readOnly) return;
        if (lp == -1) {
            RECT client{};
            GetClientRect(hwnd, &client);
            p = {client.right / 2, client.bottom / 2};
        }
        ClientToScreen(hwnd, &p);
        Text error;
        // A literal ampersand in a filename is not a menu mnemonic.
        for (size_t i = 0; (i = target->label.find('&', i)) != Text::npos; i += 2) target->label.insert(i, 1, '&');
        auto label = wideText(target->label, error);
        auto path = widePath(target->path, error);
        std::ranges::replace(path, L'/', L'\\');
        if (!error.empty()) {
            report(std::move(error));
            return;
        }
        auto menu = CreatePopupMenu();
        if (!menu) return;
        enum : UINT { reveal = 1, copy, toggleExcluded, remove };
        AppendMenuW(menu, MF_STRING | MF_DISABLED | MF_GRAYED, 0, label.data());
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        if (!target->path.empty()) {
            AppendMenuW(menu, MF_STRING, reveal, L"Show in File Explorer");
            AppendMenuW(menu, MF_STRING, copy, L"Copy file path");
            if (!studio.readOnly) AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        }
        if (!studio.readOnly) {
            if (target->scope != RemovalScope::group && data.device(target->row))
                AppendMenuW(menu, MF_STRING, toggleExcluded,
                            data.results[target->row].excluded ? L"Include in Overall" : L"Exclude from Overall");
            AppendMenuW(menu, MF_STRING, remove, L"Remove from session");
        }
        const auto choice =
            TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, p.x, p.y, hwnd, nullptr);
        DestroyMenu(menu);
        refresh();
        if (studio.savePrompt) return;
        if (choice == reveal) {
            auto item = ILCreateFromPathW(path.data());
            const bool shown = item && SUCCEEDED(SHOpenFolderAndSelectItems(item, 0, nullptr, 0));
            ILFree(item);
            if (!shown) report("Could not show file in Explorer");
        } else if (choice == copy) {
            report(copyText(hwnd, path) ? "Copied file path" : "Could not copy file path");
        } else if (choice == toggleExcluded) {
            if (!data.setExcluded(target->row, !data.results[target->row].excluded, error))
                report(std::move(error));
            studio.invalidate();
            refresh();
        } else if (choice == remove) {
            studio.remove(data, target->row, target->scope);
            refresh();
        }
    }
    void dragHover(bool active) {
        if (studio.dragHover == active) return;
        studio.dragHover = active;
        studio.invalidate();
        refresh();
    }
    void loadDrop(HDROP value) {
        if (studio.savePrompt) {
            report("Respond to the save prompt first");
            return;
        }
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
    void drop(HDROP value) {
        loadDrop(value);
        DragFinish(value); // WM_DROPFILES transfers ownership; OLE uses ReleaseStgMedium instead.
    }
    void paint() {
        PAINTSTRUCT ps{};
        BeginPaint(hwnd, &ps);
        frame(false);
        EndPaint(hwnd, &ps);
    }
    void changeDpi(UINT scale, const RECT& r) {
        // SetWindowPos can send WM_SIZE synchronously. That frame needs the new scale.
        dpi = scale;
        if (editor) setEditorFont();
        SetWindowPos(hwnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW);
        studio.invalidate();
        refresh();
    }
    void pointerDown(float x, float y, bool doubleClick) {
        endEdit(EditEnd::blur);
        SetFocus(hwnd);
        const auto a = studio.down(data, x, y, doubleClick);
        if (studio.hasPress()) {
            if (a != Action::none)
                studio.up(data, x, y);
            else {
                SetCapture(hwnd);
                clientCapture = GetCapture() == hwnd;
                if (!clientCapture) studio.cancelPress();
            }
        }
        setCursor(studio.cursorAt(data, x, y));
        act(a);
        refreshAfterInput();
    }
    void keyDown(WPARAM wp, LPARAM lp) {
        if (!studio.savePrompt) {
            if (wp == VK_APPS) return;
            if (wp == VK_F10 && GetKeyState(VK_SHIFT) < 0) {
                if (!editor) contextMenu(-1);
                return;
            }
        }
        // Bit 30 marks auto-repeat. Toggle shortcuts fire once per press.
        if ((lp & (1L << 30)) && (wp == VK_F1 || wp == 'X' || wp == 'C' || wp == 'T' || wp == 'Z' || wp == 'F' ||
                                  wp == VK_OEM_4 || wp == VK_OEM_6))
            return;
        const auto action = studio.key(data, unsigned(wp), GetKeyState(VK_CONTROL) < 0, GetKeyState(VK_SHIFT) < 0);
        if (!studio.hasPress()) releaseClient();
        act(action);
        refreshAfterInput();
    }
    LRESULT message(UINT msg, WPARAM wp, LPARAM lp) {
        const float x = dip(GET_X_LPARAM(lp)), y = dip(GET_Y_LPARAM(lp));
        switch (msg) {
        case WM_NCCREATE:
            dpi = GetDpiForWindow(hwnd);
            break;
        case WM_NCCALCSIZE: {
            // The first RECT is the proposed window in both forms of this message.
            auto& r = *reinterpret_cast<RECT*>(lp);
            const int inset = frameInset();
            r.left += inset;
            r.right -= inset;
            r.bottom -= inset;
            if (IsZoomed(hwnd)) r.top += inset;
            return 0;
        }
        case WM_NCHITTEST:
            return hitTest(lp);
        case WM_NCRBUTTONDOWN:
            if (wp == HTCAPTION) return 0;
            break;
        case WM_NCRBUTTONUP:
            if (wp == HTCAPTION) {
                const auto command = TrackPopupMenuEx(GetSystemMenu(hwnd, FALSE), TPM_RETURNCMD | TPM_RIGHTBUTTON,
                                                      GET_X_LPARAM(lp), GET_Y_LPARAM(lp), hwnd, nullptr);
                if (command) SendMessageW(hwnd, WM_SYSCOMMAND, command, lp);
                return 0;
            }
            break;
        case WM_NCMOUSEMOVE: {
            TRACKMOUSEEVENT tracking{sizeof(tracking), TME_NONCLIENT | TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&tracking);
            hoverCaption(captionButton(wp));
            break;
        }
        case WM_NCMOUSELEAVE:
            hoverCaption(CaptionButton::none);
            break;
        case WM_NCLBUTTONDBLCLK:
        case WM_NCLBUTTONDOWN:
            if (studio.guideOpen && wp == HTCAPTION) {
                studio.cancel();
                refresh();
            } else if (studio.dismissMenu())
                refresh();
            if (auto button = captionButton(wp); button != CaptionButton::none) {
                captionPress = button;
                SetCapture(hwnd);
                hoverCaption(button);
                return 0;
            }
            break;
        case WM_NCLBUTTONUP:
            if (captionPress != CaptionButton::none) {
                releaseCaption(captionButton(wp));
                return 0;
            }
            break;
        case WM_ACTIVATE:
            studio.windowActive = LOWORD(wp) != WA_INACTIVE;
            if (!studio.windowActive) {
                cancelClient();
                studio.dismissMenu();
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            break;
        case WM_CREATE: {
            QueryPerformanceFrequency(&frequency);
            settings();
            updateFrame();
            auto target = Microsoft::WRL::Make<DropTarget>(*this);
            return target && SUCCEEDED(RegisterDragDrop(hwnd, target.Get())) ? 0 : -1;
        }
        case WM_SETTINGCHANGE:
            settings();
            syncMenuTheme(studio.dark);
            refreshAfterInput();
            break;
        case WM_SETFOCUS:
            if (studio.searchFocused()) refreshAfterInput();
            break;
        case WM_KILLFOCUS:
            stopCaret();
            if (studio.searchFocused()) {
                studio.caretVisible = false;
                refresh();
            }
            break;
        case WM_TIMER:
            if (wp == animTimer && animRunning) InvalidateRect(hwnd, nullptr, FALSE);
            if (wp == caretTimer && caretRunning && studio.searchFocused() && GetFocus() == hwnd) {
                studio.toggleCaret();
                refresh();
            }
            if (wp == updateTimer) startUpdate();
            if (wp == copyTimer) {
                KillTimer(hwnd, copyTimer);
                studio.copied = false;
                studio.invalidate();
                refresh();
            }
            return 0;
        case updateFinished:
            finishUpdate();
            return 0;
        case WM_PAINT:
            paint();
            return 0;
        case WM_CTLCOLOREDIT: {
            auto dc = reinterpret_cast<HDC>(wp);
            const auto colors = studio.editorColors(inInspector());
            const auto background = colorRef(colors.background);
            SetTextColor(dc, colorRef(colors.foreground));
            SetBkColor(dc, background);
            SetDCBrushColor(dc, background);
            return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_GETMINMAXINFO: {
            auto* bounds = reinterpret_cast<MINMAXINFO*>(lp);
            MONITORINFO monitor{};
            monitor.cbSize = sizeof(monitor);
            if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor))
                bounds->ptMinTrackSize = minimumTrack(monitor.rcWork, windowSize(1024, 680));
            return 0;
        }
        case WM_DPICHANGED:
            changeDpi(HIWORD(wp), *reinterpret_cast<const RECT*>(lp));
            return 0;
        case WM_SIZE:
            cancelClient();
            if (wp == SIZE_MINIMIZED)
                animationTimer(false);
            else {
                studio.maximized = IsZoomed(hwnd) != FALSE;
                ValidateRect(hwnd, nullptr);
                frame(true);
            }
            return 0;
        case WM_SETCURSOR: {
            if (LOWORD(lp) != HTCLIENT) return DefWindowProcW(hwnd, msg, wp, lp);
            const HWND target = reinterpret_cast<HWND>(wp);
            if (editor && target == editor) {
                setCursor(Cursor::ibeam);
                return TRUE;
            }
            POINT p{};
            if (target != hwnd || !GetCursorPos(&p) || !ScreenToClient(hwnd, &p)) break;
            setCursor(studio.cursorAt(data, dip(p.x), dip(p.y)));
            return TRUE;
        }
        case WM_CONTEXTMENU:
            if (editor && reinterpret_cast<HWND>(wp) == editor) break;
            if (lp != -1 && hitTest(lp) != HTCLIENT) break;
            endEdit(EditEnd::blur);
            contextMenu(lp);
            return 0;
        case WM_LBUTTONDBLCLK:
        case WM_LBUTTONDOWN:
            pointerDown(x, y, msg == WM_LBUTTONDBLCLK);
            return 0;
        case WM_MOUSEMOVE:
            if (captionPress != CaptionButton::none) {
                hoverCaption(capturedButton(x, y) == captionPress ? captionPress : CaptionButton::none);
                return 0;
            }
            if (clientCapture) {
                if (studio.move(data, x, y)) refresh();
            } else {
                TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tracking);
                if (studio.hover(x, y)) refresh();
            }
            // Windows does not send WM_SETCURSOR during mouse capture.
            setCursor(studio.cursorAt(data, x, y));
            return 0;
        case WM_MOUSELEAVE:
            if (!clientCapture && studio.hover(-1, -1)) refresh();
            return 0;
        case WM_LBUTTONUP:
            // SetCapture routes a non-client press back through client messages.
            if (captionPress != CaptionButton::none) {
                releaseCaption(capturedButton(x, y));
            } else if (clientCapture) {
                auto a = studio.up(data, x, y);
                releaseClient();
                act(a);
                refresh();
            }
            return 0;
        case WM_CANCELMODE:
            cancelClient();
            break;
        case WM_CAPTURECHANGED:
            if (captionPress != CaptionButton::none) {
                captionPress = CaptionButton::none;
                hoverCaption(CaptionButton::none);
            }
            if (clientCapture) {
                clientCapture = false;
                studio.cancelPress();
                refresh();
            }
            if (!lp) refresh();
            return 0;
        case WM_MOUSEWHEEL: {
            if (studio.savePrompt) return 0;
            POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(hwnd, &p);
            studio.wheel(data, dip(p.x), dip(p.y), GET_WHEEL_DELTA_WPARAM(wp), wheelLines);
            refresh();
            return 0;
        }
        case WM_CHAR:
            if (!editor && wp >= 32 && wp < 0x10000) {
                Text input;
                if (appendUtf8(input, char32_t(wp)) && studio.type(input)) {
                    refreshAfterInput();
                    return 0;
                }
            }
            if (wp != L'?' || editor) break;
            if (lp & (1L << 30)) return 0;
            keyDown(VK_F1, lp);
            return 0;
        case WM_KEYUP:
            if (wp != VK_APPS) break;
            if (!editor) contextMenu(-1);
            return 0;
        case WM_SYSKEYDOWN:
            if (clientCapture && wp == VK_MENU) return 0;
            break;
        case WM_KEYDOWN:
            keyDown(wp, lp);
            return 0;
        case WM_DROPFILES:
            drop(reinterpret_cast<HDROP>(wp));
            return 0;
        case finished:
            complete();
            return 0;
        case WM_CLOSE:
            request(Action::close);
            return 0;
        case WM_DESTROY:
            rememberWindow();
            animationTimer(false);
            RevokeDragDrop(hwnd);
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
};
HRESULT DropTarget::DragEnter(IDataObject* object, DWORD keys, POINTL pt, DWORD* effect) {
    hasFiles = object->QueryGetData(&format) == S_OK;
    return DragOver(keys, pt, effect);
}
HRESULT DropTarget::DragOver(DWORD, POINTL, DWORD* effect) {
    *effect = hasFiles && !desktop.studio.savePrompt ? (*effect & DROPEFFECT_COPY) : DROPEFFECT_NONE;
    desktop.dragHover(*effect != DROPEFFECT_NONE);
    return S_OK;
}
HRESULT DropTarget::DragLeave() {
    hasFiles = false;
    desktop.dragHover(false);
    return S_OK;
}
HRESULT DropTarget::Drop(IDataObject* object, DWORD, POINTL, DWORD* effect) {
    const bool accept = hasFiles && !desktop.studio.savePrompt && (*effect & DROPEFFECT_COPY);
    DragLeave();
    *effect = DROPEFFECT_NONE;
    STGMEDIUM medium{};
    if (accept && SUCCEEDED(object->GetData(&format, &medium))) {
        if (medium.tymed == TYMED_HGLOBAL && medium.hGlobal) {
            desktop.loadDrop(static_cast<HDROP>(medium.hGlobal));
            *effect = DROPEFFECT_COPY;
        }
        ReleaseStgMedium(&medium);
    }
    return S_OK;
}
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
    if (FAILED(OleInitialize(nullptr))) {
        error = "Could not initialize the Windows desktop";
        return 1;
    }
    struct Apartment {
        ~Apartment() { OleUninitialize(); }
    } apartment;
    auto exe = updateExePath();
    if (!portable && handoffStudio(exe, initial)) return 0;
    cleanupUpdate(exe);
    Desktop d;
    d.exePath = std::move(exe);
    d.portable = portable;
    if (!portable) {
        const auto local = environmentPath(L"LOCALAPPDATA");
        if (!local.empty()) {
            d.themeFile = local + "/ParamEx/theme.txt";
            d.studio.dark = loadDarkTheme(d.themeFile);
            d.recentFile = local + "/ParamEx/recent.json";
            d.studio.recentSessions = loadRecentSessions(d.recentFile);
            if (environmentPath(L"PARAMEX_TEST_MODE") != "1") d.placementFile = local + "/ParamEx/window.json";
        }
    }
    auto module = GetModuleHandleW(nullptr);
    WNDCLASSW wc{};
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = procedure;
    wc.hInstance = module;
    wc.hCursor = nullptr; // The window owns its client cursor, including during capture.
    wc.hIcon = LoadIconW(module, MAKEINTRESOURCEW(101));
    wc.lpszClassName = L"ParamEx.Studio";
    if (!RegisterClassW(&wc)) {
        error = "Could not register window";
        return 1;
    }
    const auto saved = loadPlacement(d.placementFile);
    POINT cursor{};
    if (!saved) GetCursorPos(&cursor);
    const auto target = saved ? MonitorFromRect(&saved->normal, MONITOR_DEFAULTTONEAREST)
                              : MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (!GetMonitorInfoW(target, &monitor) || !(d.dpi = monitorDpi(monitor.rcWork))) {
        error = "Could not determine the monitor work area and DPI";
        return 1;
    }
    const auto placement = placeWindow(monitor.rcWork, d.dpi, d.windowSize(1024, 680), saved);
    const auto& r = placement.normal;
    // Native EDIT children need a redirected GDI surface above the composition visual.
    HWND w = CreateWindowExW(0, wc.lpszClassName, L"ParamEx", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, r.left, r.top,
                             r.right - r.left, r.bottom - r.top, nullptr, nullptr, module, &d);
    if (!w) {
        error = "Could not open ParamEx";
        return 1;
    }
    ShowWindow(w, placement.maximized ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL);
    UpdateWindow(w);
    SetTimer(w, updateTimer, 2500, nullptr);
    if (!initial.empty()) d.load(std::move(initial));
    MSG m{};
    for (;;) {
        if (!PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            HANDLE timer = d.animRunning ? d.frameTimer.get() : nullptr;
            const auto result =
                MsgWaitForMultipleObjectsEx(timer ? 1 : 0, &timer, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            if (result == WAIT_FAILED) {
                error = "Could not wait for window messages";
                return 1;
            }
            if (timer && result == WAIT_OBJECT_0) InvalidateRect(w, nullptr, FALSE);
            continue;
        }
        if (m.message == WM_QUIT) break;
        if (d.editor && m.hwnd == d.editor && m.message == WM_KEYDOWN) {
            if (m.wParam == VK_RETURN || m.wParam == VK_ESCAPE || m.wParam == VK_TAB) {
                d.endEdit(m.wParam == VK_ESCAPE ? EditEnd::cancel : EditEnd::commit);
                continue;
            }
            if (m.wParam == VK_F1 || ((m.wParam == 'F' || m.wParam == 'K' || m.wParam == '1' || m.wParam == '2') &&
                                      GetKeyState(VK_CONTROL) < 0)) {
                d.endEdit(EditEnd::blur);
                d.keyDown(m.wParam, m.lParam);
                continue;
            }
        }
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    return int(m.wParam);
}
} // namespace px
