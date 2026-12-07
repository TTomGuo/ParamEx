#include "studio_impl.h"
#include "core/version.h"
#include <initializer_list>

namespace px {
using namespace ui;
namespace {
constexpr Str topics[]{"Formats", "Columns", "Bias & Geometry", "Auto Gates", "Fit Windows"};
constexpr Str formats = "EasyEXPERT CSV, delimited text or Excel (.xlsx).";
constexpr Str details[][5]{
    {formats, "V_{GS} and I_{D}. Include I_{G} for leakage checks. C–f uses frequency and capacitance; C–V uses bias and capacitance.",
     "Supply W, L and C_{ox} for mobility. Measured or fallback V_{DS} sets the regime.",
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

void Studio::Impl::guide() {
    targets.clear(); // Only controls on the modal guide can receive input.
    add(Mark::fill, {0, 0, width, height}, 0x73000f30);
    const float w = std::min(880.f, width - 64), h = std::min(576.f, height - 56);
    guideBox = {(width - w) / 2, (height - h) / 2, w, h};
    const auto r = guideBox;
    const float left = r.x + 24, right = r.x + w - 24;
    plate(r, white, edge, 10);
    const float titleWidth = measure.advance("Technical Guide", 19, true);
    label({left, r.y + 13, titleWidth, 31}, "Technical Guide", {19, primary, true});
    label({left + titleWidth + 10, r.y + 19, 95, 19}, Text("v").append(appVersion), {12, muted});
    constexpr Str pages[]{"Transfer", "Output", "TLM"};
    R tabs{r.x + (w - 222) / 2, r.y + 12, 222, 30};
    plate(tabs, mat, edge, 7);
    for (unsigned i = 0; i < std::size(pages); ++i)
        segment({tabs.x + 3 + i * 72, tabs.y + 3, 72, 24}, pages[i], Act::guideTab, i, s.guideTab == i);
    const R close = guideClose();
    constexpr const char* statuses[]{"Check for updates", "Checking…", "Up to date", "Check failed · Retry",
                                     "Folder is read-only · Retry"};
    const auto title = s.updateVersion.empty()
        ? Text(statuses[static_cast<size_t>(s.updateState)]) : "Restart to v" + s.updateVersion;
    const auto update = !s.updateVersion.empty() ? Act::restartUpdate
                      : s.updateState == UpdateView::checking ? Act::none : Act::checkUpdate;
    const auto display = middle(measure, title, close.x - tabs.x - tabs.w - 32, 11.5f, true);
    const float linkWidth = measure.advance(display, 11.5f, true) + 12;
    link({close.x - linkWidth - 8, close.y, linkWidth, close.h}, display, update);
    if (close.contains(pointerX, pointerY)) plate(close, raised, edge, 5);
    add(Mark::close, close, colors[muted]);
    line(left, r.y + 54, right, r.y + 54, edge);

    constexpr float keyWidth = 93, leftWidth = 264, gutter = 20;
    const size_t page = s.guideTab;
    const float col = left + leftWidth + gutter, valueWidth = leftWidth - keyWidth;
    Text paragraphs[std::size(topics)];
    float rowHeights[std::size(topics)]{};
    float leftHeight = 32;
    for (size_t i = 0; i < std::size(topics); ++i) {
        paragraphs[i] = wrap(measure, details[page][i], valueWidth, rowHeights[i]);
        leftHeight += rowHeights[i] + 12;
    }
    const R body{left, r.y + 65, right - left, h - 122};
    const float cardHeight = page == 0 ? 442.f : page == 1 ? 290.f : 315.f;
    guideScrollMax = std::max(0.f, std::max(cardHeight, leftHeight) - body.h);
    guideScroll = std::clamp(guideScroll, 0.f, guideScrollMax);
    add(Mark::clip, body);
    const float top = body.y - guideScroll;
    label({left, top, leftWidth, 22}, "Input & Quality Gates", {15, primary, true});
    label({col, top, right - col, 22}, "Extraction Equations", {15, primary, true});
    float y = top + 32;
    for (size_t i = 0; i < std::size(topics); ++i) {
        label({left, y, keyWidth - 4, 20}, topics[i], {11.5f, shade, true});
        label({left + keyWidth, y, valueWidth, rowHeights[i]}, paragraphs[i], 12);
        y += rowHeights[i] + 12;
        if (i + 1 < std::size(topics)) line(left, y - 7, left + leftWidth, y - 7, grid);
    }

    const float x = col + 14;
    auto card = [&](float offset, float cardH, Str title, Str note, std::initializer_list<Str> equations) {
        const R frame{col, top + offset, right - col, cardH};
        const float inner = frame.w - 28;
        add(Mark::fill, frame, 0xf4f8fb, 7);
        border(frame, edge, 7);
        label({x, frame.y + 6, inner, 21}, title, {13, shade, true});
        float captionHeight;
        const Text caption = wrap(measure, note, inner, captionHeight, 11.5f);
        const float captionY = frame.y + cardH - captionHeight - 4;
        label({x, captionY, inner, captionHeight}, caption, {11.5f, muted});
        const float equationsY = frame.y + 26;
        const float rowHeight = (captionY - 3 - equationsY) / static_cast<float>(equations.size());
        float rowY = equationsY + (rowHeight - 24) / 2;
        for (Str equation : equations) {
            label({x, rowY, inner, 24}, equation, {16, primary, false, 1});
            rowY += rowHeight;
        }
    };
    if (page == 0) {
        card(30, 152, "Threshold & Mobility (Sat / Lin)",
             "The linear fit uses g_{m} = |m|. Subtract the bias term for n-channel devices and add it for p-channel.",
             {"√|I_{D}| = m V_{GS} + b     V_{TH} = −b/m     μ_{sat} = 2m²/[C_{ox}(W/L)]",
              "V_{TH} = −b/m ∓ |V_{DS}|/2     μ_{lin} = g_{m}/[C_{ox}(W/L)|V_{DS}|]"});
        card(190, 137, "Subthreshold Swing & Hysteresis",
             "Compare reverse and forward gate voltages at matched log currents in their shared range.",
             {"log_{10}|I_{D}| = s V_{GS} + c     SS = 1000/|s| mV/dec     |I_{D}| ≥ 3|I_{G}|",
              "ΔV_{TH} = median_{log I}[V_{GS}^{rev} − V_{GS}^{fwd}]"});
        card(335, 107, "Gate Capacitance (C–f / C–V / Stack)",
             "Use quasi-static C–f capacitance at f_{ref} (or C–V plateau) per pad area, or dielectric permittivity and thickness.",
             {"C_{ox} = C(f_{ref})/A     C_{ox} = C_{acc}/A     C_{ox} = ε_{0} ε_{r}/t"});
    } else if (page == 1) {
        card(30, 112, "Low-Field Ohmic Conductance",
             "Use the first 30% of the drain-bias magnitude range, up to 0.2 V.",
             {"g_{ohmic} = d|I_{D}|/d|V_{DS}|     |V_{DS}| ≤ 0.2 V     R_{on} = 1/g_{ohmic}"});
        card(152, 126, "High-Field Saturation & Early Voltage",
             "The high-field slope sets output resistance. At zero slope the Early voltage is unresolved.",
             {"|I_{D}| = g_{ds}|V_{DS}| + I_{0}     r_{o} = 1/|g_{ds}|     V_{A} = I_{0}/g_{ds}     λ = g_{ds}/I_{0}"});
    } else {
        card(30, 151, "Width-Normalized Length Fit",
             "L is in µm and R_{tot}·W is in Ω·cm. The intercept b includes both contacts.",
             {"R_{tot}·W = (10^{−4} R_{sh}) L + 2 R_{c}·W",
              "R_{sh} = 10^{4} m     R_{c}·W = b/2     L_{T} [μm] = 10^{4} R_{c}·W/R_{sh}"});
        card(191, 114, "Contact-Free Intrinsic Mobility",
             "Adjacent gate steps need a common positive C_{ox} and valid sheet resistance.",
             {"μ_{0} = (1/C_{ox}) |d(1/R_{sh})/dV_{GS}|"});
    }
    add(Mark::endClip, {});
    if (guideScrollMax > 0) {
        const float thumb = body.h * body.h / (body.h + guideScrollMax);
        box({right + 9, body.y + guideScroll / guideScrollMax * (body.h - thumb), 3, thumb}, edge, 1.5f);
    }

    constexpr Str keys[]{"1–3", "J / K", "F / B", "Ctrl+O", "Ctrl+S", "Ctrl+E", "Enter / Esc"};
    constexpr Str actions[]{"Modes", "Device", "Branch", "Open", "Save", "Export", "Commit / Cancel"};
    R strip{left, r.y + h - 48, w - 48, 36};
    plate(strip, white, edge, 7);
    float used = 0;
    for (size_t i = 0; i < std::size(keys); ++i)
        used += measure.advance(keys[i], 11, true) + 18 + measure.advance(actions[i], 11.5f);
    const float gap = (strip.w - used) / (std::size(keys) + 1);
    float pen = left + gap;
    for (size_t i = 0; i < std::size(keys); ++i) {
        const float keyW = measure.advance(keys[i], 11, true) + 12;
        R chip{pen, strip.y + 7, keyW, 22};
        add(Mark::fill, chip, 0xf4f8fb, 4);
        border(chip, edge, 4);
        label({pen, chip.y + 3, keyW, 16}, keys[i], {11, primary, true, 1});
        pen += keyW + 6;
        const float actionW = measure.advance(actions[i], 11.5f);
        label({pen, chip.y + 3, actionW + 1, 18}, actions[i], {11.5f, muted});
        pen += actionW + gap;
    }
}
} // namespace px
