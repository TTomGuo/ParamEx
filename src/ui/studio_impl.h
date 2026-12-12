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
struct BoxOffset {
    short x, y, w, h;
};
R itemRect(const R&, BoxOffset, bool right = false);
R insetRect(const R&, BoxOffset margins);
using Str = std::string_view;
using Color = uint32_t;
struct Tokens {
    static constexpr float caption = 10, small = 11, body = 12, title = 13, brand = 14;
    static constexpr float pill = 4, control = 6, card = 6;
    static constexpr float pad = 12, gap = 4, controlH = 28, rowH = 32, headerH = 34;
};
enum Ink : uint8_t {
    bg,
    raised,
    edge,
    grid,
    primary,
    muted,
    accent,
    accentBg,
    red,
    violet,
    surface,
    white,
    deep,
    shade,
    gray,
    green,
    mat,
    selectedFill,
    okFill,
    okInk,
    warnFill,
    warnInk,
    errorFill,
    errorInk,
    divider,
    railBg,
    reticle,
    railPanel,
    railEdge,
    actionFill,
    actionHover,
    scrim,
    dropWash,
    shadow,
    inkCount
};
enum class Plot { threshold, log, length, contact, output, input, linear };
enum class Act {
    none,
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
    guideSection,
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
    gate,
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
    clear,
    remove,
    bound
};
enum class Field { none, width, length, ci, layerLabel, epsilon, thickness, lower, upper, gateValue, fallback };
enum class Chevron { none, right, down };
struct ButtonStyle {
    float size = Tokens::body;
    Chevron chevron = Chevron::none;
    bool active = false, expanded = false;
};
enum class Mark {
    fill,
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
    tft,
    theme,
    zoom,
    folder,
    downChevron,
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
};
struct Target {
    R r;
    Act act;
    size_t index;
    size_t series = 0;
    float valueInset = 0; // Parameter cells remain clickable across their full width.
    // Hover may retint only [buttonStart, buttonEnd). Save the emitting palette
    // because the sidebar stays dark even when the rest of the window is light.
    const Color* palette = nullptr;
    size_t buttonStart = 0, buttonEnd = 0;
    bool expanded = false;
    R editorRect() const;
};
struct Band {
    R frame;
    double left, right, lo, hi;
    Text metric, branch;
    double slope = missing, intercept = missing, yLo = 0, yHi = 1, scale = 1;
    double value = missing;
    bool absX = false;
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
Text branchName(Str);
Text pairName(size_t branchIndex);
Text boundValue(double);
Text middle(DirectWriteMeasurer&, Str, float width, float size, bool bold);
Text diagnosticText(Str);
Str metricName(Str key);
Str metricUnit(Str key);
const Metric* findMetric(const Result& r, Str key, Str branch);
// A key can occur on multiple branches. Keep every match in acquisition order.
inline auto curvesFor(const Result& result, Str key) {
    return result.analysis.curves | std::views::filter([key](const Curve& c) { return c.key == key; });
}
bool sameDevice(const Result& a, const Result& b);
enum class State { ok, warn, error, geometry, manual, excluded };
State status(const Result&, Str branch = {});
} // namespace ui
struct Studio::Impl {
    using R = StudioRect;
    using Str = std::string_view;
    Studio& s;
    explicit Impl(Studio& studio) : s(studio) {}
    float width = 1280, height = 800;
    bool dirty = true;
    int railScroll = 0, tableScroll = 0;
    size_t gate = 0, branchIndex = 0;
    bool stackOpen = false, both = false, sweep = false;
    size_t boundIndex = 0, editLayer = 0, inheritedRows = 0;
    float pointerX = -1, pointerY = -1;
    bool pressed = false;
    R guideBox{}, promptBox{};
    size_t guideIvMode = 0;
    float guideScroll = 0, guideScrollMax = 0;
    ui::Act menu = ui::Act::none;
    ui::Field field = ui::Field::none;
    int dragging = -1;
    static constexpr float splitOrigin = 120;
    static constexpr float defaultSplit = .54f;
    float split = defaultSplit, splitOffset = 0;
    bool splitting = false;
    int zoom = -1;
    float dragStartX = 0;
    double dragStartLeft = missing, dragStartRight = missing;
    bool upper = false, wholeRange = false, scrubbing = false, dragMoved = false;
    Override draft;
    Metric preview;
    Text previewLabel;
    Metric previewDerived;
    size_t lastSelected = Str::npos;
    int lastTableRow = -1;
    Vector<size_t> folded;
    // Build replaces the retained command stream and matching hit targets together.
    // Trace and band indices survive replay, never a rebuild. The readout appends
    // a transient tail which paint discards before the next pointer event.
    Vector<ui::Item> items;
    Vector<ui::Target> targets;
    Vector<ui::Trace> traces;
    Vector<ui::PlotArea> plots;
    Vector<ui::Band> bands;
    size_t traceCount = 0, bandCount = 0;
    Vector<ui::DeviceRow> devices;
    Vector<ui::TreeRow> tree;
    Vector<Str> branches;
    // Both rows follow Ink order. A zero high byte means opaque RGB in Painter.
    static const ui::Color themeColors[2][ui::inkCount];
    const ui::Color* colors = themeColors[0];
    DirectWriteMeasurer measure;
    R scrub{}, menuBox{};
    struct NoticeScroll {
        R box{};
        int offset = 0, max = 0;
    } railNotice;
    R notice(R area, Str text, ui::Ink fill, ui::Ink ink, NoticeScroll* scroll = nullptr);
    size_t activeDevice = 0, ivCount = 0, tlmCount = 0;
    int railCapacity = 0, tableCapacity = 0;
    float inspectorHeight(const Workspace&) const;
    void geometry(const Workspace&);
    void build(Workspace&);
    void lists(Workspace&);
    void rail(Workspace&);
    void header(Workspace&);
    void welcome();
    void tools(float right, float y, bool caption);
    void dropOverlay();
    void selectGuidePage(size_t page);
    void guide();
    void savePrompt();
    void drawEquation(Painter&, const ui::Item&);
    R guideClose() const { return ui::itemRect(guideBox, {12, 12, 28, 28}, true); }
    void selectDevice(Workspace&, size_t);
    void selectTarget(Workspace&, ui::Act, size_t row, size_t series);
    void setTab(Workspace&, size_t);
    StudioAction dataAction(Workspace&, const ui::Target&);
    bool commitData(Workspace&, Str, Text&);
    void inspector(Workspace&);
    void drawer(const Workspace&);
    void readout(const Result&);
    void stage(Workspace&);
    void inspect(const Result&, R);
    void chart(const Result&, R, ui::Plot kind, Str branch);
    void dropdown();
    void drawTheme(Painter&, const ui::Item&);
    void drawFitWindow(Painter&, const ui::Item&);
    void drawFit(Painter&, const ui::Item&);
    void present(Painter&);
    std::optional<Point> thresholdIntercept(int bandIndex) const;
    void select(size_t row);
    void scrollSelection();
    void touch() {
        dirty = true;
    }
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
        LabelStyle(float sizeDip, ui::Ink ink = ui::primary, bool strong = false, int align = 0)
            : size(sizeDip), color(ink), bold(strong), alignment(static_cast<uint8_t>(align)) {}
    };
    void label(R, Str, LabelStyle);
    float centerText(R, Str, LabelStyle); // Returns the baseline for adjacent text.
    void baselineText(R, float baselineY, Str, LabelStyle);
    void hit(R, ui::Act, size_t index = 0);
    void badge(R, ui::State, Str title = {});
    void button(R, Str, ui::Act, ui::ButtonStyle = {}, size_t index = 0);
    void tintButton(const ui::Target&, bool over);
    void compactButton(R r, Str title, ui::Act act, size_t index = 0,
                       ui::Chevron chevron = ui::Chevron::none, bool expanded = false) {
        button(r, title, act, {ui::Tokens::small, chevron, false, expanded}, index);
    }
    void segment(R, Str, ui::Act, size_t index, bool active);
    void ivSwitch(float x, float y, ui::Act, size_t transfer, size_t output, bool transferActive);
    void setField(ui::Field, R, Text value);
    StudioAction activate(Workspace&, const ui::Target&);
};
} // namespace px
