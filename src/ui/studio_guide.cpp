#include "studio_impl.h"
#include "guide_latex.h"
#include "core/version.h"

namespace px {
using namespace ui;
namespace {
struct SpecRow {
    Str key, value, detail{};
};
constexpr SpecRow specs[][6]{{{"Required", "V_{GS}, I_{D}"},
                              {"Optional", "I_{G} (leakage), V_{DS}"},
                              {"Mobility", "W, L, C_{ox}"},
                              {"Saturation", "Half-window slope shift ≤ 10%"},
                              {"Swing", "≥ 1 dec (R² ≥ 0.99)", "≥ 0.3 dec (R² ≥ 0.90, Warn)"},
                              {"Manual", "Drag handles to resize", "Double-click window to reset"}},
                             {{"Required", "V_{DS}, I_{D}"},
                              {"Gate steps", "V_{GS} column or fixed bias"},
                              {"Ohmic", "Lowest 30% of |V_{DS}|, ≤ 0.2 V"},
                              {"Saturation", "Top 30% of |V_{DS}| (≥ 3 voltages)"},
                              {"Polarities", "+V_{DS} and −V_{DS} fit separately"},
                              {"Manual", "Drag handles to resize", "Double-click window to reset"}},
                             {{"Required", "I_{D}, V_{DS}, W, L"},
                              {"Optional", "I_{S}, I_{G} (leakage)"},
                              {"Lengths", "≥ 3 distinct lengths", "Positive slope, R² ≥ 0.98"},
                              {"Length L", "Metadata or inline edit", "Folder / name (L50, 50um)"},
                              {"Mobility", "Adjacent gate steps", "Shared positive C_{ox}"},
                              {"Reset", "Clears active gate override only"}}};
struct Shortcut {
    Str key, alternate, action;
};
constexpr Shortcut navigation[]{{"Ctrl+F", "Ctrl+K", "Filter FETs or TLM arrays"},
                                {"J", "K", "Next or previous device"},
                                {"1", "2", "FET or TLM workspace (when both are present; also Ctrl+1 / Ctrl+2)"},
                                {"[", "]", "Toggle navigator or inspector"},
                                {"F1", "?", "Toggle the guide. Use 1–4 or ← and → to change pages."},
                                {"Esc", {}, "Close the guide or cancel an edit"}};
constexpr Shortcut analysis[]{{"A", "B", "Forward or Backward sweep"},
                              {"F", "Z", "Focus a plot or restore the workspace"},
                              {"C", {}, "Compare Transfer devices"},
                              {"←", "→", "Step through branches in the gate picker"},
                              {"Enter", "↓", "Open the gate list when the picker has focus"},
                              {"X", {}, "Exclude or include the selected device"},
                              {"T", {}, "Switch between light and dark themes"},
                              {"Double-click", {}, "Reset a fit window or the summary split"}};
constexpr Shortcut files[]{{"Ctrl+O", "Ctrl+Shift+O", "Open files or a folder"},
                           {"Ctrl+S", "Ctrl+Shift+S", "Save or Save As"},
                           {"Ctrl+C", {}, "Copy the Lot Summary as TSV"},
                           {"Ctrl+E", {}, "Export the complete bundle"}};
} // namespace

void Studio::Impl::drawEquation(Painter& painter, const Item& item) {
    const auto& row = latex::rows[item.flags];
    const R box = item.r;
    const float scale = item.size;
    if (scale <= 0) return;
    const float x = box.x + (box.w - row.w * scale) / 2;
    const float y = box.y + (box.h - row.h * scale) / 2;
    painter.glyphs(x, y, scale, item.color, latex::paths, latex::offsets,
                   std::span(latex::placements).subspan(row.firstGlyph, row.glyphCount));
    for (auto rule : std::span(latex::rules).subspan(row.firstRule, row.ruleCount))
        painter.fill(x + rule.x * scale, y + rule.y * scale, rule.w * scale, rule.h * scale, item.color);
}

void Studio::Impl::guide() {
    constexpr float top = Tokens::commandH;
    if (s.guideOpen) std::erase_if(targets, [](const Target& t) { return t.r.y >= top; });
    const auto firstTarget = targets.size();
    const float w = guideBox.w;
    const float left = guideBox.x + 28, span = w - 56, right = left + span;
    sidePanel(guideBox, true);

    const float titleW = measure.advance("Technical Guide", 18, true);
    centerText({left, top, titleW, 56}, "Technical Guide", {18, primary, true});
    const R version{left + titleW + 10, top + 17, 56, 22};
    box(version, raised, 11);
    centerText(version, Text("v").append(appVersion), {11, muted, true, 1});
    const R close = guideClose();
    if (hovered(close, Act::guideTab)) plate(close, raised, edge, Tokens::control);
    add(Mark::close, close, colors[muted]);

    const size_t page = s.guideTab;
    constexpr Str tabs[]{"Transfer", "Output", "TLM", "Shortcuts"};
    box({left, top + 60, span, 34}, raised, Tokens::control);
    const float tabW = (span - 6) / 4;
    beginSegments(guidePill, left + 3);
    for (size_t i = 0; i < std::size(tabs); ++i)
        segment({left + 3 + tabW * i, top + 63, tabW, 28}, tabs[i], Act::guideTab, i, page == i);

    const float footer = height - 48;
    const R body{left, top + 104, span, footer - top - 104};
    add(Mark::clip, body);
    const float opacity = animate(guideFade, 1, 140);
    if (opacity < 1) guideBody(body, previousPage, true);
    guideBody(body, page, false);
    add(Mark::endClip, {});
    if (guideScrollMax > 0) {
        const float thumb = body.h * body.h / (body.h + guideScrollMax);
        box({right + 12, body.y + guideOffset.value / guideScrollMax * (body.h - thumb), 3, thumb}, edge, 1.5f);
    }

    line(guideBox.x, footer, width, footer, edge);
    centerText({left, footer, 200, 48}, Text("ParamEx v").append(appVersion), {12, muted, true});
    constexpr const char* statuses[]{"Check for updates", "Checking…", "Up to date", "Check failed · Retry",
                                     "App folder read-only · Retry"};
    const auto title = s.updateVersion.empty() ? Text(statuses[static_cast<size_t>(s.updateState)])
                                               : "Restart to v" + s.updateVersion;
    const auto update = !s.updateVersion.empty()                ? Act::restartUpdate
                        : s.updateState == UpdateView::checking ? Act::none
                                                                : Act::checkUpdate;
    compactButton({right - 164, footer + 9, 164, 30}, middle(measure, title, 154, 11, true), update);
    if (!s.guideOpen) targets.resize(firstTarget);
}

void Studio::Impl::guideBody(R body, size_t page, bool outgoing) {
    const float left = body.x, span = body.w, right = left + span;
    const size_t first = items.size();
    float y = body.y;
    auto heading = [&](Str title) {
        if (y != body.y) {
            y += 14;
            line(left, y, right, y, edge);
            y += 8;
        }
        centerText({left, y, span, 30}, title, {14, primary, true});
        y += 30;
    };
    if (page < 3) {
        heading("Inputs & Rules");
        const float column = span / 2;
        const float rulesTop = y;
        for (int i = 0; i < 6; i += 2) {
            const float h = specs[page][i].detail.empty() && specs[page][i + 1].detail.empty() ? 36.f : 50.f;
            if (i) line(left, y, right, y, grid);
            for (int j = 0; j < 2; ++j) {
                const auto& spec = specs[page][i + j];
                const float x = left + j * column + 10;
                centerText({x, y, 82, h}, spec.key, {12, shade, true});
                const float offset = spec.detail.empty() ? 0.f : 9.f;
                centerText({x + 84, y - offset, column - 104, h}, spec.value, {12, primary});
                if (offset) centerText({x + 84, y + offset, column - 104, h}, spec.detail, {12, primary});
            }
            y += h;
        }
        line(left + column, rulesTop, left + column, y, grid);
    } else {
        auto group = [&](Str title, std::span<const Shortcut> keys) {
            heading(title);
            for (const auto& row : keys) {
                float x = left;
                for (Str key : {row.key, row.alternate}) {
                    if (key.empty()) continue;
                    const float keyW = std::max(26.f, measure.advance(key, 11, true) + 16);
                    const R chip{x, y + 4, keyW, 22};
                    plate(chip, raised, edge, 5);
                    centerText(chip, key, {11, primary, true, 1});
                    x += keyW + 6;
                }
                centerText({left + 174, y, span - 174, 30}, row.action, {12, primary});
                y += 30;
            }
        };
        group("Navigation", navigation);
        group("Analysis & Views", analysis);
        group("Files & Export", files);
    }

    auto formula = [&](Str title, Str note, int firstRow, int count = 1) {
        heading(title);
        centerText({left, y, span, 18}, note, {12, muted});
        y += 28;
        const auto rows = std::span(latex::rows).subspan(firstRow, count);
        float scale = 1.79f / latex::units;
        for (const auto& row : rows) scale = std::min(scale, (span - 40) / row.w);
        float bandH = 28 + (count - 1) * 12.f;
        for (const auto& row : rows) bandH += std::ceil(row.h * scale);
        box({left, y, span, bandH}, raised, 8);
        float rowY = y + 14;
        for (int i = 0; i < count; ++i) {
            const float h = std::ceil(rows[i].h * scale);
            add(Mark::equation, {left, rowY, span, h}, colors[primary], scale, firstRow + i);
            rowY += h + 12;
        }
        y += bandH;
    };
    if (page == 0) {
        formula("Threshold & Mobility", "In the linear fit, use − for n-channel and + for p-channel devices.", 0,
                2);
        formula("Choi Reliability (%)", "I_{0} is |I_{D}| at V_{GS} = 0. V_{pk} is the gate bias at peak |I_{D}|.",
                10);
        formula("Subthreshold Swing & Hysteresis",
                "Hysteresis compares gate voltages at matched currents where the sweeps overlap.", 2, 2);
        formula("Gate Capacitance", "Dielectric layers in series determine the gate capacitance per unit area.",
                4);
    } else if (page == 1) {
        formula("Low-Field Ohmic Conductance", "The low-bias fit requires a positive slope.", 5);
        formula("High-Field Saturation & Early Voltage", "A zero slope leaves the Early voltage V_{A} undefined.",
                6);
    } else if (page == 2) {
        formula("Width-Normalized Length Fit", "Use µm for channel length L and Ω·cm for R_{tot}·W.", 7, 2);
        formula("Intrinsic Mobility", "Adjacent gate steps must share the same positive gate capacitance.", 9);
    } else {
        formula("Summary Statistics", "Average repeats per device. Dispersion requires at least two devices.", 11);
        constexpr SpecRow rules[]{{"Ratio CoV %", "µ_{lin}, µ_{sat}, µ_{0}, SS, K, I_{on}, R_{c}·W, R_{sh}"},
                                  {"Log GSD", "I_{off}, I_{on}/I_{off}"},
                                  {"Offset SD", "V_{TH}, V_{on}, ΔV_{TH}, r, Output"},
                                  {"Supported Files", ".csv · .tsv · .txt · .dat · .xlsx · .paramex"}};
        y += 10;
        for (const auto& row : rules) {
            line(left, y, right, y, grid);
            centerText({left, y, 160, 34}, row.key, {12, shade, true});
            centerText({left + 174, y, span - 174, 34}, row.value, {12, primary});
            y += 34;
        }
    }
    // Measure and position the same stream, including on resize at the end of a page.
    float offset = previousOffset;
    if (!outgoing) {
        guideScrollMax = std::max(0.f, y + 20 - (body.y + body.h));
        guideScroll = std::clamp(guideScroll, 0.f, guideScrollMax);
        if (guideOffset.value > guideScrollMax) guideOffset = {-1};
        offset = animate(guideOffset, guideScroll, 140);
    }
    for (size_t i = first; i < items.size(); ++i) {
        auto& item = items[i];
        item.r.y -= offset;
        if (item.mark == Mark::line) item.r.h -= offset;
    }
    fadeItems(first, outgoing ? 1 - guideFade.value : guideFade.value);
}

void Studio::Impl::savePrompt() {
    targets.clear();
    const auto first = items.size();
    const float opacity = animate(modal, 1, 160);
    box({0, 0, width, height}, scrim);
    const float w = std::min(400.f, width - 48.f), h = 152.f;
    promptBox = {(width - w) / 2, (height - h) / 2 + 6 * (1 - opacity), w, h};
    const auto r = promptBox;
    constexpr float pad = 24, buttonHeight = 30, gap = 8;
    floating(r, 12, Elevation::modal);
    centerText({r.x + pad, r.y + pad, w - 2 * pad, 20}, "Save changes?", {Tokens::brand, primary, true});
    centerText({r.x + pad, r.y + pad + 24, w - 2 * pad, 20}, "Your current session has unsaved changes.",
               {Tokens::body, muted});

    // Lay out from the right edge in reverse visual order.
    using enum StudioAction;
    struct Button {
        Str label;
        float width;
        StudioAction action;
    };
    constexpr Button buttons[]{
        {"Save", 76, confirmSave}, {"Discard", 82, confirmDiscard}, {"Cancel", 76, confirmCancel}};
    float right = r.x + w - pad;
    for (const auto& button : buttons) {
        const R cell{right - button.width, r.y + h - pad - buttonHeight, button.width, buttonHeight};
        const bool over = hovered(cell, Act::confirm);
        const bool save = button.action == confirmSave, discard = button.action == confirmDiscard;
        if (save) {
            elevate(cell, Tokens::control);
            box(cell, over ? actionHover : actionFill, Tokens::control);
        } else
            plate(cell, over ? (discard ? errorFill : raised) : surface, over && discard ? errorInk : edge,
                  Tokens::control);
        centerText(cell, button.label, {Tokens::body, save ? actionInk : discard ? rose : primary, save, 1});
        hit(cell, Act::confirm, static_cast<size_t>(button.action));
        right = cell.x - gap;
    }
    fadeItems(first, opacity);
}
} // namespace px
