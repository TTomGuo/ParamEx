#include "core/utf.h"
#include "studio_impl.h"
#include <cstdio>

namespace px {
using namespace ui;
namespace ui {
void Range::add(double v) {
    if (!std::isfinite(v)) return;
    if (!std::isfinite(lo) || v < lo) lo = v;
    if (!std::isfinite(hi) || v > hi) hi = v;
}
void Range::finish() {
    if (!std::isfinite(lo)) {
        lo = 0;
        hi = 1;
    }
    if (hi - lo <= (std::max)(std::abs(lo), std::abs(hi)) * 1e-9) {
        double pad = std::abs(lo) * .05;
        if (pad == 0) pad = 1;
        lo -= pad;
        hi += pad;
    }
}
float Band::screenX(double rawX) const {
    return frame.x + static_cast<float>((rawX - lo) / (hi - lo)) * frame.w;
}
void Band::pan(double startLeft, double startRight, double fraction) {
    if (fraction == 0) {
        left = startLeft;
        right = startRight;
        return;
    }
    const double a = startLeft, b = startRight;
    const double minShift = (samples.empty() ? lo : samples.front()) - a;
    const double maxShift = (samples.empty() ? hi : samples.back()) - b;
    if (!std::isfinite(a) || !std::isfinite(b) || a >= b || minShift > maxShift) return;
    // Clamp the translation, not its endpoints, to retain the axis span at the edges.
    const double shift = std::clamp(fraction * (hi - lo), minShift, maxShift);
    if (shift == 0) {
        left = startLeft;
        right = startRight;
        return;
    }
    const double lower = a + shift, upper = b + shift;
    if (samples.empty()) {
        left = lower;
        right = upper;
        return;
    }
    const auto nearest = [&](double x) {
        const auto i = std::lower_bound(samples.begin(), samples.end(), x);
        if (i == samples.begin()) return *i;
        const double prev = *std::prev(i);
        return i != samples.end() && *i - x < x - prev ? *i : prev;
    };
    left = nearest(lower);
    right = nearest(upper);
    if (left == right) {
        // On a sparse grid both targets can round to one sample. Move one endpoint
        // to a distinct neighbor, choosing the smaller increase in snap error.
        const auto before = std::lower_bound(samples.begin(), samples.end(), left);
        const auto after = std::upper_bound(before, samples.end(), right);
        const auto extraError = [&](double neighbor, double target) {
            return std::abs(neighbor - target) - std::abs(left - target);
        };
        if (before != samples.begin() &&
            (after == samples.end() || extraError(*std::prev(before), lower) <= extraError(*after, upper)))
            left = *std::prev(before);
        else if (after != samples.end())
            right = *after;
    }
}
Text superscript(int exp) {
    Text out;
    constexpr const char* digits[] = {"⁰", "¹", "²", "³", "⁴", "⁵", "⁶", "⁷", "⁸", "⁹"};
    for (char c : std::to_string(exp)) out += c == '-' ? "⁻" : digits[c - '0'];
    return out;
}
Text fmt(double v, int precision, bool zeros, int* exponent) {
    if (!std::isfinite(v)) return "—";
    double a = std::abs(v);
    Text suffix;
    if (a >= 1e5 || (a > 0 && a < 1e-3)) {
        int exp = static_cast<int>(std::floor(std::log10(a)));
        // Divide in two steps to retain subnormal mantissas.
        a = a / std::pow(10., exp / 2) / std::pow(10., exp - exp / 2);
        if (formatNumber(a, precision) == "10") {
            a = 1;
            ++exp;
        }
        if (exponent) *exponent = exp;
        suffix = " × 10";
        suffix += superscript(exp);
    }
    Text out(v < 0 ? "−" : "");
    auto mantissa = formatNumber(a, precision);
    if (zeros) {
        // Table cells keep trailing zeros so a column reads at one precision: 0.600, 4.00, 1.70 × 10⁸.
        char buf[40];
        std::snprintf(buf, sizeof(buf), "%#.*g", precision, a);
        mantissa = buf;
        if (mantissa.ends_with('.')) mantissa.pop_back();
    }
    if (mantissa.find('e') != Text::npos) {
        // %g changes 1000 to 1e+03 at three significant digits. Keep the rounded value in decimal.
        double rounded;
        if (parseNumber(mantissa, rounded)) mantissa = std::to_string(static_cast<long long>(rounded));
    }
    return out.append(mantissa).append(suffix);
}
Text boundValue(double v) {
    auto text = fmt(v);
    if (std::isfinite(v) && text.find_first_of(".×") == Text::npos) text += ".0";
    return text;
}
Text quality(double r2) {
    if (!std::isfinite(r2)) return "R² —";
    if (r2 >= .99995) return "R² >0.9999";
    char buf[40];
    std::snprintf(buf, sizeof(buf), "R² %.4f", r2);
    return buf;
}
Text branchName(Str raw) {
    const char* suffix = "";
    Str bias = raw;
    if (bias.ends_with(" (-VD)") || bias.ends_with(" (+VD)")) {
        suffix = bias.ends_with(" (-VD)") ? " (−V_{D})" : " (+V_{D})";
        bias.remove_suffix(6);
    }
    if ((bias.starts_with("VGS=") || bias.starts_with("VDS=")) && bias.ends_with(" V")) {
        double v;
        if (parseNumber(bias.substr(4, bias.size() - 6), v))
            return Text(bias[1] == 'G' ? "V_{GS} = " : "V_{DS} = ") + fmt(v) + " V" + suffix;
    }
    return Text(raw);
}
Text pairName(size_t branchIndex) {
    return branchIndex < 2 ? Text("Pair") : "Pair " + std::to_string(branchIndex / 2 + 1);
}
Text diagnosticText(Str raw) {
    constexpr std::pair<Str, Str> labels[] = {
        {"Invalid or unsupported ZIP/DEFLATE data", "Corrupt or unsupported .xlsx file"},
        {"Insufficient leakage-qualified subthreshold points.", "Too few subthreshold points above gate leakage."},
        {"Early voltage is unresolved at zero slope.", "V_{A} is undefined at zero slope."},
        {"Unresolved ohmic slope.", "No positive ohmic slope."},
        {"Unresolved output conductance.", "No high-bias slope."},
        {"VT was rejected", "the threshold fit was rejected"},
        {"sqrt(|Id|)", "the square root of drain current magnitude"},
        {"measured VG and ID", "measured gate voltage and drain current"},
        {"measured VD and ID", "measured drain voltage and drain current"},
        {"measured ID", "measured drain current"},
        {"|VD| <= 0.2 V", "a drain bias magnitude up to 0.2 V"},
        {"positive Ci", "positive gate capacitance"},
    };
    Text result;
    const auto end = raw.find(" (review: ");
    for (auto [from, to] : labels) {
        auto at = raw.find(from);
        if (at < end) {
            result.append(raw.substr(0, at)).append(to).append(raw.substr(at + from.size()));
            return result;
        }
    }
    result.append(raw);
    return result;
}
struct QuantityLabel {
    const char* key;
    const char* label;
    const char* unit;
};
constexpr QuantityLabel quantities[] = {{"VT", "V_{TH}", "V"},
                                        {"Von", "V_{on}", "V"},
                                        {"DeltaVT", "ΔV_{TH}", "V"},
                                        {"Ion", "I_{on}", "A"},
                                        {"Ioff", "I_{off}", "A"},
                                        {"Ion/Ioff", "I_{on}/I_{off}", ""},
                                        {"mu_sat", "µ_{sat}", "cm²/V·s"},
                                        {"mu_lin", "µ_{lin}", "cm²/V·s"},
                                        {"r_sat", "r_{sat}", "%"},
                                        {"r_lin", "r_{lin}", "%"},
                                        {"mu0", "µ_{0}", "cm²/V·s"},
                                        {"RcW", "R_{c}·W", "Ω·cm"},
                                        {"Rsh", "R_{sh}", "Ω/sq"},
                                        {"LT", "L_{T}", "µm"},
                                        {"Rc", "R_{c}", "Ω"},
                                        {"2Rc", "2R_{c}", "Ω"},
                                        {"Ron", "R_{on}", "Ω"},
                                        {"ro", "r_{o}", "Ω"},
                                        {"gds", "g_{ds}", "S"},
                                        {"g_ohmic", "g_{ohmic}", "S"},
                                        {"gm_max", "g_{m,max}", "S"},
                                        {"lambda", "λ", "V⁻¹"},
                                        {"VA", "V_{A}", "V"},
                                        {"Isat", "I_{sat}", "A"},
                                        {"SS", "SS", "mV/dec"},
                                        {"K", "K", "A/V²"},
                                        {"L", "L", "µm"},
                                        {"R_{tot}·W", "R_{tot}·W", "Ω·cm"},
                                        {"V_{GS}", "V_{GS}", "V"}};
const QuantityLabel* quantity(Str k) {
    for (auto& q : quantities)
        if (k == q.key) return &q;
    return nullptr;
}
Str metricName(Str k) {
    auto q = quantity(k);
    return q ? Str(q->label) : k;
}
Str metricUnit(Str k) {
    auto q = quantity(k);
    return q ? Str(q->unit) : Str{};
}
const Metric* findMetric(const Result& r, Str key, Str branch) {
    for (auto& m : r.analysis.metrics)
        if (m.key == key && (branch.empty() || m.branch == branch)) return &m;
    return nullptr;
}
bool sameDevice(const Result& a, const Result& b) {
    return a.device == b.device && a.substrate == b.substrate && a.cohort == b.cohort;
}
State status(const Result& r, Str branch) {
    bool usable = false, error = false, warn = !r.analysis.diagnostics.empty();
    for (auto& m : r.analysis.metrics) {
        if (m.key == "direction" || (!branch.empty() && m.branch != branch)) continue;
        if (m.status == "Err" && m.reason.starts_with("Positive W, L and Ci required")) return State::geometry;
        usable |= std::isfinite(m.value);
        error |= m.status == "Err";
        warn |= m.status == "Warn";
    }
    if (!usable && (!branch.empty() || r.analysis.curves.empty() || (r.family == "TLM" && r.source.empty())))
        return State::error;
    if (warn || error) return State::warn;
    return State::ok;
}
} // namespace ui
bool StudioRect::contains(float px, float py) const {
    return px >= x && py >= y && px < x + w && py < y + h;
}
Studio::Studio() : impl(std::make_unique<Impl>(*this)) {}
Studio::~Studio() = default;
DirectWriteMeasurer& Studio::measurer() {
    return impl->measure;
}
void Studio::advanceAnimations(double nowMs) {
    auto& u = *impl;
    u.frameMs = nowMs;
    if (u.moving && !u.manipulating()) u.touch();
}
bool Studio::animating() const {
    return animationsEnabled && impl->moving && !impl->manipulating();
}
float Studio::Impl::animate(Tween& t, float target, float durationMs) {
    if (!s.animationsEnabled || t.value < 0 || manipulating()) {
        t = {target, target, target};
    } else if (target != t.to) {
        t = {t.value, t.value, target, frameMs};
    }
    if (t.value != target) {
        const float remaining = 1 - float(frameMs - t.startMs) / durationMs;
        const float square = remaining * remaining;
        if (remaining <= 0) t.value = target;
        else if (remaining < 1) t.value = target + (t.from - target) * square * square * remaining;
        moving |= t.value != target;
    }
    return t.value;
}
void Studio::Impl::geometry(const Workspace& w) {
    if (w.results.empty()) {
        const float left = std::clamp(std::round(width * .38f), 300.f, 420.f);
        s.layout = {{}, {0, 0, left, height}, {left, 0, width - left, height}, {}, {}, {}};
        return;
    }
    constexpr float top = Tokens::commandH, half = Tokens::splitHalf;
    constexpr float minSplitY = 332, minDrawer = 168;
    const float left = Tokens::railW - (Tokens::railW - Tokens::collapsedRailW) * animate(railFold, railClosed, 220);
    const float right = Tokens::inspectorW * (1 - animate(inspectorFold, inspectorClosed, 220));
    const float span = width - left - right;
    const float expanded = std::clamp(
        splitOrigin + std::round((height - splitOrigin) * split), minSplitY, height - minDrawer);
    const float splitY = expanded + (height - Tokens::headerH - half - expanded) * animate(tableFold, tableClosed, 200);
    s.layout = {{0, 0, width, top}, {0, top, left, height - top},
                {left, top, span, splitY - top - half}, {width - right, top, right, height - top},
                {left, splitY + half, span, height - splitY - half}, {left, splitY - half, span, 2 * half}};
}
void Studio::resize(float w, float h) {
    if (w != impl->width || h != impl->height) {
        impl->dragging = -1;
        impl->splitting = impl->scrubbing = false;
        impl->width = w;
        impl->height = h;
        impl->dirty = true;
    }
}
void Studio::resetWorkspace(Workspace& w) {
    guideOpen = false;
    copied = false;
    impl->folded.clear();
    impl->stackOpen = false;
    impl->stackReveal = impl->guideSlide = {};
    impl->workspacePill = {};
    impl->lastFetRow = impl->lastTlmRow = Str::npos;
    impl->enterTab(false, Str::npos);
    impl->lists(w); // Resolve the initial selection before reporting the load outcome.
}
void Studio::invalidate() {
    impl->touch();
}
Item& Studio::Impl::add(Mark k, R r, Color c, float size, int flags) {
    auto& item = items.emplace_back();
    item.mark = k;
    item.r = r;
    item.color = c;
    item.size = size;
    item.flags = flags;
    return item;
}
void Studio::Impl::plate(R r, Ink fill, Ink outline, float radius) {
    box(r, fill, radius);
    border(r, outline, radius);
}
void Studio::Impl::box(R r, Ink c, float radius) {
    add(Mark::fill, r, colors[c], radius);
}
void Studio::Impl::border(R r, Ink c, float radius) {
    add(Mark::stroke, r, colors[c], radius);
}
void Studio::Impl::line(float x, float y, float ex, float ey, Ink c, float thick) {
    add(Mark::line, {x, y, ex, ey}, colors[c], thick);
}
float Studio::Impl::centerText(R r, Str value, LabelStyle style) {
    const auto line = measure.layout(value, style.size, style.bold);
    r = centeredLine(r, line);
    label(r, value, style);
    return r.y + line.baseline;
}
void Studio::Impl::baselineText(R r, float baselineY, Str value, LabelStyle style) {
    const auto line = measure.layout(value, style.size, style.bold);
    r.y = baselineY - line.baseline;
    r.h = line.height;
    label(r, value, style);
}
void Studio::Impl::label(R r, Str value, LabelStyle style) {
    if (!value.empty() && r.w > 0 && r.h > 0)
        add(Mark::text, r, colors[style.color], style.size, (style.bold ? 1 : 0) | (style.alignment << 2), value);
}
void Studio::Impl::hit(R r, Act a, size_t i) {
    if (a != Act::none) targets.push_back({r, a, i});
}
void Studio::Impl::tintButton(const Target& t, bool over) {
    const auto ink = colors[over || t.expanded ? shade : primary];
    for (size_t i = t.buttonStart; i < t.buttonEnd; ++i) {
        auto& item = items[i];
        if (item.mark == Mark::fill) item.color = colors[over ? (pressed ? accentBg : selectedFill) : surface];
        else if (item.mark == Mark::stroke) item.color = colors[over && pressed ? accent : edge];
        else item.color = ink;
    }
}
void Studio::Impl::button(R r, Str title, Act act, ButtonStyle style, size_t index) {
    const auto first = items.size();
    const bool enabled = act != Act::none;
    const bool over = enabled && r.contains(pointerX, pointerY);
    const Ink ink = !enabled ? muted : style.active ? actionInk : primary;
    if (!enabled) plate(r, mat, edge, Tokens::control);
    else if (style.active) box(r, over ? (pressed ? actionPressed : actionHover) : actionFill, Tokens::control);
    else plate(r, surface, edge, Tokens::control);
    const bool hasChevron = style.chevron != Chevron::none;
    const short rightInset = hasChevron ? 16 : 4;
    auto labelBox = insetRect(r, {4, 0, rightInset, 0});
    if (act == Act::open) {
        labelBox.w = measure.advance(title, style.size, true);
        const float groupW = title.empty() ? 13.f : 19 + labelBox.w;
        const float iconX = r.x + (r.w - groupW) / 2;
        add(Mark::folder, {iconX, r.y + (r.h - 10) / 2, 13, 10}, colors[ink]);
        labelBox.x = iconX + 19;
    }
    centerText(labelBox, title, {style.size, ink, true, 1});
    if (hasChevron)
        add(style.chevron == Chevron::down ? Mark::downChevron : Mark::rightChevron,
            {r.x + r.w - rightInset, r.y, 12, r.h}, colors[ink]);
    hit(r, act, index);
    if (enabled && !style.active) {
        auto& target = targets.back();
        target.buttonStart = first;
        target.buttonEnd = items.size();
        for (size_t i = first; i < items.size(); ++i) items[i].live = true;
        target.expanded = style.expanded;
        tintButton(target, over);
    }
}
// Reserve the fill before any labels so the moving pill never covers a neighbour.
// Store the offset within the track to follow a sliding or recentered parent.
void Studio::Impl::beginSegments(Pill& pill, float origin) {
    track = &pill;
    pillItem = items.size();
    box({origin}, selection, Tokens::control);
}
void Studio::Impl::segment(R r, Str title, Act act, size_t index, bool active) {
    if (active) {
        auto& pill = items[pillItem].r;
        pill = {pill.x + animate(track->offset, r.x - pill.x, 200), r.y, animate(track->width, r.w, 200), r.h};
    }
    if (pressed && act != Act::none && r.contains(pointerX, pointerY)) box(r, accentBg, Tokens::control);
    centerText(r, title,
          {Tokens::body, active || r.contains(pointerX, pointerY) ? primary : muted, active, 1});
    hit(r, act, index);
}
float Studio::Impl::badge(R r, State state, Str title, bool right) {
    struct Pill {
        const char* name;
        Ink fill, ink;
        short width;
    };
    constexpr static Pill pills[] = {{"Auto", okFill, okInk, 32},
                                     {"Warn", warnFill, warnInk, 36},
                                     {"Rejected", errorFill, errorInk, 50},
                                     {"Geometry", warnFill, warnInk, 56},
                                     {"Manual", raised, shade, 45},
                                     {"Excluded", raised, muted, 54}};
    auto pill = pills[static_cast<int>(state)];
    float desired = float(pill.width);
    if (title.empty())
        title = pill.name;
    else
        desired = measure.layout(title, 10, true).advance + 10;
    if (right) r.x += std::max(0.f, r.w - desired);
    r.w = std::min(r.w, desired);
    box(r, pill.fill, Tokens::pill);
    R text = insetRect(r, {4, 0, 3, 0});
    centerText(text, middle(measure, title, text.w, 10, true), {10, pill.ink, true, desired > r.w ? 0 : 1});
    return r.x;
}
R Target::editorRect() const {
    if (valueInset > 0) return {r.x + valueInset, r.y + 3, r.w - valueInset - suffix - 4, r.h - 6};
    return act == Act::bound ? r : insetRect(r, {2, 2, 2, 2});
}
void Studio::Impl::setField(Field f, R r, Text value) {
    field = f;
    s.editRect = r;
    s.editValue = std::move(value);
}
void Studio::Impl::change() {
    zoom = -1;
    highlight = FitRegion::none;
    branchIndex = gate = 0;
    menu = Act::none;
    field = Field::none;
    dragging = -1;
    touch();
}
void Studio::Impl::select(size_t row) {
    if (row != s.selected && lastSelected != Str::npos) stageReveal = {};
    s.selected = row;
    railNotice = {};
    inheritedRows = 0;
    s.message.clear();
    change();
}
void Studio::Impl::scrollSelection() {
    auto item = std::ranges::find(tree, s.selected, &TreeRow::row);
    if (item == tree.end()) item = std::find_if(tree.begin(), tree.end(), [&](const auto& row) {
        if (s.selected == row.output) return true;
        if (s.tlm || row.act != Act::device || activeDevice >= devices.size()) return false;
        auto range = devices[activeDevice];
        return row.row >= range.first && row.row < range.end && s.selected >= range.first &&
               s.selected < range.end;
    });
    if (item == tree.end() || railCapacity == 0) return;
    int n = static_cast<int>(item - tree.begin());
    railScroll = std::clamp(railScroll, std::max(0, n - railCapacity + 1), n);
}
const Color Studio::Impl::themeColors[2][inkCount] = {
    { // Daylight
        0xf6f9fc, 0xf2f6fa, 0x1c000f30, 0x11000f30,                 // bg, raised, edge, grid
        0x000f30, 0x425574, 0x003cff, 0x14003cff,                   // primary, muted, accent, accentBg
        0xa51e56, 0x7c3aed, 0xffffff, 0xffffff,                     // red, violet, surface, white
        0x001163, 0x0023a4, 0x7485a0, 0x144f47,                     // deep, shade, gray, green
        0xf2f6fa, 0xe5ebff,                                         // mat, selectedFill
        0xdcedea, 0x144f47, 0xf8ebcf, 0x805b0d, 0xf9e5ee, 0xa51e56, // okFill, okInk, warnFill, warnInk, errorFill, errorInk
        0x1c000f30, 0xecf2f7, 0x80000f30, 0x1c000f30,               // divider, railBg, reticle, railEdge
        0x003cff, 0x0023a4, 0x001163, 0xffffff,                     // actionFill, actionHover, actionPressed, actionInk
        0x73000000, 0x28000f30, 0x0b000000,                               // scrim, dropWash, shadow
        0x0062d2, 0x895e00, 0x006b8f, 0x001163,                     // seriesOne, amber, seriesFive, seriesSix
        0xffffff, 0x000f30, 0xffffff,                               // selection, brandBg, checkInk
    },
    { // Observatory
        0x000b24, 0x0a1b42, 0x1fcddee5, 0x13cddee5,                 // bg, raised, edge, grid
        0xf2f7fa, 0xcddee5, 0x5288ff, 0x225288ff,                   // primary, muted, accent, accentBg
        0xf47da9, 0xa78bfa, 0x051333, 0xffffff,                     // red, violet, surface, white
        0xb0cbff, 0xb0cbff, 0xa0cddee5, 0x9be5d4,                   // deep, shade, gray, green
        0x0a1b42, 0x142b59,                                         // mat, selectedFill
        0x12323f, 0x9be5d4, 0x493d25, 0xf8e7b9, 0x491c3a, 0xf47da9, // okFill, okInk, warnFill, warnInk, errorFill, errorInk
        0x1fcddee5, 0x00081a, 0x88cddee5, 0x1fcddee5,               // divider, railBg, reticle, railEdge
        0x5288ff, 0xb0cbff, 0x81aaff, 0x000f30,                     // actionFill, actionHover, actionPressed, actionInk
        0x73000000, 0x28000f30, 0x20000000,                               // scrim, dropWash, shadow
        0x33a0ff, 0xffe66b, 0xff984d, 0xffffff,                     // seriesOne, amber, seriesFive, seriesSix
        0x142b59, 0x00081a, 0x00081a,                               // selection, brandBg, checkInk
    },
};
void Studio::Impl::updatePalette() {
    const float blend = animate(themeBlend, s.dark, 220);
    if (blend == 0 || blend == 1) {
        colors = themeColors[blend == 1];
        return;
    }
    for (size_t i = 0; i < inkCount; ++i) {
        const Color day = themeColors[0][i], night = themeColors[1][i];
        Color result = 0;
        for (int shift = 0; shift <= 24; shift += 8) {
            const auto channel = [shift](Color c) {
                const auto byte = (c >> shift) & 255;
                return float(shift == 24 && !byte ? 255 : byte);
            };
            const float a = channel(day), b = channel(night);
            result |= Color(a + (b - a) * blend + .5f) << shift;
        }
        blended[i] = result >> 24 == 255 ? result & 0xffffff : result;
    }
    colors = blended;
}
Studio::EditorColors Studio::editorColors() const {
    const auto* palette = Impl::themeColors[dark];
    return {palette[surface], palette[primary]};
}
void Studio::Impl::floating(R r, float radius) {
    for (int i = 1; i <= 6; ++i)
        box({r.x - i * 2, r.y + i, r.w + i * 4, r.h + i * 2}, shadow, radius + i);
    plate(r, surface, edge, radius);
}
void Studio::Impl::build(Workspace& w) {
    if (!dirty && themeBlend.to == float(s.dark)) return;
    moving = false;
    ++revision;
    items.clear();
    plots.clear();
    targets.clear();
    scrub = {};
    lists(w);
    if (w.results.empty()) stackOpen = false;
    geometry(w);
    updatePalette();
    box({0, 0, width, height}, bg);
    box(s.layout.rail, w.results.empty() ? brandBg : railBg);
    if (w.results.empty()) {
        traces.clear();
        bands.clear();
        welcome();
        welcomeTools();
        if (w.hasDocument()) {
            const R save{32, 58, 80, 28};
            button(save, "Save", Act::save, {12, Chevron::down, true});
            if (menu == Act::save) menuBox = save;
        }
    } else {
        header(w);
        const auto railStart = targets.size();
        const bool partialRail = railFold.value > 0 && railFold.value < 1;
        if (partialRail) add(Mark::clip, s.layout.rail);
        rail(w);
        if (partialRail) {
            add(Mark::endClip, {});
            for (size_t i = railStart; i < targets.size(); ++i)
                targets[i].r.w = std::min(targets[i].r.w, s.layout.rail.w - targets[i].r.x);
        }
        stage(w);
        // A single surface wash also covers dynamic fit marks drawn during replay.
        const auto wash = Color(115 * (1 - animate(stageReveal, 1, 150)));
        if (wash) add(Mark::fill, s.layout.stage, colors[surface] | (wash << 24));
        traces.resize(traceCount);
        bands.resize(bandCount);
        inspector(w);
        line(0, s.layout.bar.h, width, s.layout.bar.h, edge);
        line(s.layout.rail.w, s.layout.bar.h, s.layout.rail.w, height, edge);
        const auto grip = s.layout.split;
        box({grip.x + grip.w / 2 - 16, grip.y + 3, 32, 3}, splitting ? accent : edge, 1.5f);
        drawer(w);
    }
    lastSelected = s.selected;
    if (field != Field::none) {
        bool bound = field == Field::lower || field == Field::upper;
        auto index = bound ? boundIndex * 2 + (field == Field::upper) : static_cast<size_t>(field);
        for (const auto& target : targets)
            if (target.act == (bound ? Act::bound : Act::edit) && target.index == index &&
                (bound ? inspectorBound == s.layout.inspector.contains(target.r.x, target.r.y) : target.series == editLayer)) {
                s.editRect = target.editorRect();
                // Clear only the native editor slice, leaving prefixes and units visible.
                if (bound && !inspectorBound)
                    add(Mark::focus, s.editRect, colors[accent], Tokens::pill);
                else {
                    box(s.editRect, surface);
                    add(Mark::highlight, target.r, colors[accent], Tokens::control);
                }
                break;
            }
    }
    dropdown();
    if (animate(guideSlide, s.guideOpen, 240) > 0 || s.guideOpen) guide();
    if (s.dragHover && !w.results.empty()) dropOverlay();
    if (s.savePrompt) savePrompt();
    dirty = false;
}
void Studio::paint(Painter& p, Workspace& w) {
    auto& u = *impl;
    u.build(w);
    const auto count = u.items.size();
    const bool cached = !w.results.empty() && !guideOpen && !u.moving && !savePrompt && !dragHover &&
        u.field == Field::none && u.menu == Act::none && !u.splitting &&
        p.backdrop(&u, u.revision, [](Painter& layer, void* scene) {
            static_cast<Impl*>(scene)->present(layer, Impl::Layer::background);
        });
    if (u.guideSlide.value == 0 && selected < w.results.size()) u.readout(w.results[selected]);
    if (cached)
        for (size_t i = count; i < u.items.size(); ++i) u.items[i].live = true;
    u.present(p, cached ? Impl::Layer::live : Impl::Layer::all);
    // Keep window feedback independent of the cached plot and controls.
    u.drawCaption(p);
    u.items.resize(count);
}
std::optional<Point> Studio::Impl::thresholdIntercept(int bandIndex) const {
    const auto& b = bands[static_cast<size_t>(bandIndex)];
    const bool editing = dragMoved && dragging == bandIndex;
    const double vt = editing ? preview.value : b.value;
    if (!std::isfinite(vt) || !(b.lo <= vt && vt <= b.hi && b.yLo <= 0 && 0 <= b.yHi)) return std::nullopt;
    const auto r = b.frame;
    return Point{b.screenX(vt), r.y + r.h - float(-b.yLo / (b.yHi - b.yLo)) * r.h};
}
void Studio::Impl::drawTheme(Painter& p, const Item& i) {
    const auto r = i.r;
    const float x = r.x + r.w / 2, y = r.y + r.h / 2;
    if (s.dark) {
        p.stroke(x - 4, y - 4, 8, 8, i.color, 1.5f, 4);
        for (int j = 0; j < 8; ++j) {
            const float a = j * .78539816f, dx = std::cos(a), dy = std::sin(a);
            p.line(x + 6 * dx, y + 6 * dy, x + 8 * dx, y + 8 * dy, i.color, 1.5f);
        }
    } else {
        p.dot(x, y, 7, i.color);
        p.dot(x + 3, y - 3, 6, i.color == colors[white] ? themeColors[1][surface] : colors[surface]);
    }
}
void Studio::Impl::drawFitWindow(Painter& p, const Item& i) {
    const auto r = i.r;
    auto& b = bands[static_cast<size_t>(i.flags)];
    float left = b.screenX(b.left), right = b.screenX(b.right);
    if (i.color && right > left) {
        p.fill(left, r.y, right - left, r.h, i.color);
        if (highlight == fitRegion(b.metric)) p.fill(left, r.y, right - left, r.h, colors[selectedFill]);
    }
    auto handle = [&](float x, bool high) {
        const bool hot = dragging == i.flags ? wholeRange || high == upper :
            dragging < 0 && !s.readOnly && menu == Act::none && !s.guideOpen && !s.savePrompt &&
            std::abs(pointerX - x) < 8 && pointerY >= r.y && pointerY <= r.y + r.h;
        const auto ink = colors[hot ? shade : accent];
        const float cy = r.y + r.h / 2, half = hot ? 4.5f : 3.f;
        p.line(x, r.y, x, r.y + r.h, ink, hot ? 2.f : 1.2f);
        p.fill(x - half, cy - 14, 2 * half, 28, ink, half);
        p.line(x, cy - 6, x, cy + 6, colors[white], 1);
    };
    handle(left, false);
    if (right != left) handle(right, true);
}
void Studio::Impl::drawFit(Painter& p, const Item& i) {
    Point path[3];
    if (auto count = fitPath(i.flags, path)) p.path({path, count}, i.color, 1.6f, true);
}
size_t Studio::Impl::fitPath(int index, Point (&path)[3]) const {
    const auto& b = bands[static_cast<size_t>(index)];
    const auto r = b.frame;
    bool editing = dragMoved && dragging == index;
    double slope = editing ? preview.slope : b.slope,
           intercept = editing ? preview.intercept : b.intercept;
    if (!std::isfinite(slope) || (editing && !std::isfinite(preview.value))) return 0;
    auto y = [&](double x) {
        double v = (slope * (b.absX ? std::abs(x) : x) + intercept) * b.scale;
        return r.y + r.h - static_cast<float>((v - b.yLo) / (b.yHi - b.yLo)) * r.h;
    };
    double lo = b.lo, hi = b.hi;
    if (b.metric == "SS" && slope != 0) {
        // The fit is in log10(A): extend each fitted endpoint by 1.5 decades.
        const double pad = 1.5 / std::abs(slope);
        lo = std::max(lo, b.left - pad);
        hi = std::min(hi, b.right + pad);
    }
    path[0] = {b.screenX(lo), y(lo)};
    path[1] = {b.screenX(hi), y(hi)};
    size_t count = 2;
    if (b.absX && b.lo < 0 && b.hi > 0) {
        path[2] = path[1];
        path[1] = {r.x - r.w * b.lo / (b.hi - b.lo), y(0)};
        count = 3;
    }
    return count;
}
void Studio::Impl::present(Painter& p, Layer layer) {
    for (auto& i : items) {
        const bool live = i.live || !i.metric.empty() || i.mark == Mark::boundText || i.mark == Mark::folder;
        if (layer != Layer::all && live != (layer == Layer::live)) continue;
        auto r = i.r;
        switch (i.mark) {
        case Mark::caret:
            if (!searching || !s.caretVisible) break;
            [[fallthrough]];
        case Mark::fill:
            p.fill(r.x, r.y, r.w, r.h, i.color, i.size);
            break;
        case Mark::focus:
            p.fill(r.x, r.y, r.w, r.h, s.editorColors().background, i.size);
            p.stroke(r.x, r.y, r.w, r.h, i.color, 1.5f, i.size);
            break;
        case Mark::highlight:
        case Mark::stroke:
            p.stroke(r.x, r.y, r.w, r.h, i.color, i.mark == Mark::highlight ? 1.5f : 1.f, i.size, i.flags != 0);
            break;
        case Mark::line:
            p.line(r.x, r.y, r.w, r.h, i.color, i.size);
            break;
        case Mark::dot:
            p.dot(r.x, r.y, i.size, i.color);
            break;
        case Mark::verticalText:
            p.verticalText(r.x, r.y, r.w, r.h, i.text, i.size, i.color, (i.flags & 1) != 0, (i.flags & 2) != 0);
            break;
        case Mark::text:
            p.text(r.x, r.y, r.w, r.h, i.text, i.size, i.color, (i.flags & 1) != 0, i.flags >> 2);
            break;
        case Mark::clip:
            p.clip(r.x, r.y, r.w, r.h);
            break;
        case Mark::endClip:
            p.unclip();
            break;
        case Mark::pane:
            p.stroke(r.x + 8, r.y + 8, 12, 12, i.color, 1.3f, 2);
            p.line(r.x + i.size, r.y + 8, r.x + i.size, r.y + 20, i.color, 1.3f);
            break;
        case Mark::search: {
            const float x = r.x + r.w / 2, y = r.y + r.h / 2;
            p.stroke(x - 5, y - 5, 7, 7, i.color, 1.2f, 4);
            const Point handle[]{{x + 1, y + 1}, {x + 5, y + 5}};
            p.path(handle, i.color, 1.2f, false);
            break;
        }
        case Mark::tft:
            p.tftMark(r.x, r.y, r.w);
            break;
        case Mark::theme:
            drawTheme(p, i);
            break;
        case Mark::zoom: {
            for (int a : {-1, 1}) for (int b : {-1, 1}) {
                const float d = zoom < 0 ? 6.f : 2.f, step = zoom < 0 ? -4.f : 4.f;
                const float x = r.x + r.w / 2 + a * d, y = r.y + r.h / 2 + b * d;
                p.line(x, y, x + step * a, y, i.color, 1.5f);
                p.line(x, y, x, y + step * b, i.color, 1.5f);
            }
            break;
        }
        case Mark::folder: {
            auto at = [&](double x, double y) { return Point{r.x + x * r.w / 30, r.y + y * r.h / 24}; };
            const Point points[]{at(3, 2), at(11, 2), at(15, 6), at(27, 6), at(29, 8), at(29, 20),
                                 at(27, 22), at(3, 22), at(1, 20), at(1, 4), at(3, 2)};
            p.path(points, i.color, 1.5f, false);
            break;
        }
        case Mark::equation:
            drawEquation(p, i);
            break;
        case Mark::downChevron:
        case Mark::rightChevron: {
            const double x = r.x + r.w / 2, y = r.y + r.h / 2;
            const bool down = i.mark == Mark::downChevron;
            auto vertex = [&](double u, double v) { return down ? Point{x + u, y + v} : Point{x + v, y + u}; };
            const Point points[]{vertex(-3.2, -1.8), vertex(0, 1.8), vertex(3.2, -1.8)};
            p.path(points, i.color, 1.5f, false);
            break;
        }
        case Mark::close: {
            const double x = r.x + r.w / 2, y = r.y + r.h / 2;
            const Point a[]{{x - 3.2, y - 3.2}, {x + 3.2, y + 3.2}};
            const Point b[]{{x - 3.2, y + 3.2}, {x + 3.2, y - 3.2}};
            p.path(a, i.color, 1.5f, false);
            p.path(b, i.color, 1.5f, false);
            break;
        }
        case Mark::boundText: {
            auto& b = bands[static_cast<size_t>(i.flags / 2)];
            auto value = boundValue((i.flags & 1) ? b.right : b.left);
            const int align = i.inspectorBound || (i.flags & 1) ? 0 : 2;
            p.text(r.x, r.y, r.w, r.h, value.append(i.text), i.size, i.color, i.inspectorBound, align);
            break;
        }
        case Mark::window:
            drawFitWindow(p, i);
            break;
        case Mark::fitText: {
            bool editing = dragMoved && dragging == i.flags;
            p.text(r.x, r.y, r.w, r.h, editing ? Str(previewLabel) : Str(i.text), i.size, i.color, false, 2);
            break;
        }
        case Mark::fit:
            drawFit(p, i);
            break;
        case Mark::fitDot:
            if (auto dot = thresholdIntercept(i.flags)) p.dot(float(dot->x), float(dot->y), i.size, i.color);
            break;
        case Mark::pin:
            if (dragging == i.flags && dragMoved) break; // The live card owns this value.
            p.fill(r.x, r.y, r.w, r.h, colors[surface], Tokens::pill);
            p.stroke(r.x, r.y, r.w, r.h, colors[edge], 1, Tokens::pill);
            p.text(r.x, r.y + 2, r.w, r.h - 3, i.text, 10, i.color, true, 1);
            break;
        case Mark::trace: {
            auto& tr = traces[static_cast<size_t>(i.flags)];
            if (tr.dots) {
                for (auto q : tr.points)
                    if (std::isfinite(q.x) && std::isfinite(q.y)) p.dot(float(q.x), float(q.y), i.size, i.color);
            } else
                p.path(tr.points, i.color, i.size, tr.dashed);
            break;
        }
        }
    }
}
StudioRect Studio::handle(Str metric, bool high) const {
    for (const auto& b : impl->bands)
        if (b.metric == metric) {
            float x = b.screenX(high ? b.right : b.left);
            return {x - 6, b.frame.y, 12, b.frame.h};
        }
    return {};
}
void Studio::dismissTransient() {
    impl->searching = false;
    impl->wheelRemainder = 0;
    impl->pressed = false;
    impl->dragging = -1;
    impl->field = Field::none;
    impl->splitting = impl->scrubbing = false;
    impl->menu = Act::none;
    impl->dirty = true;
}
void Studio::cancel() {
    guideOpen = false;
    dismissTransient();
}
bool Studio::hover(float x, float y) {
    auto& u = *impl;
    if (x == u.pointerX && y == u.pointerY) return false;
    auto crossed = [&](R r) { return r.contains(x, y) != r.contains(u.pointerX, u.pointerY); };
    bool rebuild = !savePrompt && guideOpen && crossed(u.guideClose());
    bool changed = rebuild;
    for (const auto& t : u.targets) {
        if (savePrompt != (t.act == Act::confirm) || !crossed(t.r)) continue;
        changed = true;
        if (t.buttonStart == t.buttonEnd) rebuild = true;
        else u.tintButton(t, t.r.contains(x, y));
    }
    const bool plot = !savePrompt && !guideOpen && u.menu == Act::none &&
        std::ranges::any_of(u.plots, [&](const PlotArea& a) {
            return a.frame.contains(x, y) || a.frame.contains(u.pointerX, u.pointerY);
        });
    if (u.stageReveal.value >= 0 && u.stageReveal.value < 1 && (plot || layout.stage.contains(x, y))) {
        u.stageReveal = {-1};
        changed = rebuild = true;
    }
    u.pointerX = x;
    u.pointerY = y;
    if (rebuild && u.dragging < 0) u.dirty = true;
    return changed || plot;
}
bool Studio::overSplit(float x, float y) const {
    return !savePrompt && !guideOpen && impl->menu == Act::none && layout.split.contains(x, y);
}
int Studio::Impl::nearestHandle(float x, float y, bool& high) const {
    float best = 8;
    int chosen = -1;
    for (size_t i = 0; i < bands.size(); ++i) {
        auto& b = bands[i];
        auto frame = b.frame;
        if (y < frame.y || y > frame.y + frame.h) continue;
        for (bool end : {false, true}) {
            float xx = b.screenX(end ? b.right : b.left);
            float d = std::abs(x - xx);
            if (d < best) {
                best = d;
                chosen = static_cast<int>(i);
                high = end;
            }
        }
    }
    return chosen;
}
Cursor Studio::cursorAt(float x, float y) const {
    const auto& u = *impl;
    if (u.dragging >= 0 || u.scrubbing) return Cursor::sizeWE;
    if (u.splitting || overSplit(x, y)) return Cursor::sizeNS;
    if (!savePrompt && !guideOpen && u.menu == Act::none) {
        bool high = false;
        if (u.scrub.contains(x, y) || (!readOnly && u.nearestHandle(x, y, high) >= 0)) return Cursor::sizeWE;
    }
    if (guideOpen && !savePrompt && u.guideClose().contains(x, y)) return Cursor::hand;
    for (const auto& t : u.targets | std::views::reverse) {
        if (!t.r.contains(x, y)) continue;
        if (u.menu != Act::none && t.act != Act::choice && t.act != Act::open && t.act != Act::save &&
            t.act != Act::exports && t.act != Act::regime && t.act != Act::search) continue;
        switch (t.act) {
        case Act::search: case Act::edit: case Act::bound: return Cursor::ibeam;
        case Act::device: case Act::member: case Act::row: case Act::group: return Cursor::arrow;
        default: return Cursor::hand;
        }
    }
    return Cursor::arrow;
}
StudioAction Studio::down(Workspace& w, float x, float y, bool doubleClick) {
    auto& u = *impl;
    u.build(w);
    u.pointerX = x;
    u.pointerY = y;
    if (savePrompt) {
        u.touch();
        for (const auto& t : u.targets)
            if (t.r.contains(x, y)) return static_cast<StudioAction>(t.index);
        return u.promptBox.contains(x, y) ? StudioAction::none : StudioAction::confirmCancel;
    }
    if (u.searching) {
        u.searching = false;
        u.dirty = true;
    }
    u.pressed = true;
    if (guideOpen && y < Tokens::commandH) {
        guideOpen = false;
        u.touch();
        for (const auto& t : u.targets)
            if (t.act == Act::guide && t.r.contains(x, y)) return StudioAction::none;
    }
    if (guideOpen) {
        if (!u.guideBox.contains(x, y) || u.guideClose().contains(x, y))
            guideOpen = false;
        else
            for (const auto& t : u.targets)
                if (t.r.contains(x, y)) return u.activate(w, t);
        u.dirty = true;
        return StudioAction::none;
    }
    if (u.menu != Act::none) {
        for (auto t = u.targets.rbegin(); t != u.targets.rend(); ++t)
            if (t->r.contains(x, y) && (t->act == Act::choice || t->act == Act::open || t->act == Act::save ||
                                        t->act == Act::exports || t->act == Act::regime || t->act == Act::search))
                return u.activate(w, *t);
        u.menu = Act::none;
        u.dirty = true;
        return StudioAction::none;
    }
    if (overSplit(x, y)) {
        u.tableFold = {};
        u.tableClosed = false;
        u.splitting = !doubleClick;
        u.splitOffset = y - layout.split.y - Tokens::splitHalf;
        if (doubleClick) u.split = Impl::defaultSplit;
        u.touch();
        return StudioAction::none;
    }
    if (u.scrub.contains(x, y)) {
        u.scrubbing = true;
        u.dirty |= u.moving;
        move(w, x, y);
        return StudioAction::none;
    }
    if (doubleClick && !readOnly) {
        for (const auto& a : u.plots)
            if (a.manualWindow.contains(x, y)) return u.activate(w, {{}, a.resetAct, a.resetIndex});
    }
    bool high = false;
    int chosen = u.nearestHandle(x, y, high);
    if (!readOnly) {
        const bool wholeRange = chosen < 0;
        if (wholeRange) {
            for (size_t i = 0; i < u.bands.size(); ++i) {
                const auto& b = u.bands[i];
                if (y >= b.frame.y && y <= b.frame.y + b.frame.h && b.left < b.right &&
                    x > b.screenX(b.left) && x < b.screenX(b.right)) {
                    chosen = static_cast<int>(i);
                    break;
                }
            }
        }
        if (chosen >= 0) {
            const auto& b = u.bands[static_cast<size_t>(chosen)];
            u.dragging = chosen;
            u.dirty |= u.moving;
            u.dragStartX = x;
            u.dragStartLeft = b.left;
            u.dragStartRight = b.right;
            u.upper = high;
            u.wholeRange = wholeRange;
            u.dragMoved = false;
            return StudioAction::none;
        }
    }
    for (auto t = u.targets.rbegin(); t != u.targets.rend(); ++t)
        if (t->r.contains(x, y)) return u.activate(w, *t);
    return StudioAction::none;
}
bool Studio::move(Workspace& w, float x, float y) {
    if (savePrompt) return false;
    auto& u = *impl;
    u.pointerX = x;
    u.pointerY = y;
    if (u.splitting) {
        const float ratio = std::clamp((y - u.splitOffset - Impl::splitOrigin) / (u.height - Impl::splitOrigin), .32f, .74f);
        if (ratio == u.split) return false;
        u.split = ratio;
        u.touch();
        return true;
    }
    if (u.scrubbing && !u.branches.empty()) {
        auto n = static_cast<size_t>(std::lround(std::clamp((x - u.scrub.x) / u.scrub.w, 0.f, 1.f) *
                                                 static_cast<float>(u.branches.size() - 1)));
        if (u.gate == n) return false;
        u.gate = n;
        u.dirty = true;
        return true;
    }
    if (u.dragging < 0 || static_cast<size_t>(u.dragging) >= u.bands.size() ||
        (!u.dragMoved && x == u.dragStartX)) return false;
    auto& b = u.bands[static_cast<size_t>(u.dragging)];
    auto track = b.frame;
    const double previousLeft = b.left, previousRight = b.right;
    if (u.wholeRange) {
        b.pan(u.dragStartLeft, u.dragStartRight, double(x - u.dragStartX) / track.w);
    } else {
        double v = std::lerp(b.lo, b.hi, std::clamp(static_cast<double>((x - track.x) / track.w), 0., 1.));
        if (!b.samples.empty()) {
            auto it = std::lower_bound(b.samples.begin(), b.samples.end(), v);
            if (it == b.samples.end())
                v = b.samples.back();
            else if (it == b.samples.begin() || b.screenX(*it) - x < x - b.screenX(*std::prev(it)))
                v = *it;
            else
                v = *std::prev(it);
        }
        if (u.upper)
            b.right = std::max(std::nextafter(b.left, b.hi), v);
        else
            b.left = std::min(std::nextafter(b.right, b.lo), v);
    }
    if (previousLeft == b.left && previousRight == b.right) return false;
    u.draft = {b.metric, b.branch, b.left, b.right, {}};
    u.preview = u.previewDerived = {};
    for (auto& m : w.previewFit(selected, u.draft).metrics) {
        if (m.branch != b.branch) continue;
        if (m.key == b.metric) u.preview = std::move(m);
        else if (m.key == "mu_lin" || m.key == "mu_sat" || m.key == "VA") u.previewDerived = std::move(m);
    }
    u.previewLabel = quality(u.preview.r2);
    u.dragMoved = true;
    for (auto& item : u.items) {
        if (!item.metric.empty()) {
            const auto* live = item.metric == u.preview.key ? &u.preview :
                               item.metric == u.previewDerived.key ? &u.previewDerived : nullptr;
            if (live) {
                item.text = fmt(live->value * (item.metric == "gds" ? 1e6 : 1), 3, true);
                if (u.measure.advance(item.text, item.size, item.flags & 1) > item.r.w + .1f) u.touch();
            }
        }
        if (item.mark != Mark::boundText || item.flags / 2 != u.dragging) continue;
        const bool high = (item.flags & 1) != 0;
        if ((high ? previousRight != b.right : previousLeft != b.left) &&
            u.measure.advance(boundValue(high ? b.right : b.left) + item.text, item.size, item.inspectorBound) > item.r.w)
            u.touch();
    }
    return true;
}
StudioAction Studio::up(Workspace& w, float x, float y) {
    if (savePrompt) return StudioAction::none;
    auto& u = *impl;
    move(w, x, y);
    u.pointerX = x;
    u.pointerY = y;
    u.dirty |= u.pressed;
    u.pressed = false;
    u.splitting = u.scrubbing = false;
    if (u.dragging < 0 || static_cast<size_t>(u.dragging) >= u.bands.size()) {
        u.dragging = -1;
        return StudioAction::none;
    }
    auto& b = u.bands[static_cast<size_t>(u.dragging)];
    u.dragging = -1;
    if (!u.dragMoved) {
        u.dirty = true;
        return StudioAction::none;
    }
    const bool changed = u.wholeRange ? b.left != u.dragStartLeft || b.right != u.dragStartRight
                         : x != u.dragStartX && (u.upper ? b.right != u.dragStartRight : b.left != u.dragStartLeft);
    if (!readOnly && changed) w.review(selected, {b.metric, b.branch, b.left, b.right, {}}, message);
    u.dirty = true;
    return StudioAction::none;
}
void Studio::Impl::selectGuidePage(size_t page) {
    if (page != s.guideTab && guidePill.offset.value >= 0) {
        previousPage = s.guideTab;
        previousOffset = guideOffset.value;
        guideFade = {};
    }
    s.guideTab = page;
    wheelRemainder = 0;
    guideScroll = 0;
    guideOffset = {};
    dirty = true;
}
void Studio::openGuide() {
    if (guideOpen || savePrompt || impl->menu != Act::none || impl->field != Field::none) return;
    impl->searching = false;
    impl->guidePill = {};
    impl->guideFade = {-1};
    guideOpen = true;
    impl->selectGuidePage(tlm ? 2 : outputView ? 1 : 0);
}
bool Studio::searchFocused() const {
    return impl->searching;
}
bool Studio::type(Str text) {
    auto& u = *impl;
    if (!u.searching || text.empty() || savePrompt || guideOpen) return false;
    resetCaret();
    if (u.query.size() < 256) u.query += text;
    u.railScroll = 0;
    u.touch();
    return true;
}
StudioAction Studio::key(Workspace& w, unsigned vk, bool ctrl, bool shift) {
    if (savePrompt) return vk == 13 ? StudioAction::confirmSave
                         : vk == 27 ? StudioAction::confirmCancel : StudioAction::none;
    auto& u = *impl;
    if (vk && u.manipulating()) {
        cancel();
        if (vk == 27) return StudioAction::none;
    }
    u.build(w);
    if (vk == 0x70) { // F1
        if (guideOpen) cancel();
        else {
            u.menu = Act::none;
            openGuide();
        }
        return StudioAction::none;
    }
    if (guideOpen) {
        if (vk == 27) cancel();
        else if (vk >= '1' && vk <= '4') u.selectGuidePage(vk - '1');
        else if (vk == 37) u.selectGuidePage((guideTab + 3) % 4);
        else if (vk == 39) u.selectGuidePage((guideTab + 1) % 4);
        return StudioAction::none;
    }
    if (ctrl && (vk == '1' || vk == '2')) {
        u.setTab(w, vk == '2');
        return StudioAction::none;
    }
    if (ctrl && (vk == 'F' || vk == 'K') && !w.results.empty())
        return u.activate(w, {{}, Act::search, 0});
    if (u.searching) {
        resetCaret();
        if (vk == 27) {
            u.query.clear();
            cancel();
        } else if (vk == 8 && !u.query.empty()) {
            u.query.resize(utf8Floor(u.query, u.query.size() - 1));
            u.railScroll = 0;
            u.touch();
        } else if (vk == 13) {
            u.searching = false;
            if (!u.tree.empty()) u.selectTarget(w, u.tree.front().act, u.tree.front().row, 0);
            u.touch();
        }
        return StudioAction::none;
    }
    if (ctrl && vk == 'O') {
        u.menu = Act::none;
        u.dirty = true;
        return shift ? StudioAction::loadFolder : StudioAction::loadFiles;
    }
    if (u.menu != Act::none) {
        if (vk == 27) cancel();
        return StudioAction::none;
    }
    if (ctrl) {
        if (vk == 'C' && selected < w.results.size()) return StudioAction::copy;
        if (vk == 'S' && w.hasDocument()) return shift ? StudioAction::saveAs : StudioAction::save;
        if (vk == 'E' && !w.results.empty()) return StudioAction::bundle;
        return StudioAction::none;
    }
    if (u.field == Field::none) {
        if (vk == 'T') return u.activate(w, {{}, Act::theme, 0});
        if (vk == 0xdb || vk == 0xdd) return u.activate(w, {{}, vk == 0xdb ? Act::toggleRail : Act::toggleInspector, 0});
        if ((vk == 'Z' || vk == 'F') && (u.zoom >= 0 || u.plots.size() == 2 || (tlm && !u.plots.empty())))
            return u.activate(w, {{}, Act::zoom, tlm || (u.plots.size() == 2 && u.plots[1].frame.contains(u.pointerX, u.pointerY)) ? 1u : 0u});
        if (vk == 27) u.zoom = -1;
    }
    if (vk == '1' || vk == '2') u.setTab(w, vk == '2');
    if (vk == 27) {
        cancel();
        return StudioAction::none;
    }
    if (w.results.empty()) return StudioAction::none;
    if (vk == 'C' && u.field == Field::none) return u.activate(w, {{}, Act::compare, 0});
    if (vk == 'X') return u.activate(w, {{}, Act::exclude, 0});
    if (!u.devices.empty() && (vk == 'J' || vk == 40 || vk == 'K' || vk == 38)) {
        bool next = vk == 'J' || vk == 40;
        size_t d = next             ? std::min(u.activeDevice + 1, u.devices.size() - 1)
                   : u.activeDevice ? u.activeDevice - 1
                                    : 0;
        u.selectDevice(w, u.devices[d].first);
    }
    if ((vk == 'A' || vk == 'B') && selected < w.results.size() && w.results[selected].family == "Transfer") {
        size_t i = (u.branchIndex / 2) * 2 + (vk == 'B');
        if (i < u.branches.size()) u.activate(w, {{}, Act::branch, i});
    }
    return StudioAction::none;
}
void Studio::wheel(Workspace& w, float x, float y, int delta, unsigned lines) {
    auto& u = *impl;
    if (savePrompt || !delta || !lines || u.menu != Act::none) return;
    u.build(w);
    // The guide can scroll continuously. Row-based views retain sub-row input
    // in wheel units, without carrying a fraction from one view to another.
    if (guideOpen) {
        const float distance = lines == ~0u ? u.height - 152 : 16.f * lines;
        u.guideScroll = std::clamp(u.guideScroll - distance * delta / 120, 0.f, u.guideScrollMax);
        u.touch();
    } else {
        auto scroll = [&](int& offset, int capacity) {
            if (u.wheelTarget != &offset) {
                u.wheelTarget = &offset;
                u.wheelRemainder = 0;
            }
            const int count = int(std::min(lines, unsigned(capacity)));
            const int total = u.wheelRemainder + delta * count;
            u.wheelRemainder = total % 120;
            if (total / 120) {
                offset -= total / 120;
                u.touch();
            }
        };
        if (auto& notice = u.railNotice; notice.max && notice.box.contains(x, y)) {
            scroll(notice.offset, std::max(1, int(notice.box.h / 16)));
            notice.offset = std::clamp(notice.offset, 0, notice.max);
        } else if (layout.rail.contains(x, y)) scroll(u.railScroll, u.railCapacity);
        else if (layout.drawer.contains(x, y)) scroll(u.tableScroll, u.tableCapacity);
    }
}
} // namespace px
