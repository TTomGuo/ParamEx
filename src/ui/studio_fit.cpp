#include "studio_impl.h"

namespace px {
using namespace ui;
R ui::itemRect(const R& r, BoxOffset b, bool right) {
    return {r.x + (right ? r.w - b.x - b.w : b.x), r.y + b.y, float(b.w), float(b.h)};
}
R ui::insetRect(const R& r, BoxOffset m) {
    return {r.x + m.x, r.y + m.y, r.w - m.x - m.w, r.h - m.y - m.h};
}
void Studio::Impl::stage(Workspace& w) {
    // Refill the previous frame's sample and point buffers in plot order.
    traceCount = bandCount = 0;
    const R bar = s.layout.bar;
    box(bar, surface);
    line(bar.x, 46, width, 46, edge);
    float right = width - 12;
    const bool available = s.selected < w.results.size();
    for (auto act : {Act::exports, Act::save}) {
        const bool exp = act == Act::exports;
        const R cell{right - (exp ? 76 : 62), 9, exp ? 76.f : 62.f, 28};
        button(cell, exp ? "Export" : "Save", act, {12, Chevron::down, exp});
        if (menu == act) menuBox = cell;
        right = cell.x - 6;
    }
    if (!s.updateVersion.empty()) {
        const auto title = middle(measure, "Restart · v" + s.updateVersion, 105, 11, true);
        const float wButton = measure.advance(title, 11, true) + 12;
        button({right - wButton, 9, wButton, 28}, title, Act::restartUpdate, {.size = 11, .active = true});
        right -= wButton + 6;
    }
    if (!available) {
        centerText({bar.x + 14, 0, 280, 46}, s.tlm ? "No TLM groups" : "No I–V devices", {16, primary, true});
        return;
    }
    auto& res = w.results[s.selected];
    const bool tr = res.family == "Transfer", out = res.family == "Output";
    Str br = branches.empty() ? Str{} : branches[tr ? branchIndex : gate];
    if (!res.source.empty()) {
        compactButton({right - 62, 9, 62, 28}, res.excluded ? "Include" : "Exclude", s.readOnly ? Act::none : Act::exclude);
        right -= 68;
    }
    const float start = bar.x + 12;
    const float hero = std::min(right - start - (tr ? (branches.size() > 2 ? 384 : 316) : 312), bar.w * .32f);
    const Str name = s.tlm && res.source.empty() ? res.substrate : res.device;
    Text condition = branchName(res.conditionFor(br));
    if (s.tlm && res.source.empty()) {
        for (const auto& c : curvesFor(res, "RtotW"))
            if (c.branch == br) {
                condition = std::to_string(c.points.size()) + " lengths · " + condition;
                break;
            }
    }
    const float pill = measure.advance(condition, 11, true) + 16;
    const float nameW = measure.advance(name, 16, true);
    const bool stack = !condition.empty() && nameW + 12 + pill > hero;
    const float availableName = stack || condition.empty() ? hero : hero - 12 - pill;
    centerText({start, 0, availableName, stack ? 25.f : 46.f}, middle(measure, name, availableName, 16, true),
               {16, primary, true});
    float x = start + std::min(nameW, availableName) + 12, y = 9;
    if (!condition.empty()) {
        R bias{stack ? start : x, stack ? 24.f : 12.f, std::min(pill, hero), stack ? 19.f : 22.f};
        box(bias, mat, Tokens::pill);
        centerText(bias, middle(measure, condition, bias.w - 10, 11, true), {11, muted, true, 1});
        x = stack ? start + hero + 12 : x + pill + 12;
    }
    if (!s.tlm && (tr || out)) {
        const auto device = devices[activeDevice];
        const Str companion = tr ? "Output" : "Transfer";
        for (size_t i = device.first; i < device.end; ++i) {
            if (w.results[i].family != companion) continue;
            ivSwitch(x, y, Act::ivView, tr ? s.selected : i, out ? s.selected : i, tr);
            x += 130;
            break;
        }
    }
    if ((tr && !branches.empty()) || s.tlm) {
        const float step = tr ? 55.f : 84.f;
        const size_t forward = branchIndex / 2 * 2;
        const bool hasReverse = forward + 1 < branches.size(), hasBoth = branches.size() > 1;
        const int visibleCount = tr ? 1 + hasReverse + hasBoth : 2;
        box({x, y, step * visibleCount + 4, Tokens::controlH}, raised, Tokens::card);
        auto choice = [&](Str title, size_t index, bool active) {
            segment({x + 2, y + 2, step, 24}, title, tr ? Act::branch : Act::sweep, index, active);
            x += step;
        };
        if (tr) {
            choice("Forward", forward, !both && branchIndex == forward);
            if (hasReverse) choice("Reverse", forward + 1, !both && branchIndex != forward);
            if (hasBoth) choice("Both", branches.size(), both);
        } else {
            choice("Selected V_{GS}", 0, !sweep);
            choice("V_{GS} Sweep", 1, sweep);
        }
        x += 14;
        if (tr && branches.size() > 2) {
            const auto title = "Pair " + std::to_string(branchIndex / 2 + 1);
            const float pairW = std::max(62.f, measure.advance(title, Tokens::small, true) + 28);
            compactButton({x, y, pairW, Tokens::controlH}, title, Act::branch,
                          ((branchIndex / 2 + 1) * 2) % branches.size(), Chevron::right);
        }
        if (s.tlm && !branches.empty()) {
            centerText({x, y, 108, 14}, branchName(br), {Tokens::caption, muted});
            scrub = {x, y + 13, 76, 15};
            line(x, y + 19, x + 76, y + 19, edge, 3);
            add(Mark::dot, {x + 76.f * gate / std::max<size_t>(1, branches.size() - 1), y + 19, 0, 0},
                colors[accent], 4);
        }
    } else if (out) {
        Text gateName = branchName(br);
        R buttonRect{x, y, std::min(right - x, std::max(100.f, measure.advance(gateName, 12, true) + 30)), 28};
        button(buttonRect, middle(measure, gateName, buttonRect.w - 20, 12, true), Act::gate, {.chevron = Chevron::right});
    }
    R body = insetRect(s.layout.stage, {12, 8, 12, 0});
    const bool linear = findMetric(res, "gm_max", br) != nullptr;
    const char* const transfer[]{"VT", linear ? "mu_lin" : "mu_sat", linear ? "r_lin" : "r_sat", "SS", "Ion/Ioff", "DeltaVT"};
    constexpr const char *output[]{"gds", "ro", "VA", "g_ohmic", "Ron"},
        *contacts[]{"RcW", "Rsh", "2Rc", "LT", "mu0"};
    const std::span<const char* const> keys = s.tlm ? std::span(contacts) : out ? std::span(output) :
                                                  std::span<const char* const>(transfer);
    const Text pair = pairName(branchIndex);
    if (!res.analysis.curves.empty() && (!s.tlm || res.source.empty())) {
        const float pitch = (body.w + 8) / keys.size();
        const float pad = pitch < 135 ? 8.f : 12.f;
        R tile{body.x, body.y, pitch - 8, 58};
        for (Str key : keys) {
            const auto* m = findMetric(res, key, key == "DeltaVT" ? Str(pair) : br);
            const bool main = key == "mu_sat" || key == "mu_lin" || key == "gds" || key == "RcW";
            plate(tile, surface, edge, Tokens::card);
            if (main) box({tile.x + 5, tile.y, tile.w - 10, 2}, accent, 1);
            R top{tile.x + pad, tile.y + 5, tile.w - 2 * pad, 19};
            const auto title = metricName(key);
            centerText(top, title, {12, muted, true});
            if (m) {
                const bool warn = m->status == "Warn" || m->status == "Err";
                Text tag = warn ? "Warn" : m->manual ? "Manual" : std::isfinite(m->r2) ? quality(m->r2) : main ? "Auto" : "";
                const float room = top.w - measure.advance(title, 12, true) - 4;
                if (!tag.empty() && measure.advance(tag, 10, true) <= room)
                    centerText(top, tag, {10, warn ? warnInk : shade, true, 2});
            }
            double number = m ? m->value : missing;
            Str unit = metricUnit(key);
            if (key == "gds" || key == "g_ohmic") { number *= 1e6; unit = "µS"; }
            if (key == "ro") { number *= 1e-6; unit = "MΩ"; }
            if (key == "Ron") { number *= 1e-3; unit = "kΩ"; }
            if (!std::isfinite(number)) unit = {};
            const Text value = fmt(number, 3, true);
            const float size = pitch < 135 ? 16.f : 17.f;
            const float valueW = measure.advance(value, size, true);
            const float unitW = unit.empty() ? 0 : measure.advance(unit, 11) + 5;
            const float scale = std::min(1.f, (top.w - 1) / (valueW + unitW));
            const float used = measure.advance(value, size * scale, true);
            R bottom{top.x, tile.y + 23, used, 29};
            const auto baseline = centerText(bottom, value, {size * scale, primary, true});
            if (!unit.empty())
                baselineText({top.x + used + 5 * scale, bottom.y, unitW * scale, bottom.h}, baseline, unit, {11 * scale, muted});
            tile.x += pitch;
        }
        body = insetRect(body, {0, 66, 0, 0});
    }
    inspect(res, body);
}
void Studio::Impl::dropdown() {
    if (menu == Act::none) return;
    struct Entry { Str title, shortcut; StudioAction action; };
    constexpr Entry open[]{{"Open files or session…", "Ctrl+O", StudioAction::loadFiles},
                           {"Open folder…", "Ctrl+Shift+O", StudioAction::loadFolder}};
    constexpr Entry save[]{{"Save", "Ctrl+S", StudioAction::save}, {"Save As…", "Ctrl+Shift+S", StudioAction::saveAs}};
    constexpr Entry exports[]{{"Export Bundle", {}, StudioAction::bundle}, {"Export Workbook (.xlsx)", {}, StudioAction::xlsx},
                              {"Export Results (.csv)", {}, StudioAction::csv}};
    const std::span<const Entry> entries = menu == Act::open ? std::span<const Entry>(open) :
                                           menu == Act::save ? std::span<const Entry>(save) : std::span<const Entry>(exports);
    R r = menuBox;
    r.w = std::min(width, menu == Act::open ? 242.f : 202.f);
    r.x = std::clamp(menu == Act::open ? r.x : r.x + menuBox.w - r.w, 0.f, width - r.w);
    r.y += r.h + 3;
    r.h = float(entries.size()) * 26 + 6;
    plate(r, surface, edge, Tokens::control);
    for (size_t i = 0; i < entries.size(); ++i) {
        R a{r.x + 3, r.y + 3 + i * 26, r.w - 6, 26};
        if (a.contains(pointerX, pointerY)) box(a, raised, Tokens::pill);
        auto baseline = centerText(insetRect(a, {7, 0, 4, 0}), entries[i].title, {Tokens::body, primary});
        if (!entries[i].shortcut.empty())
            baselineText(insetRect(a, {0, 0, 7, 0}), baseline, entries[i].shortcut, {Tokens::small, muted, false, 2});
        hit(a, Act::choice, size_t(entries[i].action));
    }
}
} // namespace px
