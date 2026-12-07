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
    if (s.selected >= w.results.size()) return;
    R r = s.layout.stage;
    line(r.x, r.y + 44, r.x + r.w, r.y + 44, edge);
    R body = insetRect(r, {18, 54, 18, 1});
    auto& res = w.results[s.selected];
    inspect(res, body);
    float x = body.x, y = r.y + 8;
    bool tr = res.family == "Transfer", out = res.family == "Output";
    if (!s.tlm && (tr || out)) {
        const auto device = devices[activeDevice];
        const Str companion = tr ? "Output" : "Transfer";
        for (size_t i = device.first; i < device.end; ++i) {
            if (w.results[i].family != companion) continue;
            box({x, y, 122, Tokens::controlH}, raised, Tokens::card);
            segment({x + 2, y + 2, 60, 24}, "Transfer", Act::ivView, tr ? s.selected : i, tr);
            segment({x + 62, y + 2, 58, 24}, "Output", Act::ivView, out ? s.selected : i, out);
            x += 130;
            break;
        }
    }
    Str br = branches.empty() ? Str{} : branches[tr ? branchIndex : gate];
    if (tr && branches.empty()) return;
    if (tr || s.tlm) {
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
            x += pairW + 6;
        }
        if (s.tlm && !branches.empty()) {
            centerText({x, y, 108, 14}, branchName(br), {Tokens::caption, muted});
            scrub = {x, y + 13, 76, 15};
            line(x, y + 19, x + 76, y + 19, edge, 3);
            add(Mark::dot, {x + 76.f * gate / std::max<size_t>(1, branches.size() - 1), y + 19, 0, 0},
                colors[accent], 4);
            x += 112;
        }
    } else if (out) {
        Text name = branchName(br);
        R buttonRect{x, y, std::max(100.f, measure.advance(name, 12, true) + 30), 28};
        button(buttonRect, name, Act::gate, {.chevron = Chevron::right});
        x += buttonRect.w + 12;
    }
    float right = body.x + body.w;
    const bool linear = findMetric(res, "gm_max", br) != nullptr;
    const char* const transfer[]{"VT", linear ? "mu_lin" : "mu_sat", linear ? "r_lin" : "r_sat", "SS", "Ion/Ioff", "DeltaVT"};
    constexpr const char *output[]{"gds", "ro", "VA", "g_ohmic", "Ron"},
        *contacts[]{"RcW", "Rsh", "2Rc", "LT", "mu0"};
    const std::span<const char* const> keys = s.tlm ? std::span(contacts) : out ? std::span(output) :
                                                  std::span<const char* const>(transfer);
    const Text pair = pairName(branchIndex);
    for (Str key : keys) {
        auto* m = findMetric(res, key, key == "DeltaVT" ? Str(pair) : br);
        if (!m) continue;
        Text text = Text(metricName(key)) + "  " + fmt(m->value, 3, true);
        Str unit = std::isfinite(m->value) ? metricUnit(key) : Str{};
        if (!unit.empty()) text.append(unit == "%" ? "" : " ").append(unit);
        float space = measure.advance(text, 11, true) + 18;
        if (x + space > right) break;
        centerText({x, y, space, Tokens::controlH}, text, {Tokens::small, primary, true});
        x += space;
    }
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
    plate(r, white, edge, Tokens::control);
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
