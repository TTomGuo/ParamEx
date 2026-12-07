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
        constexpr const char* digits[] = {"⁰", "¹", "²", "³", "⁴", "⁵", "⁶", "⁷", "⁸", "⁹"};
        for (char c : std::to_string(exp)) suffix += c == '-' ? "⁻" : digits[c - '0'];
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
void Studio::Impl::geometry(const Workspace& w) {
    const float left = w.results.empty() ? 0.f : std::clamp(std::round(width / 5), 240.f, 300.f);
    const float usable = height - 48, stageH = w.results.empty() ? usable : 44 + std::round((usable - 44) * .54f);
    const float paramH = inspectorHeight(w);
    s.layout = {{0, 0, width, 48},
                {0, 48, left, usable - paramH},
                {left, 48, width - left, stageH},
                {0, height - paramH, left, paramH},
                {left, 48 + stageH, width - left, usable - stageH}};
}
void Studio::resize(float w, float h) {
    if (w != impl->width || h != impl->height) {
        impl->dragging = -1;
        impl->scrubbing = false;
        impl->width = w;
        impl->height = h;
        impl->dirty = true;
    }
}
void Studio::resetWorkspace(Workspace& w) {
    cancel();
    impl->folded.clear();
    impl->railScroll = impl->tableScroll = 0;
    impl->lastSelected = Str::npos;
    impl->lastTableRow = -1;
    impl->select(0);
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
        add(Mark::text, r, style.color, style.size, (style.bold ? 1 : 0) | (style.alignment << 2), value);
}
void Studio::Impl::hit(R r, Act a, size_t i) {
    if (a != Act::none) targets.push_back({r, a, i});
}
void Studio::Impl::button(R r, Str title, Act act, ButtonStyle style, size_t index) {
    const bool enabled = act != Act::none;
    const bool over = enabled && r.contains(pointerX, pointerY);
    const bool destructive = over && act == Act::clear;
    Color ink = colors[destructive ? errorInk : (over || style.expanded) ? shade : primary];
    if (!enabled) {
        box(r, mat, Tokens::control);
        add(Mark::stroke, r, 0xe6eef2, Tokens::control);
        ink = 0x5c000f30;
    } else if (style.active) {
        box(r, over ? (pressed ? deep : shade) : accent, Tokens::control);
        ink = colors[white];
    } else {
        plate(r, destructive ? errorFill : over ? selectedFill : white,
              destructive ? errorInk : edge, Tokens::control);
    }
    const bool hasChevron = style.chevron != Chevron::none;
    const short rightInset = hasChevron ? 16 : 4;
    centerText(insetRect(r, {4, 0, rightInset, 0}), title, {style.size, ink, true, 1});
    if (hasChevron)
        add(style.chevron == Chevron::down ? Mark::downChevron : Mark::rightChevron,
            {r.x + r.w - rightInset, r.y, 12, r.h}, ink);
    hit(r, act, index);
}
void Studio::Impl::segment(R r, Str title, Act act, size_t index, bool active) {
    if (active) box(r, white, Tokens::control);
    centerText(r, title,
          {Tokens::body, active || r.contains(pointerX, pointerY) ? primary : muted, active, 1});
    hit(r, act, index);
}
void Studio::Impl::badge(R r, State state, Str title) {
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
    r.w = std::min(r.w, desired);
    box(r, pill.fill, Tokens::pill);
    R text = insetRect(r, {4, 0, 3, 0});
    centerText(text, middle(measure, title, text.w, 10, true), {10, pill.ink, true, desired > r.w ? 0 : 1});
}
R Target::editorRect() const {
    if (valueInset > 0) return {r.x + valueInset, r.y + 3, r.w - valueInset - 6, r.h - 6};
    return act == Act::bound ? r : insetRect(r, {2, 2, 2, 2});
}
void Studio::Impl::setField(Field f, R r, Text value) {
    field = f;
    s.editRect = r;
    s.editValue = std::move(value);
}
void Studio::Impl::change() {
    branchIndex = gate = 0;
    menu = Act::none;
    field = Field::none;
    dragging = -1;
    touch();
}
void Studio::Impl::select(size_t row) {
    s.selected = row;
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
// RGB tokens use an optional nonzero alpha byte.
const Color Studio::Impl::colors[inkCount] = {
    0xf3f7f9, 0xedf2f5, 0xdde7ec, 0xeef3f6, 0x000f30, 0x9e000f30, 0x003cff, 0x38b0cbff, 0xa51e56,
    0x5b59b3, 0xffffff, 0x001163, 0x0023a4, 0x737c8c, 0x144f47,   0xf4f8fa, 0x38b0cbff,
    0xb7d1cb, 0x002e28, 0xefdbb6, 0x654900, 0xf8b5c6, 0x680031, 0xebf1f4};
void Studio::Impl::build(Workspace& w) {
    if (!dirty) return;
    items.clear();
    targets.clear();
    traces.clear();
    bands.clear();
    scrub = {};
    lists(w);
    if (w.results.empty()) stackOpen = false;
    geometry(w);
    box({0, 0, width, height}, white);
    header(w);
    rail(w);
    if (w.results.empty()) welcome();
    else stage(w);
    inspector(w);
    const int oldScroll = tableScroll;
    auto marks = items.size(), hits = targets.size();
    drawer(w);
    if (tableScroll != oldScroll) {
        items.resize(marks);
        targets.resize(hits);
        drawer(w);
    }
    lastSelected = s.selected;
    if (s.layout.rail.w) line(s.layout.rail.w, 48, s.layout.rail.w, height, edge);
    if (field != Field::none) {
        bool bound = field == Field::lower || field == Field::upper;
        auto index = bound ? boundIndex * 2 + (field == Field::upper) : static_cast<size_t>(field);
        for (const auto& target : targets)
            if (target.act == (bound ? Act::bound : Act::edit) && target.index == index &&
                (bound || target.series == editLayer)) {
                s.editRect = target.editorRect();
                add(Mark::focus, s.editRect, colors[accent], bound ? Tokens::pill : Tokens::control);
                break;
            }
    }
    dropdown();
    if (s.guideOpen) guide();
    if (s.dragHover && !w.results.empty()) dropOverlay();
    if (s.savePrompt) savePrompt();
    dirty = false;
}
void Studio::paint(Painter& p, Workspace& w) {
    impl->build(w);
    impl->present(p);
}
std::optional<Point> Studio::Impl::thresholdIntercept(int bandIndex) const {
    const auto& b = bands[static_cast<size_t>(bandIndex)];
    const bool editing = dragMoved && dragging == bandIndex;
    const double vt = editing ? preview.value : b.value;
    if (!std::isfinite(vt) || !(b.lo <= vt && vt <= b.hi && b.yLo <= 0 && 0 <= b.yHi)) return std::nullopt;
    const auto r = b.frame;
    return Point{b.screenX(vt), r.y + r.h - float(-b.yLo / (b.yHi - b.yLo)) * r.h};
}
void Studio::Impl::present(Painter& p) {
    for (auto& i : items) {
        auto r = i.r;
        switch (i.mark) {
        case Mark::fill:
            p.fill(r.x, r.y, r.w, r.h, i.color, i.size);
            break;
        case Mark::focus:
            p.fill(r.x, r.y, r.w, r.h, colors[white], i.size);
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
        case Mark::tft:
            p.tftMark(r.x, r.y, r.w);
            break;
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
            // Lower bound hugs the arrow from the left; the upper bound carries the unit.
            p.text(r.x, r.y, r.w, r.h, value + i.text, i.size, i.color, false, (i.flags & 1) ? 0 : 2);
            break;
        }
        case Mark::window: {
            auto& b = bands[static_cast<size_t>(i.flags)];
            float left = b.screenX(b.left), right = b.screenX(b.right);
            if (i.color && right > left) p.fill(left, r.y, right - left, r.h, i.color);
            auto handle = [&](float x) {
                p.line(x, r.y, x, r.y + r.h, colors[accent], 1.4f);
                p.fill(x - 2.5f, r.y + r.h / 2 - 14, 5, 28, colors[accent], 2.5f);
            };
            handle(left);
            if (right != left) handle(right);
            break;
        }
        case Mark::fitText: {
            bool editing = dragMoved && dragging == i.flags;
            p.text(r.x, r.y, r.w, r.h, editing ? Str(previewLabel) : Str(i.text), i.size, i.color, false, 2);
            break;
        }
        case Mark::fit: {
            auto& b = bands[static_cast<size_t>(i.flags)];
            bool editing = dragMoved && dragging == i.flags;
            double slope = editing ? preview.slope : b.slope,
                   intercept = editing ? preview.intercept : b.intercept;
            if (!std::isfinite(slope) || (editing && !std::isfinite(preview.value))) break;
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
            Point path[] = {{b.screenX(lo), y(lo)}, {b.screenX(hi), y(hi)}, {}};
            size_t count = 2;
            if (b.absX && b.lo < 0 && b.hi > 0) {
                path[2] = path[1];
                path[1] = {r.x - r.w * b.lo / (b.hi - b.lo), y(0)};
                count = 3;
            }
            p.path({path, count}, i.color, 1.6f, true);
            break;
        }
        case Mark::fitDot:
            if (auto dot = thresholdIntercept(i.flags)) p.dot(float(dot->x), float(dot->y), i.size, i.color);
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
    impl->pressed = false;
    impl->dragging = -1;
    impl->field = Field::none;
    impl->scrubbing = false;
    impl->menu = Act::none;
    impl->dirty = true;
}
void Studio::cancel() {
    guideOpen = false;
    dismissTransient();
}
bool Studio::hover(float x, float y) {
    auto& u = *impl;
    auto crossed = [&](R r) { return r.contains(x, y) != r.contains(u.pointerX, u.pointerY); };
    bool changed = (!savePrompt && guideOpen && crossed(u.guideClose())) ||
        std::ranges::any_of(u.targets, [&](const Target& t) {
            return (savePrompt == (t.act == Act::confirm)) && crossed(t.r);
        });
    u.pointerX = x;
    u.pointerY = y;
    if (changed && u.dragging < 0) u.dirty = true;
    return changed;
}
StudioAction Studio::down(Workspace& w, float x, float y) {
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
    u.pressed = true;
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
            if ((t->act == Act::choice || t->act == Act::open || t->act == Act::save || t->act == Act::exports) && t->r.contains(x, y))
                return u.activate(w, *t);
        u.menu = Act::none;
        u.dirty = true;
        return StudioAction::none;
    }
    if (u.scrub.contains(x, y)) {
        u.scrubbing = true;
        return move(w, x, y);
    }
    float best = 8;
    int chosen = -1;
    bool high = false;
    for (size_t i = 0; i < u.bands.size(); ++i) {
        auto& b = u.bands[i];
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
StudioAction Studio::move(Workspace& w, float x, float) {
    if (savePrompt) return StudioAction::none;
    auto& u = *impl;
    if (u.scrubbing && !u.branches.empty()) {
        auto n = static_cast<size_t>(std::lround(std::clamp((x - u.scrub.x) / u.scrub.w, 0.f, 1.f) *
                                                 static_cast<float>(u.branches.size() - 1)));
        if (u.gate != n) {
            u.gate = n;
            u.dirty = true;
        }
        return StudioAction::none;
    }
    if (u.dragging < 0 || static_cast<size_t>(u.dragging) >= u.bands.size() ||
        (!u.dragMoved && x == u.dragStartX)) return StudioAction::none;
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
    if (previousLeft != b.left || previousRight != b.right) {
        u.draft = {b.metric, b.branch, b.left, b.right, {}};
        u.preview = w.previewFit(selected, u.draft);
        u.previewLabel = quality(u.preview.r2);
        u.dragMoved = true;
        for (const auto& item : u.items) {
            if (item.mark != Mark::boundText || item.flags / 2 != u.dragging) continue;
            const bool high = (item.flags & 1) != 0;
            if ((high ? previousRight != b.right : previousLeft != b.left) &&
                u.measure.layout(boundValue(high ? b.right : b.left) + item.text, item.size, false).advance > item.r.w)
                u.touch();
        }
    }
    return StudioAction::none;
}
StudioAction Studio::up(Workspace& w, float x, float y) {
    if (savePrompt) return StudioAction::none;
    auto& u = *impl;
    move(w, x, y);
    u.dirty |= u.pressed;
    u.pressed = false;
    u.scrubbing = false;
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
StudioAction Studio::key(Workspace& w, unsigned vk, bool ctrl, bool shift) {
    if (savePrompt) return vk == 13 ? StudioAction::confirmSave
                         : vk == 27 ? StudioAction::confirmCancel : StudioAction::none;
    auto& u = *impl;
    if (vk && (u.dragging >= 0 || u.scrubbing)) cancel();
    u.build(w);
    if (guideOpen) {
        if (vk == 27) cancel();
        if (vk == '1') guideTab = 0;
        else if (vk == '2') guideTab = 2;
        else if (vk == 37) guideTab = (guideTab + 2) % 3;
        else if (vk == 39) guideTab = (guideTab + 1) % 3;
        else return StudioAction::none;
        u.guideScroll = 0;
        u.dirty = true;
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
        if (vk == 'S' && w.hasDocument()) return shift ? StudioAction::saveAs : StudioAction::save;
        if (vk == 'E' && !w.results.empty()) return StudioAction::bundle;
        return StudioAction::none;
    }
    if (vk >= '1' && vk <= '2') {
        u.setTab(w, vk - '1');
    }
    if (vk == 27) {
        cancel();
        return StudioAction::none;
    }
    if (w.results.empty()) return StudioAction::none;
    if (!u.devices.empty() && (vk == 'J' || vk == 40 || vk == 'K' || vk == 38)) {
        bool next = vk == 'J' || vk == 40;
        size_t d = next             ? std::min(u.activeDevice + 1, u.devices.size() - 1)
                   : u.activeDevice ? u.activeDevice - 1
                                    : 0;
        u.selectDevice(w, u.devices[d].first);
    }
    if ((vk == 'F' || vk == 'B') && selected < w.results.size() && w.results[selected].family == "Transfer") {
        size_t i = (u.branchIndex / 2) * 2 + (vk == 'B');
        if (i < u.branches.size()) {
            u.both = false;
            u.branchIndex = i;
            u.dirty = true;
        }
    }
    return StudioAction::none;
}
void Studio::wheel(Workspace& w, float x, float y, int n) {
    if (savePrompt) return;
    auto& u = *impl;
    u.build(w);
    if (!n || u.menu != Act::none) return;
    if (guideOpen)
        u.guideScroll = std::clamp(u.guideScroll - 36.f * n, 0.f, u.guideScrollMax);
    else if (layout.rail.contains(x, y))
        u.railScroll -= n * 2;
    else if (layout.drawer.contains(x, y))
        u.tableScroll -= n * 2;
    else
        return;
    u.dirty = true;
}
} // namespace px
