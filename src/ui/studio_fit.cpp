#include "studio_impl.h"

namespace px {
using namespace ui;
R ui::itemRect(const R& r, BoxOffset b, bool right) {
    return {r.x + (right ? r.w - b.x - b.w : b.x), r.y + b.y, float(b.w), float(b.h)};
}
R ui::insetRect(const R& r, BoxOffset m) {
    return {r.x + m.x, r.y + m.y, r.w - m.x - m.w, r.h - m.y - m.h};
}
double Studio::Impl::currentValue(const Metric* metric, bool activeRow) const {
    if (!metric) return missing;
    if (activeRow && dragging >= 0 && dragMoved && metric->branch == draft.branch) {
        if (metric->key == preview.key) return preview.value;
        if (metric->key == previewDerived.key) return previewDerived.value;
    }
    return metric->value;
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
    if (!res.analysis.curves.empty() && (!s.tlm || res.source.empty())) {
        constexpr short stripH = 34;
        instrumentStrip(res, {body.x, body.y, body.w, stripH});
        body = insetRect(body, {0, stripH, 0, 0});
        line(body.x, body.y, body.x + body.w, body.y, edge);
    }
    inspect(res, body);
}
void Studio::Impl::instrumentStrip(const Result& res, R r) {
    const bool tr = res.family == "Transfer";
    const Str br = branches.empty() ? Str{} : branches[tr ? branchIndex : gate];
    const bool linear = tr && findMetric(res, "gm_max", br);
    struct FieldSpec {
        Str key;
        bool divider = false;
    };
    const FieldSpec transfer[]{
        {"VT"},           {linear ? "mu_lin" : "mu_sat"}, {linear ? "r_lin" : "r_sat"}, {"SS", true}, {"Ion/Ioff"},
        {"DeltaVT", true}};
    constexpr FieldSpec output[]{{"gds"}, {"ro"}, {"VA"}, {"g_ohmic", true}, {"Ron"}};
    constexpr FieldSpec contacts[]{{"RcW"}, {"2Rc"}, {"Rsh", true}, {"LT"}, {"mu0", true}};
    using Fields = std::span<const FieldSpec>;
    const Fields fields = s.tlm ? Fields(contacts) : tr ? Fields(transfer) : Fields(output);
    const Text pair = pairName(branchIndex);
    constexpr float smallSize = 10.5f, valueSize = 12.5f;
    struct Reading {
        const Metric* metric;
        Str label, unit;
        Text value;
        Ink ink;
    } readings[std::size(transfer)];
    // Budget space for the actual glyphs. Group boundaries get a double gap.
    float content = 0, gaps = float(fields.size() - 1), available = r.w - 24;
    for (size_t i = 0; i < fields.size(); ++i) {
        const auto [key, divider] = fields[i];
        const auto* m = findMetric(res, key, key == "DeltaVT" ? Str(pair) : br);
        const auto [unit, factor] = displayUnit(key);
        const double number = currentValue(m, true) * factor;
        auto& a = readings[i];
        a = {m, metricName(key), std::isfinite(number) ? unit : Str{}, fmt(number, 3, true),
             m && m->status == "Err"    ? errorInk
             : m && m->status == "Warn" ? warnInk
                                        : muted};
        if (a.ink != muted) available -= 10;
        content += measure.advance(a.label, smallSize, true) + 5 + measure.advance(a.value, valueSize, true);
        if (!a.unit.empty()) content += 3 + measure.advance(a.unit, smallSize);
        if (divider) ++gaps;
    }
    const float gap = std::clamp((available - content) / gaps, 8.f, 36.f);
    const float scale = std::clamp(available / (content + gap * gaps), 0.f, 1.f);
    if (!scale) return;
    float x = r.x + 12;
    const auto lineBox = measure.layout("0", valueSize * scale, true);
    const float baseline = centeredLine(r, lineBox).y + lineBox.baseline;
    auto run = [&](Str text, float size, Ink ink, bool bold) {
        const float w = measure.advance(text, size * scale, bold);
        baselineText({x, r.y, w, r.h}, baseline, text, {size * scale, ink, bold});
        x += w;
    };
    for (size_t i = 0; i < fields.size(); ++i) {
        const auto& a = readings[i];
        if (i) x += gap * scale;
        if (fields[i].divider) {
            const float rule = std::floor(x) + .5f;
            line(rule, r.y + 9, rule, r.y + r.h - 9, grid);
            x += gap * scale;
        }
        if (a.ink != muted) {
            add(Mark::dot, {x + 3, r.y + r.h / 2}, colors[a.ink], 3);
            x += 10;
        }
        run(a.label, smallSize, a.ink, true);
        x += 5 * scale;
        run(a.value, valueSize, primary, true);
        if (a.metric) items.back().metric = fields[i].key;
        if (!a.unit.empty()) {
            x += 3 * scale;
            run(a.unit, smallSize, muted, false);
        }
    }
}
void Studio::Impl::dropdown() {
    if (menu == Act::none) return;
    if (menu == Act::gate) return gateMenu();
    struct Entry {
        Str title, shortcut;
        StudioAction action = StudioAction::none;
    };
    constexpr Entry open[]{{"Open files or session…", "Ctrl+O", StudioAction::loadFiles},
                           {"Open folder…", "Ctrl+Shift+O", StudioAction::loadFolder}};
    constexpr Entry save[]{{"Save", "Ctrl+S", StudioAction::save},
                           {"Save As…", "Ctrl+Shift+S", StudioAction::saveAs}};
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
    const std::span<const Entry> entries =
        menu == Act::open ? std::span<const Entry>(open) : std::span<const Entry>(save);
    R r = menuBox;
    r.w = std::min(width, menu == Act::open ? 242.f : 202.f);
    r.x = std::clamp(r.x, 0.f, width - r.w);
    r.y += r.h + 3;
    const bool clear = menu == Act::open && s.layout.bar.h;
    r.h = float(entries.size() + clear) * 26 + 6;
    if (r.y + r.h > height) r.y = menuBox.y - r.h - 4;
    r.y -= 8 * (1 - opacity);
    floating(r);
    if (clear) {
        R a{r.x + 3, r.y + r.h - 29, r.w - 6, 26};
        if (hovered(a, Act::choice)) box(a, errorFill, Tokens::pill);
        centerText(insetRect(a, {7, 0, 4, 0}), "Clear lot", {12, errorInk});
        hit(a, Act::choice, size_t(StudioAction::clear));
    }
    for (size_t i = 0; i < entries.size(); ++i) {
        R a{r.x + 3, r.y + 3 + i * 26, r.w - 6, 26};
        if (hovered(a, Act::choice)) box(a, raised, Tokens::pill);
        auto baseline = centerText(insetRect(a, {7, 0, 4, 0}), entries[i].title, {Tokens::body, primary});
        if (!entries[i].shortcut.empty())
            baselineText(insetRect(a, {0, 0, 7, 0}), baseline, entries[i].shortcut,
                         {Tokens::small, muted, false, 2});
        hit(a, Act::choice, size_t(entries[i].action));
    }
    fadeItems(first, opacity);
}
void Studio::Impl::fadeItems(size_t first, float opacity) {
    if (opacity == 0)
        items.resize(first);
    else if (opacity < 1) {
        for (auto& item : std::span(items).subspan(first)) item.color = fade(item.color, opacity);
    }
}
} // namespace px
