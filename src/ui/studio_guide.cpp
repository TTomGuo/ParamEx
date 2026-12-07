#include "studio_impl.h"
#include "guide_latex.h"
#include "core/version.h"

namespace px {
using namespace ui;
namespace {
constexpr Str topics[]{"Formats", "Columns", "Bias & Geometry", "Auto Gates", "Fit Windows"};
constexpr Str formats = "EasyEXPERT CSV, delimited text or Excel (.xlsx).";
constexpr Str details[][5]{
    {formats, "V_{GS} and I_{D}. Include I_{G} for leakage checks.",
     "Supply W, L and C_{ox} for mobility. Auto uses measured or fallback V_{DS}; Sat and Lin override it.",
     "Check overdrive before R². Reject a half-window slope change above 10% in saturation.",
     "Release the handle to apply a manual window. Warnings still flag fit quality. Reset to Auto affects only that plot."},
    {formats, "V_{DS} and I_{D}. Include V_{GS} as a column or fixed gate bias.",
     "Each gate step has its own fit. Positive and negative drain branches are separate.",
     "Use at least three distinct voltages. The high-field fit starts at 70% of peak |V_{DS}|.",
     "Release the handle to apply a manual drain-bias window. Slope and linearity warnings still apply."},
    {formats, "I_{D} and measured or fixed V_{DS}. Optional I_{S} and I_{G} constrain channel current.",
     "Supply W and L per device. L can be inferred from a folder or filename, such as L50 or 50um.",
     "Fit ≥ 3 distinct lengths per gate. Require positive slope and R² ≥ 0.98.",
     "Reset to Auto clears a saved length-window override for the selected gate. Rejected fits retain diagnostics."}
};

Text wrap(DirectWriteMeasurer& measure, Str words, float width, float& height, float fontSize = 12) {
    Text out;
    size_t start = 0;
    unsigned lines = 1;
    for (size_t end = words.find(' '); end != Str::npos; end = words.find(' ', end + 1)) {
        const size_t next = words.find(' ', end + 1);
        if (measure.advance(words.substr(start, next - start), fontSize) <= width) continue;
        out += words.substr(start, end - start);
        out += '\n';
        start = end + 1;
        ++lines;
    }
    out += words.substr(start);
    height = lines * (fontSize * 1.3f) + 4;
    return out;
}
} // namespace

void Studio::Impl::drawEquation(Painter& painter, const Item& item) {
    const auto& row = latex::rows[item.flags];
    const R box = item.r;
    const float scale = std::min({1.65f / latex::units, box.w / row.w, box.h / row.h});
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
    add(Mark::fill, {0, 0, width, height}, 0x73000f30);
    const float w = std::min(880.f, width - 64), h = std::min(576.f, height - 56);
    guideBox = {(width - w) / 2, (height - h) / 2, w, h};
    const auto r = guideBox;
    const float left = r.x + 24, right = r.x + w - 24;
    plate(r, white, edge, Tokens::card);
    const float titleWidth = measure.advance("Technical Guide", Tokens::brand, true);
    const auto baseline = centerText({left, r.y, titleWidth, 54}, "Technical Guide", {Tokens::brand, primary, true});
    baselineText({left + titleWidth + 10, r.y, 95, 54}, baseline, Text("v").append(appVersion), {Tokens::body, muted});
    const size_t page = s.guideTab;
    const bool iv = page < 2;
    constexpr float tabW = 71;
    const R tabs{r.x + (w - 2 * tabW - 6) / 2, r.y + 12, 2 * tabW + 6, 30};
    plate(tabs, mat, edge, Tokens::card);
    segment({tabs.x + 3, tabs.y + 3, tabW, 24}, "I–V", Act::guideTab, guideIvMode, iv);
    segment({tabs.x + 3 + tabW, tabs.y + 3, tabW, 24}, "TLM", Act::guideTab, 2, !iv);
    const R close = guideClose();
    constexpr const char* statuses[]{"Check for updates", "Checking…", "Up to date", "Check failed · Retry",
                                     "Folder is read-only · Retry"};
    const auto title = s.updateVersion.empty()
        ? Text(statuses[static_cast<size_t>(s.updateState)]) : "Restart to v" + s.updateVersion;
    const auto update = !s.updateVersion.empty() ? Act::restartUpdate
                      : s.updateState == UpdateView::checking ? Act::none : Act::checkUpdate;
    constexpr float updateGap = 8, updatePadding = 18;
    const auto display = middle(measure, title, close.x - tabs.x - tabs.w - 2 * updateGap - updatePadding,
                                Tokens::small, true);
    const float updateWidth = measure.advance(display, Tokens::small, true) + updatePadding;
    compactButton({close.x - updateWidth - updateGap, close.y, updateWidth, close.h}, display, update);
    if (close.contains(pointerX, pointerY)) plate(close, raised, edge, Tokens::control);
    add(Mark::close, close, colors[muted]);
    line(left, r.y + 54, right, r.y + 54, edge);

    if (iv) {
        const float y = r.y + 62;
        box({left, y, 122, Tokens::controlH}, raised, Tokens::card);
        segment({left + 2, y + 2, 60, 24}, "Transfer", Act::guideTab, 0, page == 0);
        segment({left + 62, y + 2, 58, 24}, "Output", Act::guideTab, 1, page == 1);
    }

    constexpr float keyWidth = 93, leftWidth = 264, gutter = 20;
    const float col = left + leftWidth + gutter, valueWidth = leftWidth - keyWidth;
    Text paragraphs[std::size(topics)];
    float rowHeights[std::size(topics)]{};
    float leftHeight = 32;
    for (size_t i = 0; i < std::size(topics); ++i) {
        paragraphs[i] = wrap(measure, details[page][i], valueWidth, rowHeights[i]);
        leftHeight += rowHeights[i] + 12;
    }
    constexpr float firstCardY = 30, cardGap = 8, thresholdH = 144, swingH = 128, capacitanceH = 100;
    constexpr float swingY = firstCardY + thresholdH + cardGap, capacitanceY = swingY + swingH + cardGap;
    const float bodyY = iv ? 98.f : 65.f;
    const R body{left, r.y + bodyY, right - left, h - bodyY - 57};
    const float cardHeight = page == 0 ? capacitanceY + capacitanceH : page == 1 ? 290.f : 315.f;
    guideScrollMax = std::max(0.f, std::max(cardHeight, leftHeight) - body.h);
    guideScroll = std::clamp(guideScroll, 0.f, guideScrollMax);
    add(Mark::clip, body);
    const float top = body.y - guideScroll;
    centerText({left, top, leftWidth, 22}, "Input & Quality Gates", {Tokens::title, primary, true});
    centerText({col, top, right - col, 22}, "Extraction Equations", {Tokens::title, primary, true});
    float y = top + 32;
    for (size_t i = 0; i < std::size(topics); ++i) {
        label({left, y, keyWidth - 4, 20}, topics[i], {Tokens::small, shade, true});
        label({left + keyWidth, y, valueWidth, rowHeights[i]}, paragraphs[i], 12);
        y += rowHeights[i] + 12;
        if (i + 1 < std::size(topics)) line(left, y - 7, left + leftWidth, y - 7, grid);
    }

    const float x = col + 14;
    auto card = [&](float offset, float cardH, Str title, Str note, int firstRow, int rows) {
        const R frame{col, top + offset, right - col, cardH};
        const float inner = frame.w - 28;
        add(Mark::fill, frame, 0xf4f8fb, Tokens::card);
        border(frame, edge, Tokens::card);
        centerText({x, frame.y, inner, 26}, title, {Tokens::title, shade, true});
        float captionHeight;
        const Text caption = wrap(measure, note, inner, captionHeight, Tokens::small);
        const float captionY = frame.y + cardH - captionHeight - 4;
        label({x, captionY, inner, captionHeight}, caption, {Tokens::small, muted});
        const float equationsY = frame.y + 26;
        const float rowHeight = (captionY - 3 - equationsY) / rows;
        for (int i = 0; i < rows; ++i)
            add(Mark::equation, {x, equationsY + i * rowHeight + 2, inner, rowHeight - 4},
                colors[primary], 0, firstRow + i);
    };
    if (page == 0) {
        card(firstCardY, thresholdH, "Threshold & Mobility (Sat / Lin)",
             "Linear V_{TH}: subtract the bias term for n-channel, add it for p-channel. Choi et al.: r_{lin} compares the zero-to-on-state slope with the fit; r_{sat} squares this ratio in |I_{D}|^{1/2}. Both are percentages.", 0, 2);
        card(swingY, swingH, "Subthreshold Swing & Hysteresis",
             "Compare reverse and forward gate voltages at matched log currents in their shared range.", 2, 2);
        card(capacitanceY, capacitanceH, "Gate Capacitance",
             "Enter areal capacitance directly, or calculate it for a single- or multi-layer dielectric stack.", 4, 1);
    } else if (page == 1) {
        card(30, 112, "Low-Field Ohmic Conductance",
             "Use the first 30% of the drain-bias magnitude range, up to 0.2 V.", 5, 1);
        card(152, 126, "High-Field Saturation & Early Voltage",
             "The high-field slope sets output resistance. At zero slope the Early voltage is unresolved.", 6, 1);
    } else {
        card(30, 151, "Width-Normalized Length Fit",
             "L is in µm and R_{tot}·W is in Ω·cm. The intercept b includes both contacts.", 7, 2);
        card(191, 114, "Contact-Free Intrinsic Mobility",
             "Adjacent gate steps need a common positive C_{ox} and valid sheet resistance.", 9, 1);
    }
    add(Mark::endClip, {});
    if (guideScrollMax > 0) {
        const float thumb = body.h * body.h / (body.h + guideScrollMax);
        box({right + 9, body.y + guideScroll / guideScrollMax * (body.h - thumb), 3, thumb}, edge, 1.5f);
    }

    constexpr Str keys[]{"1–2", "J / K", "F / B", "Ctrl+O", "Ctrl+S", "Ctrl+E", "Enter / Esc"};
    constexpr Str actions[]{"Modes", "Device", "Branch", "Open", "Save", "Export", "Commit / Cancel"};
    R strip{left, r.y + h - 48, w - 48, 36};
    plate(strip, white, edge, Tokens::card);
    float used = 0;
    for (size_t i = 0; i < std::size(keys); ++i)
        used += measure.advance(keys[i], 11, true) + 18 + measure.advance(actions[i], Tokens::small);
    const float gap = (strip.w - used) / (std::size(keys) + 1);
    float pen = left + gap;
    for (size_t i = 0; i < std::size(keys); ++i) {
        const float keyW = measure.advance(keys[i], 11, true) + 12;
        R chip{pen, strip.y + 7, keyW, 22};
        add(Mark::fill, chip, 0xf4f8fb, Tokens::pill);
        border(chip, edge, Tokens::pill);
        auto keyBaseline = centerText(chip, keys[i], {Tokens::small, primary, true, 1});
        pen += keyW + 6;
        const float actionW = measure.advance(actions[i], Tokens::small);
        baselineText({pen, chip.y, actionW + 1, chip.h}, keyBaseline, actions[i], {Tokens::small, muted});
        pen += actionW + gap;
    }
}
void Studio::Impl::savePrompt() {
    targets.clear();
    add(Mark::fill, {0, 0, width, height}, 0x73000f30);
    const float w = std::min(400.f, width - 48.f), h = 152.f;
    promptBox = {(width - w) / 2, (height - h) / 2, w, h};
    const auto r = promptBox;
    constexpr float pad = 24, buttonHeight = 30, gap = 8;
    plate(r, white, edge, Tokens::card);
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
            add(Mark::fill, cell, over ? 0x0030d6 : colors[accent], Tokens::control);
        else
            plate(cell, over ? (discard ? errorFill : raised) : white, over && discard ? errorInk : edge, Tokens::control);
        centerText(cell, button.label, {Tokens::body, save ? white : discard ? errorInk : primary, save, 1});
        hit(cell, Act::confirm, static_cast<size_t>(button.action));
        right = cell.x - gap;
    }
}
} // namespace px
