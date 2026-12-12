#include "studio_impl.h"
#include "guide_latex.h"
#include "core/version.h"

namespace px {
using namespace ui;
namespace {
struct SpecRow {
    Str key, value;
};
constexpr SpecRow specs[][6]{
    {{"Required", "V_{GS}, I_{D}"},
     {"Optional", "I_{G} (leakage), V_{DS}"},
     {"Mobility", "W, L, C_{ox}"},
     {"Saturation", "Half-window slope shift ≤ 10%"},
     {"Swing", "≥ 1 dec (R² ≥ 0.99)\n≥ 0.3 dec (R² ≥ 0.90, Warn)"},
     {"Manual", "Drag handles to resize\nDouble-click window to reset"}},
    {{"Required", "V_{DS}, I_{D}"},
     {"Gate steps", "V_{GS} column or fixed bias"},
     {"Ohmic", "Lowest 30% of |V_{DS}|, ≤ 0.2 V"},
     {"Saturation", "Top 30% of |V_{DS}| (≥ 3 voltages)"},
     {"Polarities", "+V_{DS} and −V_{DS} fit separately"},
     {"Manual", "Drag handles to resize\nDouble-click window to reset"}},
    {{"Required", "I_{D}, V_{DS}, W, L"},
     {"Optional", "I_{S}, I_{G} (leakage)"},
     {"Lengths", "≥ 3 distinct lengths\nPositive slope, R² ≥ 0.98"},
     {"Length L", "Metadata or inline edit\nFolder / name (L50, 50um)"},
     {"Mobility", "Adjacent gate steps\nShared positive C_{ox}"},
     {"Reset", "Clears active gate override only"}}
};
constexpr Str shortcuts[][2]{
    {"1 / 2", "I–V / TLM workspace"}, {"J / K", "Next / previous device"},
    {"F / B", "Forward / reverse branch"}, {"X", "Exclude / include device"},
    {"Z", "Zoom plot / restore pair"}, {"T", "Light / dark theme"},
    {"Ctrl+C", "Copy table (TSV)"}, {"Ctrl+O / Shift+O", "Open files / folder"},
    {"Ctrl+S / Shift+S", "Save / Save As"}, {"Ctrl+E", "Export bundle"},
    {"Double-click", "Reset manual window / split"}, {"? / Esc", "Guide / cancel"}
};

Text wrap(DirectWriteMeasurer& measure, Str words, float width, float& height, float size = Tokens::body) {
    Text out;
    unsigned lines = 0;
    for (size_t pos = 0; pos <= words.size();) {
        const size_t nl = words.find('\n', pos);
        const Str line = words.substr(pos, nl - pos);
        if (lines) out += '\n';
        ++lines;
        size_t start = 0;
        for (size_t end = line.find(' '); end != Str::npos; end = line.find(' ', end + 1)) {
            const size_t next = line.find(' ', end + 1);
            if (measure.advance(line.substr(start, next - start), size) <= width) continue;
            out += line.substr(start, end - start);
            out += '\n';
            start = end + 1;
            ++lines;
        }
        out += line.substr(start);
        if (nl == Str::npos) break;
        pos = nl + 1;
    }
    height = lines * (size * 1.35f) + 4;
    return out;
}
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
    targets.clear(); // Only controls on the modal guide can receive input.
    box({0, 0, width, height}, scrim);
    const float w = std::min(920.f, width - 64), h = std::min(600.f, height - 56);
    guideBox = {(width - w) / 2, (height - h) / 2, w, h};
    const auto r = guideBox;
    const float left = r.x + 212, right = r.x + w - 24;
    plate(r, surface, edge, Tokens::card);
    box({r.x, r.y, 188, h}, railBg, Tokens::card);
    add(Mark::tft, {r.x + 18, r.y + 20, 28, 28});
    centerText({r.x + 54, r.y + 14, 120, 24}, "ParamEx", {15, white, true});
    centerText({r.x + 54, r.y + 35, 120, 16}, Text("v").append(appVersion), {11, white});
    const size_t page = s.guideTab;
    constexpr Str sections[]{"I–V", "TLM", "Reference"};
    for (size_t i = 0; i < std::size(sections); ++i) {
        const R nav{r.x + 12, r.y + 82 + i * 41, 164, 36};
        const bool active = i == 0 ? page < 2 : page == i + 1;
        if (active || nav.contains(pointerX, pointerY))
            box(nav, active ? actionFill : railPanel, Tokens::control);
        centerText(insetRect(nav, {12, 0, 6, 0}), sections[i], {13, white, active});
        hit(nav, Act::guideSection, i);
    }
    centerText({left, r.y, 158, 54}, "Technical Guide", {19, primary, true});
    if (page < 2)
        ivSwitch(left + 174, r.y + (54 - Tokens::controlH) / 2, Act::guideTab, 0, 1, page == 0);
    const R close = guideClose();
    constexpr const char* statuses[]{"Check for updates", "Checking…", "Up to date", "Check failed · Retry",
                                     "App folder read-only · Retry"};
    const auto title = s.updateVersion.empty()
        ? Text(statuses[static_cast<size_t>(s.updateState)]) : "Restart to v" + s.updateVersion;
    const auto update = !s.updateVersion.empty() ? Act::restartUpdate
                      : s.updateState == UpdateView::checking ? Act::none : Act::checkUpdate;
    colors = themeColors[1];
    compactButton({r.x + 12, r.y + h - 46, 164, 30}, middle(measure, title, 154, 11, true), update);
    colors = themeColors[s.dark];
    if (close.contains(pointerX, pointerY)) plate(close, raised, edge, Tokens::control);
    add(Mark::close, close, colors[muted]);
    line(left, r.y + 54, right, r.y + 54, edge);

    const bool reference = page == 3;
    const float leftWidth = reference ? 288.f : 254.f;
    const float col = left + leftWidth + 20;
    constexpr float keyW = 72, valX = keyW + 8;
    Text paragraphs[6];
    float rowHeights[6]{};
    constexpr float shortcutHeight = 38;
    float leftHeight = 30;
    if (reference) {
        leftHeight += std::size(shortcuts) * shortcutHeight;
    } else {
        for (size_t i = 0; i < 6; ++i) {
            paragraphs[i] = wrap(measure, specs[page][i].value, leftWidth - valX, rowHeights[i], Tokens::small);
            leftHeight += std::max(24.f, rowHeights[i]) + 16;
        }
    }
    constexpr float bodyY = 64;
    const R body{left, r.y + bodyY, right - left, h - bodyY - 16};
    constexpr float heights[]{515, 286, 306, 344};
    const float cardHeight = heights[page];
    guideScrollMax = std::max(0.f, std::max(cardHeight, leftHeight) - body.h);
    guideScroll = std::clamp(guideScroll, 0.f, guideScrollMax);
    add(Mark::clip, body);
    const float top = body.y - guideScroll;
    centerText({left, top, leftWidth, 22}, reference ? "Shortcuts" : "Inputs & Rules", {Tokens::title, primary, true});
    float y = top + 34;
    if (reference) {
        for (const auto& row : shortcuts) {
            centerText({left, y, 100, shortcutHeight}, row[0], {Tokens::body, shade, true});
            centerText({left + 108, y, leftWidth - 108, shortcutHeight}, row[1], {Tokens::body, primary});
            y += shortcutHeight;
        }
    } else {
        centerText({col, top, right - col, 22}, "Extraction Equations", {Tokens::title, primary, true});
        for (size_t i = 0; i < 6; ++i) {
            const float rh = std::max(24.f, rowHeights[i]);
            label({left, y, keyW, 20}, specs[page][i].key, {Tokens::small, shade, true});
            label({left + valX, y, leftWidth - valX, rh}, paragraphs[i], {Tokens::small, primary});
            y += rh + 16;
            if (i + 1 < 6) line(left, y - 9, left + leftWidth, y - 9, grid);
        }
    }

    auto card = [&](float offset, float cardH, Str title, Str note, int firstRow, int rows) {
        const R frame{col, top + offset, right - col, cardH};
        const float x = col + 14, inner = frame.w - 28;
        box(frame, mat, Tokens::card);
        border(frame, edge, Tokens::card);
        centerText({x, frame.y, inner, 28}, title, {Tokens::title, shade, true});
        if (!note.empty())
            centerText({x, frame.y + cardH - 24, inner, 20}, note, {Tokens::body, muted});
        const float rowHeight = (cardH - 28 - (note.empty() ? 8 : 24)) / rows;
        float scale = 1.38f / latex::units;
        for (const auto& row : std::span(latex::rows).subspan(firstRow, rows))
            scale = std::min({scale, inner / row.w, (rowHeight - 6) / row.h});
        for (int i = 0; i < rows; ++i)
            add(Mark::equation, {x, frame.y + 31 + i * rowHeight, inner, rowHeight - 6},
                colors[primary], scale, firstRow + i);
    };
    if (page == 0) {
        card(30, 140, "Threshold & Mobility (Sat / Lin)",
             "Linear V_{TH} uses − for n-channel and + for p-channel.", 0, 2);
        card(178, 101, "Choi Reliability (%)",
             "I_{0} is |I_{D}| at V_{GS} = 0. V_{pk} is the gate bias at peak |I_{D}|.", 10, 1);
        card(287, 134, "Subthreshold Swing & Hysteresis",
             "Hysteresis matches currents where sweeps overlap.", 2, 2);
        card(429, 86, "Gate Capacitance", {}, 4, 1);
    } else if (page == 1) {
        card(30, 120, "Low-Field Ohmic Conductance", "Requires a positive slope.", 5, 1);
        card(160, 126, "High-Field Saturation & Early Voltage",
             "Zero slope leaves V_{A} undefined.", 6, 1);
    } else if (page == 2) {
        card(30, 156, "Width-Normalized Length Fit", "Use µm for L and Ω·cm for R_{tot}·W.", 7, 2);
        card(196, 110, "Intrinsic Mobility", {}, 9, 1);
    } else {
        card(0, 122, "Summary Statistics", "Repeats averaged per device; spread needs n ≥ 2.", 11, 1);
        constexpr Str rules[][2]{
            {"Ratio (CoV %)", "µ_{lin}, µ_{sat}, µ_{0}, SS, K, I_{on}, R_{c}·W, R_{sh}"},
            {"Log (GSD)", "I_{off}, I_{on}/I_{off}"},
            {"Offset (SD)", "V_{TH}, V_{on}, ΔV_{TH}, r, Output"}
        };
        y = top + 134;
        for (const auto& row : rules) {
            centerText({col, y, 96, 38}, row[0], {Tokens::body, shade, true});
            centerText({col + 104, y, right - col - 104, 38}, row[1], {Tokens::body, primary});
            y += 38;
        }
        line(col, y + 12, right, y + 12, grid);
        centerText({col, y + 28, right - col, 26}, "Supported Files", {Tokens::title, primary, true});
        centerText({col, y + 60, right - col, 28}, ".csv · .tsv · .txt · .dat · .xlsx · .paramex", {Tokens::body, primary});
    }
    add(Mark::endClip, {});
    if (guideScrollMax > 0) {
        const float thumb = body.h * body.h / (body.h + guideScrollMax);
        box({right + 9, body.y + guideScroll / guideScrollMax * (body.h - thumb), 3, thumb}, edge, 1.5f);
    }
}

void Studio::Impl::savePrompt() {
    targets.clear();
    box({0, 0, width, height}, scrim);
    const float w = std::min(400.f, width - 48.f), h = 152.f;
    promptBox = {(width - w) / 2, (height - h) / 2, w, h};
    const auto r = promptBox;
    constexpr float pad = 24, buttonHeight = 30, gap = 8;
    plate(r, surface, edge, Tokens::card);
    centerText({r.x + pad, r.y + pad, w - 2 * pad, 20}, "Save changes?", {Tokens::brand, primary, true});
    centerText({r.x + pad, r.y + pad + 24, w - 2 * pad, 20}, "Your current session has unsaved changes.",
               {Tokens::body, muted});

    // Lay out from the right edge in reverse visual order.
    using enum StudioAction;
    struct Button { Str label; float width; StudioAction action; };
    constexpr Button buttons[]{{"Save", 76, confirmSave}, {"Discard", 82, confirmDiscard}, {"Cancel", 76, confirmCancel}};
    float right = r.x + w - pad;
    for (const auto& button : buttons) {
        const R cell{right - button.width, r.y + h - pad - buttonHeight, button.width, buttonHeight};
        const bool over = cell.contains(pointerX, pointerY);
        const bool save = button.action == confirmSave, discard = button.action == confirmDiscard;
        if (save)
            box(cell, over ? actionHover : actionFill, Tokens::control);
        else
            plate(cell, over ? (discard ? errorFill : raised) : surface, over && discard ? errorInk : edge, Tokens::control);
        centerText(cell, button.label, {Tokens::body, save ? white : discard ? errorInk : primary, save, 1});
        hit(cell, Act::confirm, static_cast<size_t>(button.action));
        right = cell.x - gap;
    }
}
} // namespace px
