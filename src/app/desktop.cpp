#include "entry.h"
#include "core/utf.h"
#include "platform/dialogs.h"
#include "platform/files.h"
#include "platform/surface.h"
#include "ui/studio.h"
#include "ui/workspace.h"
#include "platform/updater.h"
#include "platform/win32.h"
#include <windows.h>
#include <ole2.h>
#include <wrl/implements.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace px {
namespace {
constexpr UINT finished = WM_APP + 1;
constexpr UINT updateFinished = WM_APP + 2;
constexpr UINT_PTR updateTimer = 1, copyTimer = 2;
using Action = StudioAction;
enum class EditEnd { cancel, commit, blur };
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
struct DropTarget final : Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IDropTarget> {
    explicit DropTarget(Desktop& owner) : desktop(owner) {}
    Desktop& desktop;
    FORMATETC format{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    bool hasFiles = false;
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject*, DWORD, POINTL, DWORD*) override;
    HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL, DWORD*) override;
    HRESULT STDMETHODCALLTYPE DragLeave() override;
    HRESULT STDMETHODCALLTYPE Drop(IDataObject*, DWORD, POINTL, DWORD*) override;
};
struct Desktop {
    HWND hwnd = nullptr, editor = nullptr;
    HFONT font = nullptr;
    int editorHeight = 0;
    unsigned dpi = 96;
    int wheelRemainder = 0;
    bool titleDirty = false, pressed = false, portable = false;
    Studio studio;
    Surface surface{studio.measurer()};
    Workspace data;
    Action pendingAction = Action::none;
    Workspace pendingNext;
    std::unique_ptr<Job> job;
    Text exePath, recentFile;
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
    void refresh() {
        if (titleDirty != data.dirty()) sessionTitle();
        InvalidateRect(hwnd, nullptr, FALSE);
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
        if (titleDirty) studio.sessionName = studio.sessionName.empty() ? "Unsaved *" : "* " + studio.sessionName;
        Text error;
        auto title = wideText(studio.sessionName.empty() ? "ParamEx" : studio.sessionName + " · ParamEx", error);
        if (error.empty()) SetWindowTextW(hwnd, title.data());
        studio.invalidate();
    }
    void placeEditor() {
        auto r = studio.editRect;
        const int left = px(r.x + 3), top = px(r.y), height = px(r.y + r.h) - top;
        const int textHeight = std::min(height, editorHeight);
        SetWindowPos(editor, HWND_TOP, left, top + (height - textHeight) / 2,
                     px(r.x + r.w - 3) - left, textHeight, SWP_NOACTIVATE);
    }
    void setEditorFont() {
        auto next = CreateFontW(-px(12), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        if (next) {
            SendMessageW(editor, WM_SETFONT, reinterpret_cast<WPARAM>(next), TRUE);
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
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_RIGHT, 0, 0, 0, 0, hwnd,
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
    void endEdit(EditEnd how) {
        if (!editor) return;
        if (how != EditEnd::cancel) {
            Vector<wchar_t> value(size_t(GetWindowTextLengthW(editor)) + 1);
            const auto used = GetWindowTextW(editor, value.data(), int(value.size()));
            Text error;
            auto text = utf8(std::u16string(value.begin(), value.begin() + used), error);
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
        if (action == Action::loadFiles) recordRecentSession(recentFile, studio.recentSessions, next.loadedSession);
        show(std::move(next), action == Action::loadFiles ? "Session opened" : "");
    }
    // Replacement reaches this gate only after the load has completed and validated.
    void request(Action action, Workspace next = {}) {
        if (studio.savePrompt || !IsWindowEnabled(hwnd)) return;
        if (job) { report("Wait for the current operation, then try again"); return; }
        endEdit(EditEnd::blur);
        const bool restartWouldChangeSession = action == Action::restartUpdate &&
            (!data.loadedSession.empty() || !data.session.cohorts.empty()) && !data.matchesSavedSession(data.loadedSession);
        if (data.dirty() || restartWouldChangeSession) {
            EndMenu();
            pressed = false;
            if (GetCapture() == hwnd) ReleaseCapture();
            wheelRemainder = 0;
            studio.dismissTransient();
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
            auto paths = data.loadedSession.empty() ? pickPaths(hwnd, Picker::session, error) : Vector<Text>{data.loadedSession};
            if (paths.empty() || !error.empty()) { report(error.empty() ? "Session unchanged" : error); return; }
            // Saving over the document being opened supersedes that pre-save snapshot.
            if (action == Action::loadFiles && samePath(paths.front(), next.loadedSession, error)) action = Action::none;
            if (!error.empty()) { report(std::move(error)); return; }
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
            else report(std::move(done->error));
        } else if (done->action == Action::loadFiles) {
            if (containsSession(done->paths)) request(Action::loadFiles, std::move(done->next));
            else show(std::move(done->next), std::move(done->importOutcome));
        } else {
            if (done->action == Action::save) {
                data.markSaved(done->paths.front(), std::move(done->savedFingerprint));
                recordRecentSession(recentFile, studio.recentSessions, data.loadedSession);
                sessionTitle();
            }
            if (done->afterSave != Action::none) apply(done->afterSave, std::move(done->next));
            else report("Saved " + fileName(done->paths.front()));
        }
        resumeLoads();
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
        if (a == Action::checkUpdate) { startUpdate(); return; }
        if (a == Action::clear) { request(a); return; }
        if (a == Action::removeRecent) {
            removeRecentSession(recentFile, studio.recentSessions, studio.openRecentPath);
            studio.invalidate();
            return;
        }
        if (job) {
            report("An operation is in progress");
            return;
        }
        if (a == Action::copy) {
            Text error;
            const auto text = wideText(studio.resultsTsv(data), error);
            studio.copied = error.empty() && text.size() > 1 && copyText(hwnd, text);
            if (studio.copied) SetTimer(hwnd, copyTimer, 1600, nullptr);
            else report("Could not copy results");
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
            if ((!exists(path, error) || isDirectory(path, error)) && error.empty()) {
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
    void contextMenu(LPARAM lp) {
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (lp != -1) ScreenToClient(hwnd, &p);
        studio.hover(-1, -1);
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
        for (size_t i = 0; (i = target->label.find('&', i)) != Text::npos; i += 2)
            target->label.insert(i, 1, '&');
        auto label = wideText(target->label, error);
        auto path = widePath(target->path, error);
        std::ranges::replace(path, L'/', L'\\');
        if (!error.empty()) { report(std::move(error)); return; }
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
                AppendMenuW(menu, MF_STRING, toggleExcluded, data.results[target->row].excluded ?
                            L"Include in Overall" : L"Exclude from Overall");
            AppendMenuW(menu, MF_STRING, remove, L"Remove from session");
        }
        const auto choice = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, p.x, p.y, hwnd, nullptr);
        DestroyMenu(menu);
        if (studio.savePrompt) return;
        if (choice == reveal) {
            auto item = ILCreateFromPathW(path.data());
            const bool shown = item && SUCCEEDED(SHOpenFolderAndSelectItems(item, 0, nullptr, 0));
            ILFree(item);
            if (!shown) report("Could not show file in Explorer");
        } else if (choice == copy) {
            report(copyText(hwnd, path) ? "Copied file path" : "Could not copy file path");
        } else if (choice == toggleExcluded) {
            if (!data.setExcluded(target->row, !data.results[target->row].excluded, error)) report(std::move(error));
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
        pressed = !studio.savePrompt;
        if (pressed) SetCapture(hwnd);
        const auto a = studio.down(data, x, y, doubleClick);
        if (a != Action::none) {
            if (pressed) {
                pressed = false;
                ReleaseCapture();
            }
            act(a);
        }
        refresh();
    }
    void keyDown(WPARAM wp, LPARAM lp) {
        if (!studio.savePrompt) {
            if (wp == VK_APPS) return;
            if (wp == VK_F10 && GetKeyState(VK_SHIFT) < 0) {
                if (!editor) contextMenu(-1);
                return;
            }
            if (wp == VK_ESCAPE) {
                pressed = false;
                studio.key(data, VK_ESCAPE, false);
                if (GetCapture() == hwnd) ReleaseCapture();
                refresh();
                return;
            }
        }
        // Bit 30 marks auto-repeat. Toggle shortcuts fire once per press.
        if ((wp == 'X' || wp == 'T' || wp == 'Z') && (lp & (1L << 30))) return;
        act(studio.key(data, unsigned(wp), GetKeyState(VK_CONTROL) < 0, GetKeyState(VK_SHIFT) < 0));
        refresh();
    }
    LRESULT message(UINT msg, WPARAM wp, LPARAM lp) {
        const float x = dip(GET_X_LPARAM(lp)), y = dip(GET_Y_LPARAM(lp));
        switch (msg) {
        case WM_CREATE: {
            dpi = GetDpiForWindow(hwnd);
            auto target = Microsoft::WRL::Make<DropTarget>(*this);
            return target && SUCCEEDED(RegisterDragDrop(hwnd, target.Get())) ? 0 : -1;
        }
        case WM_TIMER:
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
            const auto colorRef = [](uint32_t rgb) { return RGB(rgb >> 16, rgb >> 8, rgb); };
            const auto colors = studio.editorColors();
            const auto background = colorRef(colors.background);
            SetTextColor(dc, colorRef(colors.foreground));
            SetBkColor(dc, background);
            SetDCBrushColor(dc, background);
            return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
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
        case WM_DPICHANGED:
            changeDpi(HIWORD(wp), *reinterpret_cast<const RECT*>(lp));
            return 0;
        case WM_SIZE:
            if (wp != SIZE_MINIMIZED) {
                ValidateRect(hwnd, nullptr);
                frame(true);
            }
            return 0;
        case WM_SETCURSOR: {
            POINT p{};
            if (LOWORD(lp) == HTCLIENT && GetCursorPos(&p) && ScreenToClient(hwnd, &p) &&
                studio.overSplit(dip(p.x), dip(p.y))) {
                SetCursor(LoadCursorW(nullptr, IDC_SIZENS));
                return TRUE;
            }
            break;
        }
        case WM_CONTEXTMENU:
            if (editor && reinterpret_cast<HWND>(wp) == editor) break;
            endEdit(EditEnd::blur);
            contextMenu(lp);
            return 0;
        case WM_LBUTTONDBLCLK:
        case WM_LBUTTONDOWN:
            pointerDown(x, y, msg == WM_LBUTTONDBLCLK);
            return 0;
        case WM_MOUSEMOVE:
            if (pressed) {
                if (studio.move(data, x, y)) refresh();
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
            if (studio.savePrompt) return 0;
            POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(hwnd, &p);
            wheelRemainder += GET_WHEEL_DELTA_WPARAM(wp);
            studio.wheel(data, dip(p.x), dip(p.y), wheelRemainder / WHEEL_DELTA);
            wheelRemainder %= WHEEL_DELTA;
            refresh();
            return 0;
        }
        case WM_CHAR:
            if (wp != L'?' || editor) break;
            studio.openGuide();
            refresh();
            return 0;
        case WM_KEYUP:
            if (wp != VK_APPS) break;
            if (!editor) contextMenu(-1);
            return 0;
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
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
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
            d.recentFile = local + "/ParamEx/recent.json";
            d.studio.recentSessions = loadRecentSessions(d.recentFile);
        }
    }
    auto module = GetModuleHandleW(nullptr);
    WNDCLASSW wc{};
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = procedure;
    wc.hInstance = module;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(module, MAKEINTRESOURCEW(101));
    wc.lpszClassName = L"ParamEx.Studio";
    if (!RegisterClassW(&wc)) {
        error = "Could not register window";
        return 1;
    }
    const UINT dpi = GetDpiForSystem();
    RECT r{0, 0, MulDiv(1280, dpi, 96), MulDiv(820, dpi, 96)}, area{};
    AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
    // Native EDIT children need a redirected GDI surface above the composition visual.
    HWND w = CreateWindowExW(0, wc.lpszClassName, L"ParamEx",
                             WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                             (std::min)(r.right - r.left, area.right - area.left),
                             (std::min)(r.bottom - r.top, area.bottom - area.top), nullptr, nullptr, module, &d);
    if (!w) {
        error = "Could not open ParamEx";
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
            d.endEdit(m.wParam == VK_ESCAPE ? EditEnd::cancel : EditEnd::commit);
            continue;
        }
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    if (status < 0) {
        error = "Could not read window messages";
        return 1;
    }
    return int(m.wParam);
}
} // namespace px
