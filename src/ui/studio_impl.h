#pragma once
#include "studio.h"
#include "workspace.h"
#include "platform/paint.h"
#include "platform/dwrite_measurer.h"
#include <algorithm>
#include <cmath>
#include <optional>
#include <ranges>

namespace px {
namespace ui {
using R = StudioRect;
inline R centeredLine(R box, const MeasuredText& line) {
    box.y += (box.h - line.height) / 2;
    box.h = line.height;
    return box;
}
// Studio geometry and hit targets use client DIPs. Only the desktop and render backend scale to pixels.
struct BoxOffset {
    short x, y, w, h;
};
R itemRect(const R&, BoxOffset, bool right = false);
R insetRect(const R&, BoxOffset margins);
using Str = std::string_view;
using Color = uint32_t;
inline Color fade(Color color, float opacity) {
    if (opacity >= 1) return color;
    const unsigned alpha = color >> 24 ? color >> 24 : 255;
    return (color & 0xffffff) | (std::max(1u, unsigned(alpha * opacity)) << 24);
}
struct Tokens {
    static constexpr float caption = 11, small = 11, body = 12, title = 13, brand = 14;
    static constexpr float pill = 4, control = 6, card = 6;
    static constexpr float commandH = 44, railW = 244, collapsedRailW = 52, inspectorW = 268;
    static constexpr float captionButtonW = 46, captionW = 3 * captionButtonW;
    static constexpr float inspectorPad = 14, splitHalf = 5;
    static constexpr float minTableWidth = 512, minSearchWidth = railW + minTableWidth;
    static constexpr float recentHeaderH = 32, recentRowH = 40, recentFooterH = 44;
    static constexpr float pad = 12, gap = 4, controlH = 28, rowH = 32, headerH = 34;
};
enum Ink : uint8_t {
    bg,
    railBg,
    surface,
    raised,
    edge,
    grid,
    primary,
    muted,
    gray,
    accent,
    shade,
    selectedFill,
    cyan,
    okInk,
    okFill,
    warnInk,
    warnFill,
    errorInk,
    errorFill,
    infoInk,
    infoFill,
    seriesOne,
    rose,
    violet,
    actionInk,
    selection,
    brandBg,
    white,
    accentBg,
    reticle,
    scrim,
    dropWash,
    shadow,
    welcomeBg,
    inkCount,
    actionFill = accent,
    actionHover = shade,
    checkInk = actionInk,
    red = errorInk,
    green = okInk,
    divider = edge,
    mat = raised
};
inline constexpr Ink seriesInk[]{seriesOne, cyan, green, rose, violet, warnInk};
enum class Plot { threshold, log, length, contact, output, input, linear };
enum class Act {
    none,
    toggleRail,
    toggleInspector,
    toggleTable,
    search,
    clearSearch,
    filter,
    compare,
    check,
    legend,
    resetAll,
    theme,
    zoom,
    open,
    loadFiles,
    loadFolder,
    openRecent,
    removeRecent,
    save,
    workspace,
    ivView,
    guide,
    guideTab,
    copy,
    exclude,
    checkUpdate,
    restartUpdate,
    exports,
    sweep,
    device,
    member,
    row,
    group,
    fold,
    branch,
    nextPair,
    gate,
    gatePrevious,
    gateNext,
    gateStep,
    reset,
    resetLengths,
    edit,
    apply,
    applyLotCi,
    regime,
    source,
    addLayer,
    removeLayer,
    choice,
    confirm,
    remove,
    bound,
    count
};
enum class Field { none, width, length, ci, layerLabel, epsilon, thickness, lower, upper, gateValue, fallback };
struct RegimeOption {
    Str title;
    Regime value;
};
inline constexpr RegimeOption regimeOptions[]{{"Auto", Regime::auto_}, {"Lin", Regime::lin}, {"Sat", Regime::sat}};
enum class Chevron { none, right, down };
struct ButtonStyle {
    float size = Tokens::body;
    Chevron chevron = Chevron::none;
    bool active = false, expanded = false;
};
enum class Mark {
    elevation,
    fill,
    mobilityBar,
    stroke,
    highlight,
    focus,
    line,
    dot,
    text,
    verticalText,
    clip,
    endClip,
    window,
    trace,
    fit,
    fitDot,
    pin,
    fitText,
    boundText,
    equation,
    pane,
    compare,
    search,
    caret,
    tft,
    theme,
    zoom,
    folder,
    document,
    downChevron,
    leftChevron,
    rightChevron,
    close
};
struct Item {
    Mark mark;
    R r;
    Color color;
    float size;
    int flags;
    Text text;
    bool live = false, inspectorBound = false, interactive = false;
    Str metric; // Static metric key for retained numeric readouts during a fit drag.
};
enum class Feedback { none, button, segment, command, input, disclosure, removeLayer };
struct Target {
    R r;
    Act act;
    size_t index;
    size_t series = 0;
    float valueInset = 0; // Parameter cells remain clickable across their full width.
    float suffix = 0;
    // A retained control owns its mark range until the next layout.
    Feedback feedback = Feedback::none;
    size_t first = 0, end = 0;
    ButtonStyle style{};
    R editorRect() const;
};
struct Band {
    R frame, chip;
    double left, right, lo, hi;
    Text metric, branch;
    double slope = missing, intercept = missing, yLo = 0, yHi = 1, scale = 1;
    double value = missing;
    bool absX = false, shaded = false;
    Vector<double> samples;
    float screenX(double rawX) const;
    void pan(double startLeft, double startRight, double fraction);
};
struct Trace {
    Vector<Point> points;
    bool dots = false, dashed = false;
};
struct PlotArea {
    R frame;
    Plot kind;
    size_t trace, curve;
    R manualWindow;
    Act resetAct = Act::none;
    size_t resetIndex = 0;
    bool hasSample = false;
};
struct DeviceRow {
    size_t first, end;
};
struct TreeRow {
    Act act;
    size_t row;
    size_t output = Str::npos;
};
struct Range {
    double lo = missing, hi = missing;
    void add(double v);
    void finish();
    double f(double v) const { return (v - lo) / (hi - lo); }
};
Text fmt(double v, int precision = 4, bool zeros = false, int* exponent = nullptr);
Text quality(double);
Text superscript(int);
Text branchName(Str, int precision = 4);
Text pairName(size_t branchIndex);
Text boundValue(double);
Text middle(DirectWriteMeasurer&, Str, float width, float size, bool bold);
Text diagnosticText(Str);
Str metricName(Str key);
Str metricUnit(Str key);
struct DisplayUnit {
    Str label;
    double scale = 1;
};
DisplayUnit displayUnit(Str key);
const Metric* findMetric(const Result& r, Str key, Str branch);
// A key can occur on multiple branches. Keep every match in acquisition order.
inline auto curvesFor(const Result& result, Str key) {
    return result.analysis.curves | std::views::filter([key](const Curve& c) { return c.key == key; });
}
bool sameDevice(const Result& a, const Result& b);
bool canCompare(const Result& active, const Result& candidate);
enum class State { ok, warn, error, geometry, manual, excluded };
State status(const Result&, Str branch = {});
} // namespace ui
struct Studio::Impl {
    using R = StudioRect;
    using Str = std::string_view;
    Studio& s;
    explicit Impl(Studio& studio) : s(studio) {}
    float width = 1280, height = 800;
    bool dirty = true, exporting = false;
    int railScroll = 0, tableScroll = 0;
    size_t gate = 0, branchIndex = 0;
    bool railClosed = false, inspectorClosed = false, tableClosed = false, searching = false, comparing = false;
    size_t filter = 0;
    Text query;
    bool compareEnabled = false;
    Vector<size_t> compared;
    // Borrows Workspace rows in display order. Rebuild before drawing after any structural change.
    Vector<const Result*> overlay;
    void elevate(R, float radius, Elevation level = Elevation::control);
    void sidePanel(R, bool overlayPanel);
    void floating(R, float radius = 10, Elevation level = Elevation::panel);
    bool compactInspector = false, overlayOpen = false;
    bool overInspector(float x, float y) const { return compactInspector && s.layout.inspector.contains(x, y); }
    bool stackOpen = false, both = false, sweep = false;
    bool inspectorBound = false;
    float inspectorScroll = 0, inspectorMax = 0, inspectorPage = 0;
    void scrollInspector(float distance);
    bool edits(const ui::Target&) const;
    size_t boundIndex = 0, editLayer = 0, inheritedRows = 0;
    float pointerX = -1, pointerY = -1;
    struct Press {
        ui::Act act;
        size_t index;
        bool onRelease() const {
            return act == ui::Act::loadFolder || act == ui::Act::loadFiles || act == ui::Act::openRecent;
        }
    };
    std::optional<Press> press;
    R guideBox{}, promptBox{};
    struct Tween {
        float value = 0, from = 0, to = 0;
        double startMs = 0;
    };
    struct Pill {
        Tween offset{-1}, width{-1};
    } workspacePill, viewPill, branchPill, filterPill, sweepPill, guidePill, regimePill;
    double frameMs = 0;
    bool moving = false;
    Tween guideSlide, railFold, inspectorFold{-1}, tableFold, stackReveal, popover, modal, focus;
    struct Interaction {
        ui::Act act;
        size_t index;
        Tween hover, press;
        uint64_t seen;
    };
    Vector<Interaction> interactions;
    bool tintOnly = false;
    uint64_t feedbackFrame = 0;
    void control(ui::Target, size_t first, ui::ButtonStyle, ui::Feedback = ui::Feedback::button);
    void tint(const ui::Target&);
    float feedback(R, ui::Act, size_t index = 0, bool active = false);
    ui::Color hoverFill(float amount) const;
    void themeButton(R, ui::Ink background);
    void hoverBox(R, ui::Act, size_t index = 0);
    Vector<Tween> handleHeat;
    std::optional<size_t> keyboardFocus;
    ui::Target focusTarget{};
    bool navigable(const ui::Target&) const;
    void drawFocus();
    Tween themeBlend{-1}, selectionPill{-1}, stageReveal{-1}, guideOffset, guideFade{-1};
    int selectionScroll = 0;
    size_t previousPage = 0;
    float previousOffset = 0;
    float animate(Tween&, float target, float durationMs);
    void fadeItems(size_t first, float opacity);
    void beginSegments(Pill&, float origin);
    Pill* track = nullptr;
    size_t pillItem = 0;
    int wheelRemainder = 0;
    int* wheelTarget = nullptr;
    int nearestHandle(float x, float y, bool& high) const;
    struct FitHit {
        int index = -1;
        bool upper = false, whole = false;
    };
    FitHit fitAt(float x, float y) const;
    bool accepts(ui::Act, float x, float y) const;
    R exposed(R, ui::Act) const;
    bool hovered(R, ui::Act) const;
    const ui::Target* targetAt(float x, float y) const;
    float guideScroll = 0, guideScrollMax = 0;
    ui::Act menu = ui::Act::none;
    ui::Field field = ui::Field::none;
    int dragging = -1;
    static constexpr float splitOrigin = 120;
    static constexpr float defaultSplit = .70f;
    float split = defaultSplit, splitOffset = 0;
    bool splitting = false;
    int zoom = -1;
    float dragStartX = 0;
    double dragStartLeft = missing, dragStartRight = missing;
    bool upper = false, wholeRange = false, dragMoved = false;
    bool manipulating() const { return dragging >= 0 || splitting; }
    Override draft;
    Metric preview;
    Text previewLabel;
    Metric previewDerived;
    double currentValue(const Metric* metric, bool activeRow) const;
    size_t lastSelected = Str::npos;
    size_t lastFetRow = Str::npos, lastTlmRow = Str::npos;
    int lastTableRow = -1;
    Vector<double> mobilities;
    double otherPeak = 0;
    Vector<size_t> folded;
    // Build replaces the retained command stream and matching hit targets together.
    // Trace and band indices survive replay, never a rebuild. The readout appends
    // a transient tail which paint discards before the next pointer event.
    Vector<ui::Item> items;
    Vector<ui::Target> targets;
    Vector<R> rowHover;
    Vector<ui::Trace> traces;
    Vector<ui::PlotArea> plots;
    Vector<ui::Band> bands;
    size_t traceCount = 0, bandCount = 0;
    size_t inspectorStart = 0;
    bool clippingRail = false, clippingInspector = false;
    Vector<ui::DeviceRow> fets, tlmGroups;
    std::span<const ui::DeviceRow> devices;
    bool showSwitcher() const { return !fets.empty() && !tlmGroups.empty(); }
    bool transferActive(const Workspace& w) const {
        return !s.tlm && s.selected < w.results.size() && w.results[s.selected].family == "Transfer";
    }
    Vector<ui::TreeRow> tree;
    Vector<Str> branches;
    // Both rows follow Ink order. A zero high byte means opaque RGB in Painter.
    static const ui::Color themeColors[2][ui::inkCount];
    ui::Color blended[ui::inkCount];
    void updatePalette();
    const ui::Color* colors = themeColors[0];
    DirectWriteMeasurer measure;
    Vector<R> headerControls;
    R picker{}, menuBox{};
    struct {
        size_t first = 0, highlight = 0, page = 0;
        int remainder = 0;
        float span = 164;
    } gateList;
    void selectGate(size_t index);
    void gatePicker(R);
    void gateMenu();
    void gateKey(unsigned vk);
    void gateWheel(int delta);
    struct NoticeScroll {
        R box{};
        int offset = 0, max = 0;
    } railNotice;
    R notice(R area, Str text, ui::Ink fill, ui::Ink ink, NoticeScroll* scroll = nullptr);
    size_t activeDevice = 0;
    int railCapacity = 0, tableCapacity = 0;
    void geometry(const Workspace&);
    void build(Workspace&);
    void lists(Workspace&);
    void rail(Workspace&);
    void header(Workspace&);
    void modeControls(Workspace&, float x, float available);
    void drawCaption(Painter&) const;
    void welcome();
    void recentRail();
    void welcomeTools();
    void dropOverlay();
    void selectGuidePage(size_t page);
    void guide();
    void guideBody(R body, size_t page, bool outgoing);
    void savePrompt();
    void drawEquation(Painter&, const ui::Item&);
    R guideClose() const { return ui::itemRect(guideBox, {28, 14, 28, 28}, true); }
    void selectDevice(Workspace&, size_t);
    void selectTarget(Workspace&, ui::Act, size_t row, size_t series);
    void enterTab(bool toTlm, size_t row);
    void setTab(Workspace&, bool toTlm);
    StudioAction dataAction(Workspace&, const ui::Target&);
    bool commitData(Workspace&, Str, Text&);
    void inspector(Workspace&);
    R inspectorInput(ui::Target, Str unit, bool enabled);
    float inspectorBody(Workspace&, R);
    float inspectorFits(Workspace&, float y, bool transfer);
    void drawer(const Workspace&);
    bool canReadout(float x, float y) const;
    const ui::PlotArea* samplePlotAt(float x, float y) const;
    void readout(const Result&);
    void stage(Workspace&);
    void instrumentStrip(const Result&, ui::R);
    void inspect(const Result&, R);
    void chart(const Result&, R, ui::Plot kind, Str branch, float widestChip = 0);
    void dropdown();
    Text svg(Text& error) const;
    size_t fitPath(int index, Point (&path)[3]) const;
    void drawTheme(Painter&, const ui::Item&);
    void drawFitWindow(Painter&, const ui::Item&);
    void drawFit(Painter&, const ui::Item&);
    uint64_t revision = 0;
    enum class Layer { all, background, live };
    void present(Painter&, Layer = Layer::all);
    std::optional<Point> thresholdIntercept(int bandIndex) const;
    void select(size_t row);
    void scrollSelection();
    void touch() { dirty = true; }
    void change();
    ui::Item& add(ui::Mark, R, ui::Color = 0, float size = 0, int flags = 0);
    void add(ui::Mark mark, R r, ui::Color c, float size, int flags, Str value) {
        add(mark, r, c, size, flags).text = value;
    }
    void plate(R, ui::Ink fill, ui::Ink outline, float radius);
    void box(R, ui::Ink, float radius = 0);
    void border(R, ui::Ink, float radius = 0);
    void line(float x, float y, float ex, float ey, ui::Ink, float thickness = 1);
    struct LabelStyle {
        float size;
        ui::Ink color;
        bool bold;
        uint8_t alignment;
        std::optional<ui::Color> overrideColor;
        LabelStyle(float sizeDip, ui::Ink ink = ui::primary, bool strong = false, int align = 0,
                   std::optional<ui::Color> tint = {})
            : size(sizeDip), color(ink), bold(strong), alignment(static_cast<uint8_t>(align)),
              overrideColor(tint) {}
    };
    void label(R, Str, LabelStyle);
    float centerText(R, Str, LabelStyle); // Returns the baseline for adjacent text.
    void baselineText(R, float baselineY, Str, LabelStyle);
    void hit(R, ui::Act, size_t index = 0);
    float badge(R, ui::State, Str title = {}, bool right = false);
    void button(R, Str, ui::Act, ui::ButtonStyle = {}, size_t index = 0);
    void compactButton(R r, Str title, ui::Act act, size_t index = 0, ui::Chevron chevron = ui::Chevron::none,
                       bool expanded = false) {
        button(r, title, act, {ui::Tokens::small, chevron, false, expanded}, index);
    }
    void segment(R, Str, ui::Act, size_t index, bool active, short inset = 0);
    void setField(ui::Field, R, Text value);
    StudioAction activate(Workspace&, const ui::Target&);
};
} // namespace px
