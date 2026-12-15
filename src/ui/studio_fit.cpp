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
    R body = s.layout.stage;
    box(body, surface);
    if (s.selected >= w.results.size()) {
        centerText(body, s.tlm ? "No TLM arrays" : "No FET devices", {16, primary, true, 1});
        return;
    }
    auto& res = w.results[s.selected];
    const bool tr = res.family == "Transfer", out = res.family == "Output";
    Str br = branches.empty() ? Str{} : branches[tr ? branchIndex : gate];
    const bool linear = findMetric(res, "gm_max", br) != nullptr;
    const char* const transfer[]{"VT", linear ? "mu_lin" : "mu_sat", linear ? "r_lin" : "r_sat", "SS", "Ion/Ioff", "DeltaVT"};
    constexpr const char *output[]{"gds", "ro", "VA", "g_ohmic", "Ron"},
        *contacts[]{"RcW", "Rsh", "2Rc", "LT", "mu0"};
    const std::span<const char* const> keys = s.tlm ? std::span(contacts) : out ? std::span(output) :
                                                  std::span<const char* const>(transfer);
    const Text pair = pairName(branchIndex);
    if (!res.analysis.curves.empty() && (!s.tlm || res.source.empty())) {
        const float pitch = body.w / keys.size();
        const float pad = pitch < 135 ? 8.f : 12.f;
        R tile{body.x, body.y, pitch, 68};
        for (Str key : keys) {
            const auto* m = findMetric(res, key, key == "DeltaVT" ? Str(pair) : br);
            const bool main = key == "mu_sat" || key == "mu_lin" || key == "gds" || key == "RcW";
            if (tr || out) {
                const auto region = fitRegion(key);
                hoverBox(insetRect(tile, {4, 4, 4, 4}), Act::kpi, size_t((tile.x - body.x) / pitch + .5f),
                         highlight == region, true);
                hit(tile, Act::kpi, size_t(region));
            }
            if (tile.x > body.x) line(tile.x, tile.y, tile.x, tile.y + tile.h, edge);
            R top{tile.x + pad, tile.y + 8, tile.w - 2 * pad, 21};
            const auto title = metricName(key);
            centerText(top, title, {11, muted, true});
            if (m) {
                const bool warn = m->status == "Warn" || m->status == "Err";
                Text tag = warn ? "Warn" : std::isfinite(m->r2) ? quality(m->r2) : m->manual ? "Manual" : main ? "Auto" : "";
                const float room = top.w - measure.advance(title, 11, true) - 5;
                if (!tag.empty() && room > 8) {
                    float len = measure.advance(tag, 11);
                    if (len + 10 > room) len = 0;
                    add(Mark::dot, {top.x + top.w - len - 6, top.y + 11}, colors[warn ? warnInk : okInk], 2.5f);
                    if (len) centerText(top, tag, {11, muted, false, 2});
                }
            }
            double number = m ? m->value : missing;
            if (dragging >= 0 && dragMoved && m && m->branch == draft.branch) {
                if (m->key == preview.key) number = preview.value;
                if (m->key == previewDerived.key) number = previewDerived.value;
            }
            Str unit = metricUnit(key);
            if (key == "gds" || key == "g_ohmic") { number *= 1e6; unit = "µS"; }
            if (key == "ro") { number *= 1e-6; unit = "MΩ"; }
            if (key == "Ron") { number *= 1e-3; unit = "kΩ"; }
            if (!std::isfinite(number)) unit = {};
            const Text value = fmt(number, 3, true);
            const float size = pitch < 110 ? 15.f : 19.f;
            const float valueW = measure.advance(value, size, true);
            if (valueW + measure.advance(unit, 11) + 6 > top.w) unit = {};
            const float unitW = unit.empty() ? 0 : measure.advance(unit, 11) + 5;
            const float scale = std::min(1.f, (top.w - 1) / (valueW + unitW));
            const float used = measure.advance(value, size * scale, true);
            R bottom{top.x, tile.y + 30, used, 29};
            const auto baseline = centerText(bottom, value, {size * scale, primary, true});
            if (m) items.back().metric = key;
            if (!unit.empty())
                baselineText({top.x + used + 5 * scale, bottom.y, unitW * scale, bottom.h}, baseline, unit, {11 * scale, muted});
            tile.x += pitch;
        }
        body = insetRect(body, {0, 68, 0, 0});
        line(body.x, body.y, body.x + body.w, body.y, edge);
    }
    inspect(res, body);
}
void Studio::Impl::dropdown() {
    if (menu == Act::none) return;
    struct Entry { Str title, shortcut; StudioAction action = StudioAction::none; };
    static_assert(size_t(Regime::auto_) == 0 && size_t(Regime::sat) == 1 && size_t(Regime::lin) == 2);
    constexpr Entry regimes[]{{"Auto", {}}, {"Sat", {}}, {"Lin", {}}};
    constexpr Entry open[]{{"Open files or session…", "Ctrl+O", StudioAction::loadFiles},
                           {"Open folder…", "Ctrl+Shift+O", StudioAction::loadFolder}};
    constexpr Entry save[]{{"Save", "Ctrl+S", StudioAction::save}, {"Save As…", "Ctrl+Shift+S", StudioAction::saveAs}};
    const float opacity = animate(popover, 1, 160);
    const auto first = items.size();
    if (menu == Act::exports) {
        constexpr Entry exports[]{{"Plot image", "PNG · 300 DPI", StudioAction::png},
                                  {"Vector plot", "SVG", StudioAction::svg},
                                  {"Copy lot summary", "Ctrl+C", StudioAction::copy},
                                  {"Lot summary", "TSV", StudioAction::tsv},
                                  {"Replayable session", ".paramex", StudioAction::session},
                                  {"Export bundle", "Ctrl+E", StudioAction::bundle},
                                  {"Workbook", "XLSX", StudioAction::xlsx},
                                  {"Results", "CSV", StudioAction::csv}};
        targets.clear();
        box({0, 0, width, height}, scrim);
        constexpr float rowH = 36, cardH = 76 + rowH * std::size(exports);
        promptBox = {(width - 388) / 2, (height - cardH) / 2 + 8 * (opacity - 1), 388, cardH};
        const auto card = promptBox;
        floating(card, 12, Elevation::modal);
        centerText(itemRect(card, {24, 0, 240, 56}), "Export", {18, primary, true});
        line(card.x + 16, card.y + 54, card.x + card.w - 16, card.y + 54, edge);
        R row{card.x + 12, card.y + 62, card.w - 24, rowH};
        for (const auto& entry : exports) {
            hoverBox(row, Act::choice, size_t(entry.action));
            const auto baseline = centerText(insetRect(row, {12, 0, 128, 0}), entry.title, {13, primary, true});
            baselineText(insetRect(row, {220, 0, 12, 0}), baseline, entry.shortcut, {12, muted, false, 2});
            hit(row, Act::choice, size_t(entry.action));
            row.y += rowH;
        }
        const R close = itemRect(card, {16, 14, 28, 28}, true);
        hoverBox(close, Act::choice);
        add(Mark::close, close, colors[muted]);
        hit(close, Act::choice, size_t(StudioAction::none));
        fadeItems(first, opacity);
        return;
    }
    const std::span<const Entry> entries = menu == Act::open ? std::span<const Entry>(open) :
                                           menu == Act::regime ? std::span<const Entry>(regimes) :
                                           std::span<const Entry>(save);
    R r = menuBox;
    r.w = std::min(width, menu == Act::open ? 242.f : menu == Act::regime ? menuBox.w : 202.f);
    r.x = std::clamp(menu == Act::open ? r.x : r.x + menuBox.w - r.w, 0.f, width - r.w);
    r.y += r.h + 3;
    const bool clear = menu == Act::open && s.layout.bar.h;
    r.h = float(entries.size() + clear) * 26 + 6;
    if (r.y + r.h > height) r.y = menuBox.y - r.h - 4;
    r.y -= 8 * (1 - opacity);
    floating(r);
    if (clear) {
        R a{r.x + 3, r.y + r.h - 29, r.w - 6, 26};
        centerText(insetRect(a, {7, 0, 4, 0}), "Clear lot", {12, errorInk});
        hit(a, Act::choice, size_t(StudioAction::clear));
    }
    for (size_t i = 0; i < entries.size(); ++i) {
        R a{r.x + 3, r.y + 3 + i * 26, r.w - 6, 26};
        if (a.contains(pointerX, pointerY)) box(a, raised, Tokens::pill);
        auto baseline = centerText(insetRect(a, {7, 0, 4, 0}), entries[i].title, {Tokens::body, primary});
        if (!entries[i].shortcut.empty())
            baselineText(insetRect(a, {0, 0, 7, 0}), baseline, entries[i].shortcut, {Tokens::small, muted, false, 2});
        hit(a, Act::choice, menu == Act::regime ? i : size_t(entries[i].action));
    }
    fadeItems(first, opacity);
}
void Studio::Impl::fadeItems(size_t first, float opacity) {
    if (opacity == 0) items.resize(first);
    else if (opacity < 1) {
        for (size_t i = first; i < items.size(); ++i) {
            auto& color = items[i].color;
            const unsigned alpha = color >> 24 ? color >> 24 : 255;
            color = (color & 0xffffff) | (std::max(1u, unsigned(alpha * opacity)) << 24);
        }
    }
}
} // namespace px
