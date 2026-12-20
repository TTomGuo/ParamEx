#include "core/utf.h"
#include "studio_impl.h"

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
    auto mantissa = formatNumber(a, precision, zeros ? NumberStyle::padded : NumberStyle::general);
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
    return "R² " + formatNumber(r2, 4, NumberStyle::fixed);
}
Text branchName(Str raw, int precision) {
    const char* suffix = "";
    Str bias = raw;
    if (bias.ends_with(" (-VD)") || bias.ends_with(" (+VD)")) {
        suffix = bias.ends_with(" (-VD)") ? " (−V_{D})" : " (+V_{D})";
        bias.remove_suffix(6);
    }
    // Programmed drain setpoints identify distinct TLM populations. Keep every published digit.
    if (bias.starts_with("VDS=")) {
        const bool negative = bias.starts_with("VDS=-");
        return Text(negative ? "V_{DS} = −" : "V_{DS} = ").append(bias.substr(negative ? 5 : 4)).append(suffix);
    }
    if (bias.starts_with("VGS=") && bias.ends_with(" V")) {
        double v;
        if (parseNumber(bias.substr(4, bias.size() - 6), v))
            return "V_{GS} = " + fmt(v, precision) + " V" + suffix;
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
DisplayUnit displayUnit(Str key) {
    if (key == "gds" || key == "g_ohmic") return {"µS", 1e6};
    if (key == "ro") return {"MΩ", 1e-6};
    if (key == "Ron") return {"kΩ", 1e-3};
    return {metricUnit(key)};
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
    if (u.moving && !u.tintOnly && !u.manipulating()) u.touch();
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
        if (remaining <= 0)
            t.value = target;
        else if (remaining < 1)
            t.value = target + (t.from - target) * square * remaining;
        moving |= t.value != target;
    }
    return t.value;
}
void Studio::Impl::geometry(const Workspace& w) {
    if (w.results.empty()) {
        constexpr float top = Tokens::commandH;
        const float left = std::clamp(width - 424, 168.f, Tokens::railW);
        s.layout = {
            {0, 0, width, top}, {0, top, left, height - top}, {left, top, width - left, height - top}, {}, {}, {}};
        if (width < 480) {
            // The compact title, actions, drop hint and notice take priority over history.
            constexpr float minActions = 152;
            constexpr float fullRail = Tokens::recentHeaderH + 5 * Tokens::recentRowH + Tokens::recentFooterH;
            const float railH = std::clamp(height - top - minActions, 0.f, fullRail);
            s.layout.rail = {0, height - railH, width, railH};
            s.layout.stage = {0, top, width, height - top - railH};
        }
        return;
    }
    constexpr float top = Tokens::commandH, half = Tokens::splitHalf;
    constexpr float minSplitY = 332, minDrawer = 168;
    // A high-DPI work area can be smaller than the requested minimum. Keep the plot usable
    // without changing the user's pane preferences for the next full-size layout.
    const float fold = width < Tokens::minSearchWidth ? 1.f : animate(railFold, railClosed, 180);
    const float left = Tokens::railW - (Tokens::railW - Tokens::collapsedRailW) * fold;
    // A compact inspector floats above the stage. Preserve the user's wide-window dock preference.
    const bool hidden = compactInspector ? !overlayOpen : inspectorClosed;
    const float right = Tokens::inspectorW * (1 - animate(inspectorFold, hidden, 180));
    const float span = std::max(0.f, width - left - (compactInspector ? 0 : right));
    const float collapsed = height - Tokens::headerH - half;
    float splitY = collapsed;
    const bool canSplit = height >= minSplitY + minDrawer && span >= Tokens::minTableWidth;
    if (canSplit) {
        const float expanded =
            std::clamp(splitOrigin + std::round((height - splitOrigin) * split), minSplitY, height - minDrawer);
        splitY = expanded + (collapsed - expanded) * animate(tableFold, tableClosed, 180);
    }
    s.layout = {{0, 0, width, top},
                {0, top, left, height - top},
                {left, top, span, splitY - top - half},
                {width - right, top, right, height - top},
                {left, splitY + half, span, height - splitY - half},
                {left, splitY - half, span, canSplit ? 2 * half : 0}};
}
void Studio::resize(float w, float h) {
    if (w != impl->width || h != impl->height) {
        cancelPress();
        const bool compact = w < 1160;
        if (compact != impl->compactInspector) {
            impl->compactInspector = compact;
            const bool editingInspector =
                impl->field != Field::none && layout.inspector.contains(editRect.x, editRect.y);
            if (!compact && impl->overlayOpen && editingInspector) impl->inspectorClosed = false;
            impl->overlayOpen = compact && editingInspector;
            impl->inspectorFold = {-1};
        }
        if (w < Tokens::minSearchWidth) {
            impl->searching = false;
            impl->query.clear();
        }
        impl->width = w;
        impl->height = h;
        impl->dirty = true;
    }
}
void Studio::resetWorkspace(Workspace& w) {
    guideOpen = false;
    copied = false;
    impl->keyboardFocus.reset();
    impl->interactions.clear();
    impl->overlayOpen = false;
    impl->inspectorFold = {-1};
    impl->folded.clear();
    impl->stackOpen = false;
    impl->stackReveal = impl->guideSlide = {};
    impl->workspacePill = impl->branchPill = {};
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
    // Structural rules lie inside the edge of their owning DIP, like the fills.
    if (thick == 1 && c == edge) {
        if (x == ex) x = ex = std::floor(x) + .5f;
        if (y == ey) y = ey = std::floor(y) + .5f;
    }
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
        add(Mark::text, r, style.overrideColor.value_or(colors[style.color]), style.size,
            (style.bold ? 1 : 0) | (style.alignment << 2), value);
}
void Studio::Impl::hit(R r, Act a, size_t i) {
    if (a != Act::none) targets.push_back({r, a, i});
}
namespace {
Color mix(Color a, Color b, float t) {
    if (t == 0 || a == b) return a;
    if (t == 1) return b;
    Color result = 0;
    for (int shift = 0; shift <= 24; shift += 8) {
        const auto channel = [shift](Color c) {
            const auto byte = (c >> shift) & 255;
            return float(shift == 24 && !byte ? 255 : byte);
        };
        result |= Color(std::lerp(channel(a), channel(b), t) + .5f) << shift;
    }
    return result >> 24 == 255 ? result & 0xffffff : result;
}
} // namespace
// Only hot controls and their fading predecessors need state. Key them by action,
// so moving a panel or resizing a row doesn't restart the transition.
float Studio::Impl::feedback(R r, Act act, size_t index, bool active) {
    if (act == Act::none) return 0;
    const bool hot = hovered(r, act);
    auto it =
        std::ranges::find_if(interactions, [&](const Interaction& i) { return i.act == act && i.index == index; });
    if (it == interactions.end()) {
        if (!hot && !active) return 0;
        const Tween initial = lastSelected == Str::npos ? Tween{-1} : Tween{};
        interactions.push_back({act, index, initial, {}, feedbackFrame - 1});
        it = interactions.end() - 1;
    }
    if (it->seen != feedbackFrame) {
        it->seen = feedbackFrame;
        animate(it->hover, active || hot, 140);
        animate(it->press, hot && press && press->act == act && press->index == index, 100);
    }
    return it->hover.value + .35f * it->press.value;
}
Color Studio::Impl::hoverFill(float amount) const {
    // Limit the extra press tint to 4.9% so secondary labels retain 4.5:1 contrast.
    return mix(colors[selectedFill], colors[accent], std::max(0.f, amount - 1) * .14f);
}
void Studio::Impl::themeButton(R r, Ink background) {
    const auto first = items.size();
    box(r, background, Tokens::control);
    add(Mark::theme, r, colors[background], 0, int(background));
    control({r, Act::theme, 0}, first, {}, Feedback::command);
}
void Studio::Impl::hoverBox(R r, Act act, size_t index) {
    const float amount = feedback(r, act, index);
    if (amount <= 0) return;
    const float radius = act == Act::device || act == Act::member || act == Act::group || act == Act::openRecent
                             ? Tokens::pill
                             : Tokens::control;
    const auto first = items.size();
    add(Mark::fill, r, hoverFill(amount), radius);
    fadeItems(first, std::min(amount, 1.f));
}
void Studio::Impl::tint(const Target& target) {
    if (target.first >= target.end || target.end > items.size()) return;
    auto marks = std::span(items).subspan(target.first, target.end - target.first);
    if (target.feedback == Feedback::input) {
        marks.front().color = colors[hovered(target.r, target.act) ? gray : edge];
        return;
    }
    if (target.feedback == Feedback::disclosure) {
        const bool over = hovered(target.r, target.act);
        marks.front().color = colors[over ? selectedFill : raised];
        for (auto& item : marks)
            if (item.mark == Mark::stroke) item.color = colors[over ? accent : edge];
        return;
    }
    if (target.feedback == Feedback::removeLayer) {
        const bool over = hovered(target.r, target.act);
        marks.front().r = over ? target.r : R{};
        marks.back().color = colors[over ? primary : muted];
        return;
    }
    const auto& style = target.style;
    const bool segmented = target.feedback == Feedback::segment;
    const auto amount =
        feedback(target.r, target.act, target.index, target.feedback != Feedback::button && style.active);
    const float hot = std::min(1.f, amount);
    if (target.feedback == Feedback::command) {
        const auto plate = hot ? target.r : R{};
        if (marks.front().mark == Mark::elevation) {
            marks.front().r = plate;
            marks.front().color = fade(colors[shadow], hot);
            marks = marks.subspan(1);
        }
        marks.front().r = plate;
        if (target.act == Act::theme) {
            auto& icon = marks.back();
            marks.front().color = icon.color = mix(colors[icon.flags], hoverFill(amount), hot);
        } else
            marks.front().color = fade(hoverFill(amount), hot);
        return;
    }
    // Disabled segments keep muted ink. Idle tabs sit halfway to the hover and selected ink.
    const Color ink = segmented      ? mix(colors[muted], colors[primary], .5f + .5f * hot)
                      : style.active ? colors[actionInk]
                                     : mix(colors[primary], colors[shade], style.expanded ? 1.f : hot);
    for (auto& item : marks) {
        if (item.mark == Mark::fill) {
            item.color = style.active ? mix(colors[actionFill], colors[actionHover], hot)
                                      : mix(colors[surface], colors[selectedFill], hot);
            if (target.act == Act::loadFolder && amount > 1)
                item.color = mix(item.color, colors[brandBg], (amount - 1) * .6f);
        } else if (item.mark == Mark::stroke)
            item.color = mix(colors[edge], colors[accent], std::max(0.f, amount - 1) / .35f);
        else if (item.mark != Mark::elevation)
            item.color = ink;
    }
}
void Studio::Impl::control(Target target, size_t first, ButtonStyle style, Feedback kind) {
    if (target.act == Act::none) return;
    target.first = first;
    target.end = items.size();
    target.style = style;
    target.feedback = kind;
    if (!clippingInspector) tint(target);
    const auto panel = s.layout.inspector;
    if (compactInspector && panel.w && first < inspectorStart && target.r.y >= Tokens::commandH &&
        target.r.x + target.r.w > panel.x - 16)
        target.feedback = Feedback::none;
    else
        for (auto& item : std::span(items).subspan(first)) item.interactive = true;
    targets.push_back(target);
}
void Studio::Impl::button(R r, Str title, Act act, ButtonStyle style, size_t index) {
    const auto first = items.size();
    if (style.active && act != Act::none) {
        elevate(r, Tokens::control);
        box(r, actionFill, Tokens::control);
    } else
        plate(r, act == Act::none ? mat : surface, edge, Tokens::control);
    const bool hasChevron = style.chevron != Chevron::none;
    const short rightInset = hasChevron ? 16 : 4;
    auto labelBox = insetRect(r, {4, 0, rightInset, 0});
    if (act == Act::open || act == Act::loadFolder || act == Act::loadFiles) {
        labelBox.w = measure.advance(title, style.size, true);
        const float groupW = title.empty() ? 13.f : 19 + labelBox.w;
        const float iconX = r.x + (r.w - groupW) / 2;
        if (act == Act::loadFiles)
            add(Mark::document, {iconX + 2, r.y + (r.h - 11) / 2, 9, 11}, colors[gray]);
        else
            add(Mark::folder, {iconX, r.y + (r.h - 10) / 2, 13, 10}, colors[gray]);
        labelBox.x = iconX + 19;
    }
    if (!title.empty()) centerText(labelBox, title, {style.size, muted, true, 1});
    if (hasChevron)
        add(style.chevron == Chevron::down ? Mark::downChevron : Mark::rightChevron,
            {r.x + r.w - rightInset, r.y, 12, r.h}, colors[muted]);
    control({r, act, index}, first, style);
}
// Reserve the fill before any labels so the moving pill never covers a neighbour.
// Store the offset within the track to follow a sliding or recentered parent.
void Studio::Impl::beginSegments(Pill& pill, float origin) {
    track = &pill;
    elevate({}, Tokens::control);
    pillItem = items.size();
    box({origin}, selection, Tokens::control);
}
void Studio::Impl::segment(R r, Str title, Act act, size_t index, bool active, short inset) {
    if (active) {
        auto& pill = items[pillItem].r;
        pill = {pill.x + animate(track->offset, r.x - pill.x, 160), r.y, animate(track->width, r.w, 160), r.h};
        if (inset) pill = insetRect(pill, {inset, inset, inset, inset});
        items[pillItem - 1].r = pill;
    }
    const auto first = items.size();
    centerText(r, title, {Tokens::body, muted, active, 1});
    control({r, act, index}, first, {.active = active}, Feedback::segment);
}
float Studio::Impl::badge(R r, State state, Str title, bool right) {
    struct Pill {
        const char* name;
        Ink fill, ink;
        short width;
    };
    constexpr static Pill pills[] = {{"Auto", okFill, okInk, 32},       {"Warn", warnFill, warnInk, 36},
                                     {"Rejected", errorFill, rose, 50}, {"Geometry", warnFill, warnInk, 56},
                                     {"Manual", raised, shade, 45},     {"Excluded", raised, muted, 54}};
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
    branchIndex = gate = 0;
    gateList = {};
    menu = Act::none;
    field = Field::none;
    dragging = -1;
    touch();
}
void Studio::Impl::select(size_t row) {
    if (row != s.selected && lastSelected != Str::npos) stageReveal = {};
    if (row != s.selected) inspectorScroll = 0;
    s.selected = row;
    railNotice = {};
    inheritedRows = 0;
    s.message.clear();
    change();
}
void Studio::Impl::scrollSelection() {
    auto item = std::ranges::find(tree, s.selected, &TreeRow::row);
    if (item == tree.end())
        item = std::find_if(tree.begin(), tree.end(), [&](const auto& row) {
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
    {
        // Studio Stellar Light
        0xf7f8fa, 0xf1f3f6,   0xffffff,   0xfafbfc,   0xd9dee7,   0xe7eaf0,   0x1b2332, 0x596579, 0x8791a1,
        0x315ccb, 0x264ca8,   0xe8eeff,   0x187c91,   0x36765a,   0xe5f1ea,   0x8a6415, 0xf5eedc, 0xa23b52,
        0xf7e8ec, 0x2c6f9b,   0xe7f0f7,   0x315ccb,   0xa23b52,   0x716bae,   0xffffff, 0xffffff, 0x1b2332,
        0xffffff, 0x14315ccb, 0x901b2332, 0x59131925, 0x28315ccb, 0x12131925, 0xf6f8fc,
    },
    {
        // Studio Stellar Dark
        0x131925, 0x171f2c,   0x1c2533,   0x212c3b,   0x354155,   0x2b3648,   0xe6eaf1, 0xa4b0c2, 0x68758b,
        0x7998e8, 0x91aaef,   0x293a5c,   0x62c4d4,   0x77b99a,   0x263a33,   0xd8b66d, 0x443a28, 0xdb8295,
        0x472d38, 0x74b2d6,   0x263947,   0x8aa4ff,   0xe08ba0,   0xb4a9ed,   0x131925, 0x354155, 0x131925,
        0xffffff, 0x227998e8, 0x90e6eaf1, 0x92000000, 0x287998e8, 0x34000000, 0x131925,
    },
};
void Studio::Impl::updatePalette() {
    const float blend = animate(themeBlend, s.dark, 180);
    if (blend == 0 || blend == 1) {
        colors = themeColors[blend == 1];
        return;
    }
    for (size_t i = 0; i < inkCount; ++i) blended[i] = mix(themeColors[0][i], themeColors[1][i], blend);
    colors = blended;
}
Studio::EditorColors Studio::editorColors(bool inspector) const {
    const auto* palette = Impl::themeColors[dark];
    return {palette[inspector ? raised : surface], palette[primary], palette[edge]};
}
void Studio::Impl::elevate(R r, float radius, Elevation level) {
    add(Mark::elevation, r, colors[shadow], radius, int(level));
}
void Studio::Impl::sidePanel(R r, bool overlayPanel) {
    if (overlayPanel) {
        add(Mark::clip, {0, r.y, width, r.h});
        elevate(r, 0, Elevation::panel);
        add(Mark::endClip, {});
    }
    box(r, surface);
    line(r.x, r.y, r.x, height, edge);
}
void Studio::Impl::floating(R r, float radius, Elevation level) {
    elevate(r, radius, level);
    plate(r, surface, edge, radius);
    if (radius && themeBlend.value > 0) {
        line(r.x + radius, r.y + 1.5f, r.x + r.w - radius, r.y + 1.5f, white);
        fadeItems(items.size() - 1, themeBlend.value * (22.f / 255));
    }
}
void Studio::Impl::build(Workspace& w) {
    const bool rebuild = dirty || themeBlend.to != float(s.dark);
    if (!rebuild && !tintOnly) return;
    ++feedbackFrame;
    moving = false;
    if (!rebuild) {
        for (const auto& target : targets)
            if (target.feedback != Feedback::none) tint(target);
        tintOnly = moving;
        return;
    }
    tintOnly = false;
    ++revision;
    items.clear();
    inspectorStart = Str::npos;
    plots.clear();
    targets.clear();
    picker = {};
    headerControls.clear();
    rowHover.clear();
    lists(w);
    if (w.results.empty()) stackOpen = false;
    geometry(w);
    const float guideWidth = std::min(680.f, width - 64);
    const float slide = animate(guideSlide, s.guideOpen, 180);
    guideBox = {width - guideWidth * slide, Tokens::commandH, guideWidth, height - Tokens::commandH};
    updatePalette();
    box({0, 0, width, height}, bg);
    if (w.results.empty()) {
        traces.clear();
        bands.clear();
        welcome();
        welcomeTools();
        if (w.hasDocument()) {
            const R save{Tokens::pad, 8, 80, 28};
            button(save, "Save", Act::save, {12, Chevron::down, true});
            if (menu == Act::save) menuBox = save;
        }
    } else {
        box(s.layout.rail, railBg);
        header(w);
        const auto railStart = targets.size();
        clippingRail = railFold.value > 0 && railFold.value < 1;
        if (clippingRail) add(Mark::clip, s.layout.rail);
        rail(w);
        if (clippingRail) {
            add(Mark::endClip, {});
            for (auto& t : std::span(targets).subspan(railStart)) t.r = exposed(t.r, t.act);
            std::erase_if(targets, [](const Target& t) { return t.r.w <= 0; });
            clippingRail = false;
        }
        stage(w);
        // A single surface wash also covers dynamic fit marks drawn during replay.
        const auto wash = Color(115 * (1 - animate(stageReveal, 1, 150)));
        if (wash) add(Mark::fill, s.layout.stage, colors[surface] | (wash << 24));
        traces.resize(traceCount);
        bands.resize(bandCount);
        line(0, s.layout.bar.h, width, s.layout.bar.h, edge);
        line(s.layout.rail.w, s.layout.bar.h, s.layout.rail.w, height, edge);
        const auto grip = s.layout.split;
        if (grip.h) box({grip.x + grip.w / 2 - 16, grip.y + 3, 32, 3}, splitting ? accent : muted, 1.5f);
        drawer(w);
        if (compactInspector && s.layout.inspector.w) {
            for (auto& t : targets) t.r = exposed(t.r, t.act);
            std::erase_if(targets, [](const Target& t) { return t.r.w <= 0; });
        }
        inspectorStart = items.size();
        clippingInspector = true;
        inspector(w);
        clippingInspector = false;
    }
    for (const auto& t : targets)
        if (t.r.y < Tokens::commandH) headerControls.push_back(t.r);
    lastSelected = s.selected;
    handleHeat.resize(2 * bands.size());
    bool high = false;
    const int nearest = nearestHandle(pointerX, pointerY, high);
    for (size_t i = 0; i < handleHeat.size(); ++i)
        animate(handleHeat[i], nearest >= 0 && i == size_t(2 * nearest + high), 120);
    s.editRect = {};
    if (field != Field::none) {
        for (const auto& target : targets)
            if (edits(target) && accepts(target.act, target.r.x, target.r.y) &&
                accepts(target.act, target.r.x + target.r.w - .01f, target.r.y + target.r.h - .01f)) {
                s.editRect = target.editorRect();
                // Clear only the native editor slice, leaving prefixes and units visible.
                if (target.act == Act::bound && !inspectorBound)
                    add(Mark::focus, s.editRect, colors[accent], Tokens::pill);
                else {
                    box(s.editRect, raised);
                    add(Mark::highlight, target.r, colors[accent], Tokens::control);
                }
                break;
            }
        if (!s.editRect.w) {
            field = Field::none;
            s.editValue.clear();
        }
    }
    if (slide > 0 || s.guideOpen) guide();
    dropdown();
    if (s.dragHover && !w.results.empty()) dropOverlay();
    if (s.savePrompt)
        savePrompt();
    else
        modal = {};
    drawFocus();
    std::erase_if(interactions, [&](const Interaction& i) {
        return i.seen != feedbackFrame || (!i.hover.value && !i.hover.to && !i.press.value && !i.press.to);
    });
    dirty = false;
}
void Studio::paint(Painter& p, Workspace& w) {
    auto& u = *impl;
    u.build(w);
    const auto count = u.items.size();
    const float plotRight = std::min(u.guideSlide.value > 0 ? u.guideBox.x : u.width,
                                     u.compactInspector && layout.inspector.w ? layout.inspector.x : u.width);
    const bool cached = !u.keyboardFocus && !w.results.empty() && !guideOpen && (!u.moving || u.tintOnly) &&
                        !savePrompt && !dragHover && u.field == Field::none && u.menu == Act::none &&
                        !u.splitting &&
                        p.backdrop(&u, 2 * u.revision + (u.dragging >= 0), [](Painter& layer, void* scene) {
                            static_cast<Impl*>(scene)->present(layer, Impl::Layer::background);
                        });
    if (selected < w.results.size() && u.canReadout(u.pointerX, u.pointerY)) {
        if (plotRight < u.width) u.add(Mark::clip, {0, 0, plotRight, u.height});
        u.readout(w.results[selected]);
        if (plotRight < u.width) u.add(Mark::endClip, {});
    }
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
        p.stroke(x - 4, y - 4, 8, 8, colors[primary], 1.5f, 4);
        for (int j = 0; j < 8; ++j) {
            const float a = j * .78539816f, dx = std::cos(a), dy = std::sin(a);
            p.line(x + 6 * dx, y + 6 * dy, x + 8 * dx, y + 8 * dy, colors[primary], 1.5f);
        }
    } else {
        p.dot(x, y, 7, colors[primary]);
        p.dot(x + 3, y - 3, 6, i.color);
    }
}
void Studio::Impl::drawFitWindow(Painter& p, const Item& i) {
    const auto r = i.r;
    auto& b = bands[static_cast<size_t>(i.flags)];
    float left = b.screenX(b.left), right = b.screenX(b.right);
    if (i.color && right > left) p.fill(left, r.y, right - left, r.h, i.color);
    auto handle = [&](float x, bool high) {
        const size_t index = size_t(i.flags) * 2 + high;
        const float heat = dragging >= 0 ? float(dragging == i.flags && (wholeRange || high == upper))
                           : index < handleHeat.size() ? handleHeat[index].value
                                                       : 0.f;
        const auto ink = mix(colors[accent], colors[shade], heat);
        const float cy = r.y + r.h / 2, half = 3 + 1.5f * heat;
        p.line(x, r.y, x, r.y + r.h, ink, 1.2f + .8f * heat);
        if (heat > 0) p.shadow(x - half, cy - 14, 2 * half, 28, half, colors[shadow], Elevation::control);
        p.fill(x - half, cy - 14, 2 * half, 28, ink, half);
        p.line(x, cy - 6, x, cy + 6, colors[actionInk], 1);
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
    double slope = editing ? preview.slope : b.slope, intercept = editing ? preview.intercept : b.intercept;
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
    // At rest the bitmap includes fit marks and even the overlaid panel. During
    // capture replay the panel after the plot so its shadow still occludes it.
    const bool floatingPanel = compactInspector && s.layout.inspector.w;
    for (auto& i : items) {
        const bool panel = floatingPanel && size_t(&i - items.data()) >= inspectorStart;
        const bool live =
            i.live || i.mark == Mark::caret ||
            (dragging >= 0 ? panel || !i.metric.empty() || i.mark == Mark::boundText : i.interactive);
        if (layer != Layer::all && live != (layer == Layer::live)) continue;
        auto r = i.r;
        switch (i.mark) {
        case Mark::elevation:
            p.shadow(r.x, r.y, r.w, r.h, i.size, i.color, Elevation(i.flags));
            break;
        case Mark::caret:
            if (!searching || !s.caretVisible) break;
            [[fallthrough]];
        case Mark::fill:
            p.fill(r.x, r.y, r.w, r.h, i.color, i.size);
            break;
        case Mark::mobilityBar: {
            const bool editing = dragging >= 0 && dragMoved && previewDerived.key.starts_with("mu_");
            const double active = lastTableRow < 0 ? 0 : editing ? previewDerived.value : mobilities[lastTableRow];
            const double value = i.flags == lastTableRow ? active : mobilities[i.flags];
            if (value > 0) {
                p.fill(r.x, r.y, r.w, r.h, colors[edge], i.size);
                p.fill(r.x, r.y, r.w * float(value / std::max(otherPeak, active)), r.h, i.color, i.size);
            }
            break;
        }
        case Mark::focus:
            p.fill(r.x, r.y, r.w, r.h, s.editorColors().background, i.size);
            p.stroke(r.x, r.y, r.w, r.h, i.color, 2, i.size);
            break;
        case Mark::highlight:
        case Mark::stroke:
            if (i.mark == Mark::stroke && i.size > 0) r = {r.x + .5f, r.y + .5f, r.w - 1, r.h - 1};
            p.stroke(r.x, r.y, r.w, r.h, i.color, i.mark == Mark::highlight ? 2.f : 1.f, i.size, i.flags != 0);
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
        case Mark::pane: {
            // At 96 DPI an integer-centered stroke splits its ink between two pixels.
            const float inset = p.onePixelPerDip() ? .5f : 0;
            const float divider = r.x + i.size + (i.size < 14 ? inset : -inset);
            p.stroke(r.x + 8 + inset, r.y + 8 + inset, 12 - 2 * inset, 12 - 2 * inset, i.color, 1.3f, 2);
            p.line(divider, r.y + 8 + inset, divider, r.y + 20 - inset, i.color, 1.3f);
            break;
        }
        case Mark::compare: {
            const float offset = p.onePixelPerDip() ? .5f : 0;
            const float weight = 1 + offset;
            for (float y : {r.y - offset, r.y + 3 - offset}) {
                p.line(r.x + 6, y + 15, r.x + 10, y + 10, i.color, weight);
                p.line(r.x + 10, y + 10, r.x + 14, y + 13, i.color, weight);
                p.line(r.x + 14, y + 13, r.x + 18, y + 8, i.color, weight);
            }
            break;
        }
        case Mark::search: {
            const float x = r.x + r.w / 2, y = r.y + r.h / 2;
            p.stroke(x - 5, y - 5, 7, 7, i.color, 1.2f, 4);
            const Point handle[]{{x + 1, y + 1}, {x + 5, y + 5}};
            p.path(handle, i.color, 1.2f, false);
            break;
        }
        case Mark::tft:
            p.tftMark(r.x, r.y, r.w, i.color, (themeColors[1][cyan] & 0xffffff) | (i.color & 0xff000000));
            break;
        case Mark::theme:
            drawTheme(p, i);
            break;
        case Mark::zoom: {
            for (int a : {-1, 1})
                for (int b : {-1, 1}) {
                    const float d = zoom < 0 ? 6.f : 2.f, step = zoom < 0 ? -4.f : 4.f;
                    const float x = r.x + r.w / 2 + a * d, y = r.y + r.h / 2 + b * d;
                    p.line(x, y, x + step * a, y, i.color, 1.5f);
                    p.line(x, y, x, y + step * b, i.color, 1.5f);
                }
            break;
        }
        case Mark::document: {
            const float x = r.x, y = r.y, right = x + r.w, bottom = y + r.h;
            const Point page[]{{x, y}, {right - 3, y}, {right, y + 3}, {right, bottom}, {x, bottom}, {x, y}};
            const Point fold[]{{right - 3, y}, {right - 3, y + 3}, {right, y + 3}};
            p.path(page, i.color, 1.4f, false);
            p.path(fold, i.color, 1.4f, false);
            break;
        }
        case Mark::folder: {
            auto at = [&](double x, double y) { return Point{r.x + x * r.w / 30, r.y + y * r.h / 24}; };
            const Point points[]{at(3, 2),   at(11, 2), at(15, 6), at(27, 6), at(29, 8), at(29, 20),
                                 at(27, 22), at(3, 22), at(1, 20), at(1, 4),  at(3, 2)};
            p.path(points, i.color, 1.5f, false);
            break;
        }
        case Mark::equation:
            drawEquation(p, i);
            break;
        case Mark::downChevron:
        case Mark::leftChevron:
        case Mark::rightChevron: {
            const double x = r.x + r.w / 2, y = r.y + r.h / 2;
            const bool down = i.mark == Mark::downChevron;
            auto vertex = [&](double u, double v) {
                return down ? Point{x + u, y + v} : Point{x + (i.mark == Mark::leftChevron ? -v : v), y + u};
            };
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
bool Studio::hasPress() const {
    return impl->press.has_value() || impl->manipulating();
}
void Studio::cancelPress() {
    impl->press.reset();
    impl->dragging = -1;
    impl->splitting = false;
    impl->touch();
}
bool Studio::dismissMenu() {
    if (impl->menu == Act::none) return false;
    impl->menu = Act::none;
    impl->gateList = {};
    impl->touch();
    return true;
}
void Studio::dismissTransient() {
    impl->keyboardFocus.reset();
    impl->searching = false;
    impl->wheelRemainder = 0;
    impl->gateList = {};
    cancelPress();
    impl->field = Field::none;
    impl->menu = Act::none;
}
void Studio::cancel() {
    guideOpen = false;
    dismissTransient();
}
bool Studio::hover(float x, float y) {
    auto& u = *impl;
    if (x == u.pointerX && y == u.pointerY) return false;
    auto crossed = [&](R r) { return r.contains(x, y) != r.contains(u.pointerX, u.pointerY); };
    bool rebuild = (!savePrompt && guideOpen && crossed(u.guideClose())) ||
                   (!savePrompt && !guideOpen && u.menu == Act::none && std::ranges::any_of(u.rowHover, crossed));
    bool recolor = false;
    for (const auto& t : u.targets) {
        if (savePrompt != (t.act == Act::confirm) || !crossed(t.r)) continue;
        if (t.feedback != Feedback::none) {
            recolor = true;
            continue;
        }
        rebuild = true;
        break;
    }
    const bool plot =
        !savePrompt && !guideOpen && u.menu == Act::none && std::ranges::any_of(u.plots, [&](const PlotArea& a) {
            return a.frame.contains(x, y) || a.frame.contains(u.pointerX, u.pointerY);
        });
    if (!readOnly) {
        bool a = false, b = false;
        if (u.nearestHandle(x, y, a) != u.nearestHandle(u.pointerX, u.pointerY, b) || a != b) rebuild = true;
    }
    if (u.stageReveal.value >= 0 && u.stageReveal.value < 1 && (plot || layout.stage.contains(x, y))) {
        u.stageReveal = {-1};
        rebuild = true;
    }
    u.pointerX = x;
    u.pointerY = y;
    if (recolor && !rebuild && !u.dirty && (!u.moving || u.tintOnly) && !u.manipulating() && !guideOpen &&
        !savePrompt && !dragHover && !u.keyboardFocus && u.field == Field::none && u.menu == Act::none &&
        layout.bar.w) {
        u.tintOnly = true;
        return true;
    }
    rebuild |= recolor;
    if (rebuild && u.dragging < 0) u.dirty = true;
    return rebuild || plot;
}
bool Studio::overSplit(float x, float y) const {
    return impl->accepts(Act::none, x, y) && !impl->overInspector(x, y) && layout.split.contains(x, y);
}
int Studio::Impl::nearestHandle(float x, float y, bool& high) const {
    if (s.readOnly || !accepts(Act::none, x, y) || overInspector(x, y)) return -1;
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
Studio::Impl::FitHit Studio::Impl::fitAt(float x, float y) const {
    if (s.readOnly || !accepts(Act::none, x, y) || overInspector(x, y)) return {};
    FitHit hit;
    hit.index = nearestHandle(x, y, hit.upper);
    if (hit.index >= 0) return hit;
    for (size_t i = 0; i < bands.size(); ++i) {
        const auto& b = bands[i];
        if (!b.shaded || b.samples.empty() || b.left >= b.right || b.left < b.samples.front() ||
            b.right > b.samples.back() || (b.left == b.samples.front() && b.right == b.samples.back()))
            continue;
        if (y >= b.frame.y && y <= b.frame.y + b.frame.h && x > b.screenX(b.left) && x < b.screenX(b.right))
            return {static_cast<int>(i), false, true};
    }
    return {};
}
bool Studio::Impl::accepts(Act act, float x, float y) const {
    if (s.savePrompt) return act == Act::confirm;
    if (s.dragHover) return false;
    if (s.guideOpen) return act == Act::guideTab || act == Act::checkUpdate || act == Act::restartUpdate;
    if (menu != Act::none) {
        if (act == Act::choice) return true;
        if (menu == Act::exports || menu == Act::gate) return false;
        return act == Act::open || act == Act::save || act == Act::exports || act == Act::search;
    }
    if (act == Act::guideTab || act == Act::checkUpdate || act == Act::restartUpdate) return false;
    return !(guideSlide.value > 0 && guideBox.contains(x, y)) &&
           !(inspectorFold.to == 1 && s.layout.inspector.contains(x, y));
}
// A partially covered row remains useful. A cut-off control has no hit or feedback.
R Studio::Impl::exposed(R r, Act act) const {
    if (clippingRail) r.w = std::min(r.w, s.layout.rail.w - r.x);
    const auto panel = s.layout.inspector;
    if (compactInspector && panel.w && r.y >= Tokens::commandH && r.x + r.w > panel.x)
        r.w = act == Act::row || act == Act::toggleTable ? std::max(0.f, panel.x - r.x) : 0;
    return r;
}
bool Studio::Impl::hovered(R r, Act act) const {
    if (inspectorStart == Str::npos) r = exposed(r, act);
    return r.contains(pointerX, pointerY) && accepts(act, pointerX, pointerY);
}
const Target* Studio::Impl::targetAt(float x, float y) const {
    for (const auto& t : targets | std::views::reverse)
        if (t.r.contains(x, y) && accepts(t.act, x, y)) return &t;
    return nullptr;
}
Cursor Studio::cursorAt(Workspace& w, float x, float y) {
    auto& u = *impl;
    if (u.dragging >= 0) return u.wholeRange ? Cursor::sizeAll : Cursor::sizeWE;
    if (u.splitting) return Cursor::sizeNS;
    u.build(w);
    if (overSplit(x, y)) return Cursor::sizeNS;
    if (const auto hit = u.fitAt(x, y); hit.index >= 0) return hit.whole ? Cursor::sizeAll : Cursor::sizeWE;
    if (const auto* t = u.targetAt(x, y)) {
        switch (t->act) {
        case Act::search:
        case Act::edit:
        case Act::bound:
            return Cursor::ibeam;
        case Act::apply:
        case Act::applyLotCi:
        case Act::resetAll:
        case Act::copy:
            return Cursor::hand;
        default:
            return Cursor::arrow;
        }
    }
    return u.canReadout(x, y) && u.samplePlotAt(x, y) ? Cursor::cross : Cursor::arrow;
}
StudioAction Studio::down(Workspace& w, float x, float y, bool doubleClick) {
    auto& u = *impl;
    u.build(w);
    if (u.keyboardFocus) {
        u.keyboardFocus.reset();
        u.touch();
    }
    hover(x, y);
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
    const auto* target = u.targetAt(x, y);
    u.press.reset();
    if (target) u.press.emplace(target->act, target->index);
    if (guideOpen) {
        if (!u.guideBox.contains(x, y) || u.guideClose().contains(x, y))
            guideOpen = false;
        else if (target)
            return u.activate(w, *target);
        u.dirty = true;
        return StudioAction::none;
    }
    if (u.menu != Act::none) {
        if (target) return u.activate(w, *target);
        if ((u.menu == Act::exports && u.promptBox.contains(x, y)) ||
            (u.menu == Act::gate && u.menuBox.contains(x, y)))
            return StudioAction::none;
        dismissMenu();
        return StudioAction::none;
    }
    if (!u.accepts(Act::none, x, y)) return StudioAction::none;
    if (u.overInspector(x, y)) {
        if (target) return u.activate(w, *target);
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
    if (doubleClick && !readOnly) {
        for (const auto& a : u.plots)
            if (a.manualWindow.contains(x, y)) return u.activate(w, {{}, a.resetAct, a.resetIndex});
    }
    if (const auto hit = u.fitAt(x, y); hit.index >= 0) {
        const auto& b = u.bands[static_cast<size_t>(hit.index)];
        u.dragging = hit.index;
        u.dirty = true;
        u.dragStartX = x;
        u.dragStartLeft = b.left;
        u.dragStartRight = b.right;
        u.upper = hit.upper;
        u.wholeRange = hit.whole;
        u.dragMoved = false;
        return StudioAction::none;
    }
    if (target) {
        if (!u.press->onRelease()) return u.activate(w, *target);
        u.touch();
    } else if (u.canReadout(x, y) && u.samplePlotAt(x, y))
        u.press.emplace(Act::none, 0);
    return StudioAction::none;
}
bool Studio::move(Workspace& w, float x, float y) {
    if (savePrompt) return false;
    auto& u = *impl;
    if (!u.manipulating()) return hover(x, y);
    u.pointerX = x;
    u.pointerY = y;
    if (u.splitting) {
        const float ratio =
            std::clamp((y - u.splitOffset - Impl::splitOrigin) / (u.height - Impl::splitOrigin), .32f, .74f);
        if (ratio == u.split) return false;
        u.split = ratio;
        u.touch();
        return true;
    }
    if (u.dragging < 0 || static_cast<size_t>(u.dragging) >= u.bands.size() || (!u.dragMoved && x == u.dragStartX))
        return false;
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
    u.draft = {b.metric, b.branch, b.left, b.right};
    u.preview = u.previewDerived = {};
    for (auto& m : w.previewFit(selected, u.draft).metrics) {
        if (m.branch != b.branch) continue;
        if (m.key == b.metric)
            u.preview = std::move(m);
        else if (m.key == "mu_lin" || m.key == "mu_sat" || m.key == "VA")
            u.previewDerived = std::move(m);
    }
    u.previewLabel = quality(u.preview.r2);
    u.dragMoved = true;
    for (auto& item : u.items) {
        if (!item.metric.empty()) {
            const auto* live = item.metric == u.preview.key          ? &u.preview
                               : item.metric == u.previewDerived.key ? &u.previewDerived
                                                                     : nullptr;
            if (live) {
                item.text = fmt(live->value * displayUnit(item.metric).scale, 3, true);
                if (u.measure.advance(item.text, item.size, item.flags & 1) > item.r.w + .1f) u.touch();
            }
        }
        if (item.mark != Mark::boundText || item.flags / 2 != u.dragging) continue;
        const bool high = (item.flags & 1) != 0;
        if ((high ? previousRight != b.right : previousLeft != b.left) &&
            ((item.inspectorBound && item.size < Tokens::body) ||
             u.measure.advance(boundValue(high ? b.right : b.left) + item.text, item.size, item.inspectorBound) >
                 item.r.w))
            u.touch();
    }
    return true;
}
StudioAction Studio::up(Workspace& w, float x, float y) {
    if (savePrompt) return StudioAction::none;
    auto& u = *impl;
    move(w, x, y);
    const auto origin = u.press;
    u.dirty |= hasPress();
    u.press.reset();
    if (origin && origin->onRelease()) {
        u.build(w);
        const auto* hit = u.targetAt(x, y);
        if (hit && hit->act == origin->act && hit->index == origin->index) return u.activate(w, *hit);
        return StudioAction::none;
    }
    u.splitting = false;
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
    const bool changed =
        u.wholeRange ? b.left != u.dragStartLeft || b.right != u.dragStartRight
                     : x != u.dragStartX && (u.upper ? b.right != u.dragStartRight : b.left != u.dragStartLeft);
    if (!readOnly && changed) w.review(selected, {b.metric, b.branch, b.left, b.right}, message);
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
bool Studio::Impl::navigable(const Target& t) const {
    if (s.savePrompt) return t.act == Act::confirm;
    if (s.guideOpen) return t.r.y >= Tokens::commandH;
    if (menu == Act::gate) return t.act == Act::gate;
    if (menu != Act::none) return t.act == Act::choice;
    if (t.act == Act::gatePrevious || t.act == Act::gateNext) return false;
    if (!accepts(t.act, t.r.x, t.r.y) || !accepts(t.act, t.r.x + t.r.w - .01f, t.r.y + t.r.h - .01f)) return false;
    return t.act != Act::removeRecent && t.act != Act::remove && t.act != Act::legend;
}
void Studio::Impl::drawFocus() {
    if (keyboardFocus) {
        // Hover-only controls can be inserted before the tab stop. Never let
        // a moving pointer redirect a later Enter to a different command.
        float best = INFINITY;
        keyboardFocus.reset();
        for (size_t i = 0; i < targets.size(); ++i) {
            const auto& t = targets[i];
            if (t.act != focusTarget.act || t.index != focusTarget.index || t.series != focusTarget.series ||
                !navigable(t))
                continue;
            const float delta = std::abs(t.r.x - focusTarget.r.x) + std::abs(t.r.y - focusTarget.r.y);
            if (delta < best) {
                best = delta;
                keyboardFocus = i;
            }
        }
    }
    if (!keyboardFocus || menu == Act::gate) return;
    auto r = focusTarget.act == Act::gate ? picker : targets[*keyboardFocus].r;
    const float amount = animate(focus, 1, 120);
    const bool filled =
        focusTarget.act == Act::loadFolder || focusTarget.act == Act::exports ||
        (focusTarget.act == Act::confirm && focusTarget.index == size_t(StudioAction::confirmSave));
    const auto ring = filled ? insetRect(r, {-3, -3, -3, -3}) : insetRect(r, {1, 1, 1, 1});
    add(Mark::highlight, ring, mix(colors[selectedFill], colors[accent], amount), filled ? 8.f : Tokens::pill);
}
StudioAction Studio::key(Workspace& w, unsigned vk, bool ctrl, bool shift) {
    auto& u = *impl;
    if (hasPress() && vk) {
        if (vk == 16 || vk == 17 || vk == 18) return StudioAction::none;
        const bool wasDragging = u.manipulating();
        cancelPress();
        if (vk == 27 && wasDragging) return StudioAction::none;
    }
    // Keep F1 and the workspace shortcuts available as in the other popovers.
    if (u.menu == Act::gate && !savePrompt && !ctrl && vk != 0x70) {
        u.build(w);
        if (u.menu == Act::gate) {
            u.gateKey(vk);
            if (vk != 9) return StudioAction::none;
        }
    }
    if (!ctrl && !u.manipulating() && u.field == Field::none && (vk == 9 || u.keyboardFocus)) {
        u.build(w);
        if (vk == 9) {
            u.searching = false;
            const size_t n = u.targets.size();
            size_t index = u.keyboardFocus.value_or(shift || !n ? 0 : n - 1);
            for (size_t step = 0; step < n; ++step) {
                index = shift ? (index + n - 1) % n : (index + 1) % n;
                if (!u.navigable(u.targets[index])) continue;
                u.keyboardFocus = index;
                u.focusTarget = u.targets[index];
                u.focus = {};
                u.touch();
                return StudioAction::none;
            }
        } else if (u.keyboardFocus && u.focusTarget.act == Act::gate &&
                   (vk == 36 || vk == 35 || vk == 37 || vk == 39 || vk == 13 || vk == 32 || vk == 40)) {
            if (vk == 13 || vk == 32 || vk == 40) return u.activate(w, u.focusTarget);
            u.gateKey(vk);
            return StudioAction::none;
        } else if (u.keyboardFocus && u.focusTarget.act == Act::regime && (vk == 37 || vk == 39)) {
            constexpr size_t count = std::size(regimeOptions);
            const auto next = (u.focusTarget.index + (vk == 37 ? count - 1 : 1)) % count;
            for (size_t i = 0; i < u.targets.size(); ++i) {
                const auto& tab = u.targets[i];
                if (tab.act != Act::regime || tab.index != next) continue;
                u.keyboardFocus = i;
                u.focusTarget = tab;
                return u.activate(w, tab);
            }
        } else if (u.keyboardFocus && (vk == 13 || vk == 32)) {
            const auto target = u.targets[*u.keyboardFocus];
            // Space also posts a printable WM_CHAR. Enter starts text input.
            if (target.act == Act::search && vk == 32) return StudioAction::none;
            if (target.act != Act::regime) u.keyboardFocus.reset();
            u.touch();
            if (target.act == Act::confirm) return static_cast<StudioAction>(target.index);
            return u.activate(w, target);
        }
    }
    if (vk && vk != 16 && vk != 17 && vk != 18 && u.keyboardFocus) {
        u.keyboardFocus.reset();
        u.touch();
    }
    if (savePrompt)
        return vk == 13 ? StudioAction::confirmSave : vk == 27 ? StudioAction::confirmCancel : StudioAction::none;
    u.build(w);
    if (vk == 0x70) { // F1
        if (guideOpen)
            cancel();
        else {
            dismissMenu();
            openGuide();
            if (w.results.empty()) u.selectGuidePage(3);
        }
        return StudioAction::none;
    }
    if (guideOpen) {
        if (vk == 27)
            cancel();
        else if (vk >= '1' && vk <= '4')
            u.selectGuidePage(vk - '1');
        else if (vk == 37)
            u.selectGuidePage((guideTab + 3) % 4);
        else if (vk == 39)
            u.selectGuidePage((guideTab + 1) % 4);
        return StudioAction::none;
    }
    if (ctrl && (vk == '1' || vk == '2')) {
        u.setTab(w, vk == '2');
        return StudioAction::none;
    }
    if (ctrl && (vk == 'F' || vk == 'K') && !w.results.empty()) return u.activate(w, {{}, Act::search, 0});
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
        dismissMenu();
        u.dirty = true;
        if (w.results.empty()) return shift ? StudioAction::loadFiles : StudioAction::loadFolder;
        return shift ? StudioAction::loadFolder : StudioAction::loadFiles;
    }
    if (u.menu != Act::none) {
        if (u.menu == Act::exports && ctrl && (vk == 'C' || vk == 'E')) {
            cancel();
            return vk == 'C' ? StudioAction::copy : StudioAction::bundle;
        }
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
        if (vk == 0xdb || vk == 0xdd)
            return u.activate(w, {{}, vk == 0xdb ? Act::toggleRail : Act::toggleInspector, 0});
        if ((vk == 'Z' || vk == 'F') && (u.zoom >= 0 || u.plots.size() == 2 || (tlm && !u.plots.empty())))
            return u.activate(
                w, {{},
                    Act::zoom,
                    tlm || (u.plots.size() == 2 && u.plots[1].frame.contains(u.pointerX, u.pointerY)) ? 1u : 0u});
        if (vk == 27) {
            if (u.overlayOpen)
                u.overlayOpen = false;
            else
                u.zoom = -1;
        }
    }
    if (vk == '1' || vk == '2') u.setTab(w, vk == '2');
    if (vk == 27) {
        cancel();
        return StudioAction::none;
    }
    if ((vk == 33 || vk == 34) && u.field == Field::none) {
        const float direction = vk == 33 ? -1.f : 1.f;
        if (w.results.empty()) {
            u.railScroll += int(direction) * u.railCapacity;
            u.touch();
        } else if (layout.inspector.w)
            u.scrollInspector(direction * u.inspectorPage);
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
    if ((vk == 'A' || vk == 'B') && u.transferActive(w)) {
        size_t i = (u.branchIndex / 2) * 2 + (vk == 'B');
        if (i < u.branches.size()) u.activate(w, {{}, Act::branch, i});
    }
    return StudioAction::none;
}
void Studio::wheel(Workspace& w, float x, float y, int delta, unsigned lines) {
    auto& u = *impl;
    if (u.manipulating()) return;
    hover(x, y);
    if (savePrompt || !delta || !lines) return;
    u.build(w);
    if (!guideOpen && u.menu == Act::none && !u.accepts(Act::none, x, y)) return;
    if (u.menu == Act::gate ||
        (!guideOpen && u.menu == Act::none && u.field == Field::none && u.branches.size() > 1 &&
         (u.picker.contains(x, y) || (u.keyboardFocus && u.focusTarget.act == Act::gate)))) {
        u.gateWheel(delta);
        return;
    }
    u.gateList.remainder = 0;
    if (u.menu != Act::none) return;
    // The guide can scroll continuously. Row-based views retain sub-row input
    // in wheel units, without carrying a fraction from one view to another.
    if (guideOpen) {
        const float distance = lines == ~0u ? u.height - 152 : 16.f * lines;
        u.guideScroll = std::clamp(u.guideScroll - distance * delta / 120, 0.f, u.guideScrollMax);
        u.touch();
    } else if (layout.inspector.contains(x, y)) {
        const float distance = lines == ~0u ? u.inspectorPage : 16.f * lines;
        u.scrollInspector(-distance * delta / 120);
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
        } else if (layout.rail.contains(x, y))
            scroll(u.railScroll, u.railCapacity);
        else if (layout.drawer.contains(x, y))
            scroll(u.tableScroll, u.tableCapacity);
    }
}
} // namespace px
