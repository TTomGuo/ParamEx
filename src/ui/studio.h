#pragma once
#include <memory>
#include <optional>
#include "workspace.h"
#include <string_view>

namespace px {
class Painter;
class DirectWriteMeasurer;
enum class StudioAction {
    none,
    copy,
    png,
    svg,
    session,
    tsv,
    loadFiles,
    loadFolder,
    openRecent,
    removeRecent,
    save,
    saveAs,
    bundle,
    xlsx,
    csv,
    edit,
    clear,
    close,
    checkUpdate,
    restartUpdate,
    confirmSave,
    confirmDiscard,
    confirmCancel
};
enum class Cursor { arrow, ibeam, sizeWE, sizeNS, hand, cross, sizeAll };
enum class CaptionButton { none, minimize, maximize, close };
enum class UpdateView { idle, checking, current, failed, notWritable };

struct StudioRect {
    float x = 0, y = 0, w = 0, h = 0;
    bool contains(float px, float py) const;
};
struct ContextTarget {
    size_t row;
    RemovalScope scope;
    Text label, path;
};
struct StudioLayout {
    StudioRect bar, rail, stage, inspector, drawer, split;
};
struct Studio {
    Studio();
    ~Studio();
    DirectWriteMeasurer& measurer();
    bool dark = false;
    bool windowActive = true, maximized = false;
    CaptionButton captionHover = CaptionButton::none;
    CaptionButton captionAt(float x, float y) const;
    bool isCaptionDrag(Workspace&, float x, float y);
    bool tlm = false, outputView = false, guideOpen = false, readOnly = false;
    bool savePrompt = false, dragHover = false, copied = false;
    size_t selected = 0, guideTab = 0;
    Text message, sessionName, openRecentPath;
    Vector<Text> recentSessions;
    UpdateView updateState = UpdateView::idle;
    Text updateVersion; // Installed version awaiting restart, without a leading v.
    StudioRect editRect;
    Text editValue;
    struct EditorColors {
        uint32_t background, foreground, border;
    };
    EditorColors editorColors(bool inspector = false) const;
    bool animationsEnabled = false;
    void advanceAnimations(double nowMs);
    bool animating() const;
    Cursor cursorAt(Workspace&, float x, float y);
    bool overSplit(float x, float y) const;
    void openGuide();
    void remove(Workspace&, size_t row, RemovalScope);
    StudioLayout layout;
    void resize(float width, float height);
    void resetWorkspace(Workspace&);
    void invalidate(); // Call after replacing the workspace or changing public presentation state.
    void paint(Painter&, Workspace&);
    bool searchFocused() const;
    bool caretVisible = true;
    void resetCaret() { caretVisible = true; }
    void toggleCaret() { caretVisible = !caretVisible; }
    bool type(std::string_view text);
    bool exportView(Workspace&, StudioAction, const Text& path, Text& error);
    bool hover(float x, float y);
    // Selects a pointer hit; two negative coordinates target the current selection without changing it.
    std::optional<ContextTarget> contextAt(Workspace&, float x, float y);
    Text resultsTsv(Workspace&);
    StudioAction down(Workspace&, float x, float y, bool doubleClick = false);
    bool move(Workspace&, float x, float y); // True when a new preview needs painting.
    StudioAction up(Workspace&, float x, float y);
    StudioAction key(Workspace&, unsigned vk, bool ctrl, bool shift = false);
    // Raw wheel delta (120 per detent). A line count of ~0u scrolls one page.
    void wheel(Workspace&, float x, float y, int delta, unsigned lines = 3);
    bool hasPress() const;
    void cancelPress();
    bool dismissMenu();
    void dismissTransient(); // Close menus and editors and cancel drags, without closing the guide.
    void cancel();
    StudioRect handle(std::string_view metric, bool upper) const;
    bool commit(Workspace&, std::string_view value, Text& error);
    struct Impl;

private:
    friend struct StudioTestAccess;
    std::unique_ptr<Impl> impl;
};
} // namespace px
