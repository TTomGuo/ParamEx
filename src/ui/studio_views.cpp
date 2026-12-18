#include "studio_impl.h"
#include "platform/files.h"
#include "core/version.h"

namespace px {
using namespace ui;

void Studio::Impl::welcomeTools() {
    const R help{width - Tokens::captionW - 44, 8, 28, 28};
    const R theme{help.x - 36, 8, 28, 28};
    themeButton(theme, bg);
    hoverBox(help, Act::guide);
    centerText(help, "?", {14, primary, true, 1});
    hit(help, Act::guide);
    line(width - Tokens::captionW, 12, width - Tokens::captionW, 32, divider);
}
namespace {
// Transfer reserves room for the IV tabs, direction tabs and an optional pair picker.
constexpr float ivSpan = 136 + 8, pairSpan = 60 + 8;
constexpr float forwardW = 68, backwardW = 78, dualW = 48, shortW = 42;
constexpr float fullSweep = forwardW + backwardW + dualW + 6;
constexpr float fullControls = ivSpan + fullSweep + pairSpan;
size_t ivRow(const Workspace& w, size_t selected, Str family) {
    size_t match = Str::npos;
    for (size_t i = 0; i < w.results.size(); ++i) {
        if (w.results[i].family != family) continue;
        if (selected < w.results.size() && sameDevice(w.results[i], w.results[selected])) return i;
        if (match == Str::npos) match = i;
    }
    return match;
}
} // namespace
CaptionButton Studio::captionAt(float x, float y) const {
    const float left = impl->width - Tokens::captionW;
    if (x < left || x >= impl->width || y < 0 || y >= Tokens::commandH) return CaptionButton::none;
    if (x < left + Tokens::captionButtonW) return CaptionButton::minimize;
    if (x < left + 2 * Tokens::captionButtonW) return CaptionButton::maximize;
    return CaptionButton::close;
}
bool Studio::isCaptionDrag(Workspace& w, float x, float y) {
    if (y < 0 || y >= Tokens::commandH || x < 0 || x >= impl->width - Tokens::captionW) return false;
    impl->build(w);
    return std::ranges::none_of(impl->headerControls, [=](R r) { return r.contains(x, y); });
}
void Studio::Impl::drawCaption(Painter& p) const {
    constexpr float w = Tokens::captionButtonW, h = Tokens::commandH;
    const float left = width - Tokens::captionW;
    const Color ink = colors[s.windowActive ? primary : muted];
    const bool closeOver = s.captionHover == CaptionButton::close;
    if (s.captionHover != CaptionButton::none) {
        const float x = left + (s.captionHover == CaptionButton::minimize ? 0 : closeOver ? 2 : 1) * w;
        p.fill(x, 0, w, h, closeOver ? 0xc42b1c : colors[raised]);
    }
    const float x = left + w / 2, y = h / 2;
    p.fill(x - 5, y, 10, 1, ink);
    const float mid = x + w;
    if (s.maximized) {
        p.stroke(mid - 4.5f, y - 2.5f, 7, 7, ink);
        p.line(mid - 3, y - 4.5f, mid + 5, y - 4.5f, ink);
        p.line(mid + 4.5f, y - 4, mid + 4.5f, y + 3, ink);
    } else {
        p.stroke(mid - 4.5f, y - 4.5f, 9, 9, ink);
    }
    const Color cross = closeOver ? colors[white] : ink;
    p.line(mid + w - 5, y - 5, mid + w + 5, y + 5, cross);
    p.line(mid + w - 5, y + 5, mid + w + 5, y - 5, cross);
}
void Studio::Impl::header(Workspace& w) {
    box(s.layout.bar, surface);
    auto command = [&](R r, bool lift = false) {
        const auto first = items.size();
        if (lift) elevate(r, Tokens::control);
        box(r, selectedFill, Tokens::control);
        return first;
    };
    auto pane = [&](float x, Act act, bool active, float offset) {
        R r{x, 8, 28, 28};
        const auto first = command(r);
        add(Mark::pane, r, colors[active ? shade : primary], offset);
        control({r, act, 0}, first, {.active = active}, Feedback::command);
    };
    // Below the normal minimum, reserve caption and mode hit areas before optional actions.
    if (width < 1024) {
        const bool narrow = width < 550;
        if (!narrow) {
            const R save{Tokens::pad, 8, 64, 28};
            button(save, "Save", Act::save, {12, Chevron::down});
            if (menu == Act::save) menuBox = save;
        }
        const float start = narrow ? 48.f : 120.f;
        pane(start - 36, Act::toggleInspector, overlayOpen, 16);
        float end = width - Tokens::captionW - Tokens::pad;
        if (end >= start + ivSpan + 136 + 8 + 78) {
            button({end - 78, 8, 78, 28}, "Export", Act::exports, {.active = true});
            end -= 86;
        }
        modeControls(w, start, end - start);
        return;
    }
    pane(Tokens::pad, Act::toggleRail, railClosed, 12);
    const R logo{48, 11, 22, 22};
    box(logo, brandBg, 5);
    add(Mark::tft, logo, colors[white]);
    const float brandW = measure.advance("ParamEx", 14, true);
    centerText({78, 0, brandW, s.layout.bar.h}, "ParamEx", {14, primary, true});
    const float rule = 78 + brandW + 10, crumb = rule + 10;
    line(rule, 13, rule, 31, divider);
    constexpr float gap = 8;
    const float dividerX = width - Tokens::captionW;
    line(dividerX, 12, dividerX, 32, divider);
    const R exp{dividerX - Tokens::pad - 78, 8, 78, 28};
    float x = exp.x;
    button(exp, "Export", Act::exports, {.active = true});
    pane(x -= 28 + gap, Act::toggleInspector, compactInspector ? overlayOpen : !inspectorClosed, 16);
    const R help{x -= 28 + gap, 8, 28, 28};
    const R theme{x -= 28 + gap, 8, 28, 28};
    const auto helpStart = command(help);
    centerText(help, "?", {14, primary, true, 1});
    control({help, Act::guide, 0}, helpStart, {}, Feedback::command);
    themeButton(theme, surface);
    const R compare{x -= 80 + gap, 8, 80, 28};
    const Result* data = s.selected < w.results.size() ? &w.results[s.selected] : nullptr;
    const bool transfer = transferActive(w);
    if (transfer) {
        headerControls.push_back(compare);
        const auto first = compareEnabled ? command(compare, true) : items.size();
        const auto ink = compareEnabled ? shade : muted;
        for (float dy : {0.f, 3.f}) {
            line(x + 6, 23 + dy, x + 10, 18 + dy, ink);
            line(x + 10, 18 + dy, x + 14, 21 + dy, ink);
            line(x + 14, 21 + dy, x + 18, 16 + dy, ink);
        }
        centerText({x + 23, 8, 56, 28}, "Compare",
                   {12, compareEnabled ? (comparing ? shade : primary) : muted, true});
        if (compareEnabled) control({compare, Act::compare, 0}, first, {.active = comparing}, Feedback::command);
    }
    const bool group = s.tlm && data && data->source.empty();
    const float room = compare.x - gap;
    const float start = std::max(240.f, std::min((width - fullControls) / 2, room - fullControls));
    const float nameW = std::min(320.f, start - crumb - gap);
    if (nameW > 20) {
        const Str lot = s.sessionName.empty() ? "Unsaved" : Str(s.sessionName);
        const Str device = data ? (group ? data->substrate : data->device) : Str{};
        Str branch = branches.empty() ? Str{} : branches[transfer ? branchIndex : gate];
        const Text bias = data && nameW > 190 ? branchName(data->conditionFor(branch)) : "";
        const float pill = !bias.empty() ? std::min(nameW * .38f, measure.advance(bias, 11) + 14) : 0;
        const float lotW = nameW > 145 ? std::min((nameW - pill) * .55f, measure.advance(lot, 12) + 20) : 0;
        const float deviceW = nameW - lotW - pill - (pill ? 7 : 0);
        const auto name = middle(measure, device, deviceW, 12, true);
        const float used = lotW + measure.advance(name, 12, true);
        const R save{crumb, 8, nameW, 28};
        const auto first = command(save);
        if (lotW)
            centerText({crumb, 0, lotW, s.layout.bar.h}, middle(measure, lot, lotW - 16, 12, false) + "  /",
                       {12, muted});
        if (menu == Act::save) menuBox = save;
        centerText({crumb + lotW, 0, deviceW, s.layout.bar.h}, name, {12, primary, true});
        if (pill) {
            R tag{crumb + 7 + used, 12, pill, 20};
            box(tag, raised, 4);
            centerText(tag, middle(measure, bias, pill - 10, 11, false), {11, muted, false, 1});
        }
        control({save, Act::save, 0}, first, {}, Feedback::command);
    }
    modeControls(w, start, room - start);
}
void Studio::Impl::modeControls(Workspace& w, float x, float available) {
    if (available < 136) return;
    const Result* data = s.selected < w.results.size() ? &w.results[s.selected] : nullptr;
    const bool group = s.tlm && data && data->source.empty();
    const bool compact = available < fullControls;
    const float sweepW = compact ? 2 * shortW + dualW + 6 : fullSweep;
    auto tab = [&](Str label, float span, Act act, size_t index, bool active) {
        segment({x, 8, span, 28}, label, act, index, active);
        x += span;
    };
    const bool narrow = available < ivSpan + 136;
    const float trackWidth = narrow ? 74.f : 136.f;
    auto drawTrack = [&](float span) {
        R rect{x, 5, span, 34};
        box(rect, raised, Tokens::control);
        headerControls.push_back(rect);
    };
    if (!s.tlm) {
        drawTrack(trackWidth);
        x += 3;
        beginSegments(viewPill, x);
        for (Str family : {"Transfer", "Output"}) {
            const size_t match = ivRow(w, s.selected, family);
            const bool tr = family == "Transfer";
            tab(narrow ? (tr ? "Tr" : "Out") : family,
                narrow ? 34.f
                : tr   ? 68.f
                       : 62.f,
                match == Str::npos ? Act::none : Act::ivView, match, data && data->family == family);
        }
        x += 11;
        available -= trackWidth + 8;
    }
    if (transferActive(w) && available >= sweepW) {
        const size_t forward = branchIndex / 2 * 2;
        drawTrack(sweepW);
        x += 3;
        beginSegments(branchPill, x);
        tab(compact ? "Fwd" : "Forward", compact ? shortW : forwardW, branches.empty() ? Act::none : Act::branch,
            forward, !both && branchIndex == forward);
        tab(compact ? "Bwd" : "Backward", compact ? shortW : backwardW,
            forward + 1 < branches.size() ? Act::branch : Act::none, forward + 1, !both && branchIndex != forward);
        tab("Dual", dualW, forward + 1 < branches.size() ? Act::branch : Act::none, branches.size(), both);
        if (branches.size() > 2 && available >= sweepW + pairSpan)
            compactButton({x + 11, 8, 60, 28}, "Pair " + std::to_string(branchIndex / 2 + 1), Act::nextPair, 0,
                          Chevron::right);
    } else if (group) {
        drawTrack(trackWidth);
        x += 3;
        beginSegments(sweepPill, x);
        tab("Gate", narrow ? 36.f : 60.f, Act::sweep, 0, !sweep);
        tab(narrow ? "All" : "Sweep", narrow ? 32.f : 70.f, Act::sweep, 1, sweep);
        x += 11;
        available -= trackWidth + 8;
    }
    if ((s.outputView || group) && !branches.empty() && available >= 136)
        gatePicker({x, 8, compactInspector || available < 164 ? 136.f : 164.f, Tokens::controlH});
}
void Studio::Impl::recentRail() {
    const R rail = s.layout.rail;
    const bool stacked = !s.layout.stage.x;
    box(rail, surface);
    line(0, rail.y, rail.w, rail.y, edge);
    if (!stacked) line(rail.w, rail.y, rail.w, height, edge);
    const float pad = rail.w < 200 ? 12.f : 20.f;
    const float headerH = stacked ? Tokens::recentHeaderH : 48.f;
    centerText({pad, rail.y, rail.w - 2 * pad, headerH}, "RECENT SESSIONS", {Tokens::small, muted, true});

    const float top = rail.y + headerH, rowH = stacked ? Tokens::recentRowH : 56.f;
    const float bottom = height - Tokens::recentFooterH;
    const int rows = int(std::min<size_t>(5, s.recentSessions.size()));
    railCapacity = std::clamp(int((bottom - top) / rowH), 0, 5);
    railScroll = std::clamp(railScroll, 0, std::max(0, rows - railCapacity));
    if (!rows) centerText({pad, top, rail.w - 2 * pad, 32}, "No recent sessions yet", {Tokens::body, muted});
    if (rows > railCapacity && railCapacity) {
        const float unit = (bottom - top) / rows;
        box({rail.w - 5, top + railScroll * unit, 3, railCapacity * unit}, gray, 1.5f);
    }
    for (int j = 0; j < std::min(rows, railCapacity); ++j) {
        const auto i = size_t(railScroll + j);
        const R row{8, top + j * rowH, rail.w - 16, rowH};
        hoverBox(insetRect(row, {0, 1, 0, 1}), Act::openRecent, i);
        const float cy = row.y + row.h / 2;
        const R remove{row.x + row.w - 24, cy - 10, 20, 20};
        const float x = pad + 24, span = remove.x - x - 4;
        const auto& path = s.recentSessions[i];
        add(Mark::document, {pad + 3, cy - 10, 9, 11}, colors[shade]);
        centerText({x, cy - 18, span, 18}, middle(measure, fileName(path), span, Tokens::title, true),
                   {Tokens::title, primary, true});
        centerText({x, cy, span, 18}, middle(measure, parentPath(path), span, Tokens::small, false),
                   {Tokens::small, muted});
        hit({row.x, row.y, remove.x - row.x, row.h}, Act::openRecent, i);
        hit(remove, Act::removeRecent, i);
        if (hovered(row, Act::openRecent)) {
            const bool over = remove.contains(pointerX, pointerY);
            plate(remove, over ? selectedFill : surface, edge, Tokens::pill);
            add(Mark::close, remove, colors[over ? primary : muted]);
        }
    }
    // Match the Open Lot control's center and divider in the populated navigator.
    line(12, bottom, rail.w - 12, bottom, edge);
    const float half = rail.w / 2 - pad;
    centerText({pad, height - 36, half, Tokens::controlH}, "ParamEx", {Tokens::small, muted});
    centerText({rail.w / 2, height - 36, half, Tokens::controlH}, Text("v").append(appVersion),
               {Tokens::small, muted, false, 2});
}
void Studio::Impl::welcome() {
    const R canvas = s.layout.stage;
    box(canvas, welcomeBg);
    if (s.dragHover) add(Mark::highlight, insetRect(canvas, {10, 10, 10, 10}), colors[accent], Tokens::card, 1);

    const bool compact = canvas.h < 480;
    const float span = std::min(460.f, canvas.w - 32);
    const float cx = canvas.x + canvas.w / 2, x = cx - span / 2;
    const float rowH = compact ? 30.f : 36.f;
    const float keysOffset = compact ? 194.f : 244.f;
    const float headingH = compact ? 30.f : 48.f;
    const float noticeH = compact && !s.message.empty() ? 30.f : 0.f;
    const float fullH = keysOffset + headingH + 3 * rowH;
    const bool showKeys = canvas.h >= fullH + noticeH;
    const bool condensed = canvas.h < 182 + noticeH;
    const float blockH = showKeys ? fullH : condensed ? 106.f : 182.f;
    const float top = canvas.y + std::floor(std::max(0.f, canvas.h - blockH - noticeH) / 2);
    if (!condensed) {
        const R logo{cx - 23, top, 46, 46};
        box(logo, brandBg, 11);
        if (themeBlend.value > 0) add(Mark::stroke, logo, fade(colors[edge], themeBlend.value), 11);
        add(Mark::tft, logo, colors[white]);
        const float subtitle = top + (compact ? 95 : 109);
        if (span < 352) {
            centerText({x, subtitle - 17, span, 17}, "Extract TFT and TLM parameters", {13, muted, false, 1});
            centerText({x, subtitle, span, 17}, "from measurement data", {13, muted, false, 1});
        } else {
            centerText({x, subtitle - 11, span, 22}, "Extract TFT and TLM parameters from measurement data",
                       {13, muted, false, 1});
        }
    }
    centerText({x, top + (condensed ? 0 : compact ? 47 : 58), span, 32}, "ParamEx", {25, primary, true, 1});
    const float actionY = top + (condensed ? 40 : compact ? 116 : 142), actionH = compact ? 34.f : 38.f;
    const float buttonW = (span - 10) / 2;
    button({x, actionY, buttonW, actionH}, "Open folder…", Act::loadFolder, {.size = 13, .active = true});
    button({cx + 5, actionY, buttonW, actionH}, "Open files…", Act::loadFiles, {.size = 13});
    const float prompt = actionY + actionH + (compact ? 20 : 22);
    centerText({x, prompt - 12, span, 24}, "Or drop files, folders, or a .paramex session here",
               {Tokens::body, s.dragHover ? accent : muted, false, 1});

    if (showKeys) {
        float y = top + keysOffset;
        line(x, y, x + span, y, edge);
        centerText({x, y, span, headingH}, "Keyboard shortcuts", {Tokens::body, muted, true});
        y += headingH;
        constexpr struct {
            Str label, key;
        } shortcuts[]{{"Open measurement folder", "Ctrl+O"}, {"Toggle theme", "T"}, {"Open keyboard guide", "?"}};
        for (const auto& shortcut : shortcuts) {
            const float keyW = std::max(22.f, measure.advance(shortcut.key, Tokens::small, true) + 16);
            const R chip{x + span - keyW, y + (rowH - 22) / 2, keyW, 22};
            centerText({x, y, span - keyW - 8, rowH}, shortcut.label, {Tokens::body, primary});
            plate(chip, surface, edge, 5);
            centerText(chip, shortcut.key, {Tokens::small, muted, true, 1});
            y += rowH;
            if (y < top + blockH) line(x, y, x + span, y, edge);
        }
    }
    if (!s.message.empty()) {
        const R status{x, top + blockH + (compact ? 4 : 16), span, 24};
        const auto text = insetRect(status, {10, 0, 10, 0});
        Text notice = s.message;
        std::ranges::replace(notice, '\r', ' ');
        std::ranges::replace(notice, '\n', ' ');
        box(status, infoFill, Tokens::pill);
        centerText(text, middle(measure, notice, text.w, Tokens::small, false),
                   {Tokens::small, infoInk, false, 1});
    }
    recentRail();
}
void Studio::Impl::dropOverlay() {
    const R workspace{0, 0, width, height};
    box(workspace, dropWash);
    add(Mark::highlight, insetRect(workspace, {8, 8, 8, 8}), colors[accent], Tokens::card);
    const R card{(width - 260) / 2, workspace.y + (workspace.h - 56) / 2, 260, 56};
    plate(card, surface, edge, Tokens::card);
    centerText({card.x, card.y + 8, card.w, 20}, "Drop files or folders to add",
               {Tokens::title, primary, true, 1});
    centerText({card.x, card.y + 28, card.w, 20}, "Drop .paramex to open session",
               {Tokens::small, muted, false, 1});
}
void Studio::Impl::selectDevice(Workspace& w, size_t row) {
    if (!s.tlm && row < w.results.size()) {
        constexpr Str family = "Transfer";
        if (w.results[row].family != family)
            for (size_t i = 0; i < w.results.size(); ++i)
                if (w.results[i].family == family && sameDevice(w.results[row], w.results[i])) {
                    row = i;
                    break;
                }
    }
    select(row);
    s.outputView = !s.tlm && row < w.results.size() && w.results[row].family == "Output";
}
void Studio::Impl::enterTab(bool toTlm, size_t row) {
    s.dismissTransient();
    s.tlm = toTlm;
    query.clear();
    filter = 0;
    comparing = false;
    compared.clear();
    railScroll = tableScroll = 0;
    lastSelected = Str::npos; // Reposition after the rail has measured its new capacity.
    selectionPill = stageReveal = {-1};
    lastTableRow = -1;
    select(row);
}
void Studio::Impl::setTab(Workspace& w, bool toTlm) {
    if (!showSwitcher() || s.tlm == toTlm) return;
    (s.tlm ? lastTlmRow : lastFetRow) = s.selected;
    size_t row = toTlm ? lastTlmRow : lastFetRow;
    if (row >= w.results.size() || (w.results[row].family == "TLM") != toTlm) row = Str::npos;
    enterTab(toTlm, row);
    lists(w);
}
StudioAction Studio::Impl::activate(Workspace& w, const Target& t) {
    dirty = true;
    switch (t.act) {
    case Act::toggleRail:
        railClosed = !railClosed;
        break;
    case Act::toggleInspector:
        if (compactInspector)
            overlayOpen = !overlayOpen;
        else
            inspectorClosed = !inspectorClosed;
        break;
    case Act::toggleTable:
        tableClosed = !tableClosed;
        break;
    case Act::clearSearch:
        query.clear();
        railScroll = 0;
        [[fallthrough]];
    case Act::search:
        if (width < Tokens::minSearchWidth) break;
        s.dismissMenu();
        railClosed = false;
        searching = true;
        s.resetCaret();
        break;
    case Act::filter:
        filter = t.index;
        railScroll = 0;
        break;
    case Act::compare:
    case Act::check: {
        if (!compareEnabled) break;
        auto peer = [&](size_t row) {
            return std::ranges::find_if(compared,
                                        [&](size_t i) { return sameDevice(w.results[i], w.results[row]); });
        };
        if (t.act == Act::compare) {
            comparing = !comparing;
            if (!comparing || !compared.empty()) break;
            const auto& current = w.results[s.selected];
            for (size_t k = 0; k < w.results.size() && compared.size() < 2; ++k)
                if (canCompare(current, w.results[k]) && peer(k) == compared.end()) compared.push_back(k);
        } else if (t.index != s.selected) {
            auto it = peer(t.index);
            if (it != compared.end()) {
                if (*it == t.index)
                    compared.erase(it);
                else
                    *it = t.index; // A second sweep replaces this device's trace in the same color.
            } else if (compared.size() < 5)
                compared.push_back(t.index);
            else
                s.message = "Compare up to six devices. Clear a check first.";
        }
        break;
    }
    case Act::resetAll:
        if (!s.readOnly)
            for (const auto& b : bands) w.reset(s.selected, b.metric, b.branch);
        break;
    case Act::theme:
        s.dark = !s.dark;
        break;
    case Act::zoom:
        zoom = zoom < 0 ? int(t.index) : -1;
        break;
    case Act::loadFiles:
        return StudioAction::loadFiles;
    case Act::loadFolder:
        return StudioAction::loadFolder;
    case Act::openRecent:
    case Act::removeRecent:
        s.openRecentPath = s.recentSessions[t.index];
        return t.act == Act::openRecent ? StudioAction::openRecent : StudioAction::removeRecent;
    case Act::checkUpdate:
        return StudioAction::checkUpdate;
    case Act::restartUpdate:
        return StudioAction::restartUpdate;
    case Act::guide:
        s.openGuide();
        if (w.results.empty()) selectGuidePage(3);
        break;
    case Act::guideTab:
        selectGuidePage(t.index);
        break;
    case Act::copy:
        return StudioAction::copy;
    case Act::exclude:
        if (!s.readOnly && s.selected < w.results.size() && !w.results[s.selected].source.empty())
            w.setExcluded(s.selected, !w.results[s.selected].excluded, s.message);
        break;
    case Act::ivView:
        if (s.selected != t.index) selectTarget(w, Act::member, t.index, 0);
        break;
    case Act::workspace:
        setTab(w, t.index == 1);
        break;
    case Act::sweep:
        sweep = t.index != 0;
        break;
    case Act::nextPair:
    case Act::branch: {
        // A sweep selection also finishes any in-flight device reveal.
        if (stageReveal.value < 1) stageReveal = {-1};
        // The same three slots are reused for every sweep pair.
        const int previous = both ? 2 : int(branchIndex % 2);
        const auto index =
            t.act == Act::nextPair && !branches.empty() ? (branchIndex / 2 * 2 + 2) % branches.size() : t.index;
        both = index == branches.size();
        if (!both) branchIndex = index;
        const int next = both ? 2 : int(branchIndex % 2);
        if (std::abs(next - previous) > 1) branchPill = {};
        break;
    }
    case Act::gate:
        menu = Act::gate;
        gateList = {gate, gate};
        break;
    case Act::gatePrevious:
        if (gate) selectGate(gate - 1);
        break;
    case Act::gateNext:
        selectGate(gate + 1);
        break;
    case Act::gateStep:
        selectGate(t.index);
        break;
    case Act::regime:
        if (!s.readOnly && t.index < std::size(regimeOptions) && !t.style.active)
            w.setRegime(s.selected, regimeOptions[t.index].value, s.message);
        break;
    case Act::open:
    case Act::save:
    case Act::exports:
        menu = menu == t.act ? Act::none : t.act;
        popover = {};
        break;
    case Act::choice:
        if (menu == Act::gate) {
            s.dismissMenu();
            selectGate(t.index);
            break;
        }
        menu = Act::none;
        return static_cast<StudioAction>(t.index);
    case Act::reset:
        if (!s.readOnly && t.index < bands.size()) {
            const auto& b = bands[t.index];
            w.reset(s.selected, b.metric, b.branch);
            touch();
        }
        break;
    case Act::resetLengths:
        if (!s.readOnly && s.tlm && t.index < branches.size()) {
            w.reset(s.selected, "TLM", branches[t.index]);
            touch();
        }
        break;
    case Act::bound:
        if (!s.readOnly && t.index / 2 < bands.size()) {
            inspectorBound = s.layout.inspector.contains(t.r.x, t.r.y);
            boundIndex = t.index / 2;
            auto& b = bands[boundIndex];
            setField(t.index % 2 ? Field::upper : Field::lower, t.editorRect(),
                     number(t.index % 2 ? b.right : b.left));
            return StudioAction::edit;
        }
        break;
    default:
        return dataAction(w, t);
    }
    return StudioAction::none;
}
bool Studio::commit(Workspace& w, Str value, Text& error) {
    auto& u = *impl;
    error.clear();
    if (u.field == Field::none) return true;
    if (readOnly) {
        error = "Wait for the current operation.";
        return false;
    }
    Text numeric;
    if (u.field != Field::layerLabel && value.find("−") != Str::npos) {
        size_t at;
        while ((at = value.find("−")) != Str::npos) {
            numeric.append(value.substr(0, at)).append("-");
            value.remove_prefix(at + Str("−").size());
        }
        numeric.append(value);
        value = numeric;
    }
    if (u.field == Field::upper || u.field == Field::lower) {
        if (u.boundIndex >= u.bands.size()) {
            error = "Fit window unavailable.";
            return false;
        }
        auto& b = u.bands[u.boundIndex];
        bool high = u.field == Field::upper;
        double v = missing;
        if (parseNumber(value, v) && v == (high ? b.right : b.left)) {
            u.field = Field::none;
            u.touch();
            return true;
        }
        if (!std::isfinite(v) || b.samples.empty() || v < b.samples.front() || v > b.samples.back() ||
            (high ? v <= b.left : v >= b.right)) {
            error = "Enter ordered bounds within the measured range.";
            return false;
        }
        const Override window{b.metric, b.branch, high ? b.left : v, high ? v : b.right};
        if (!w.review(selected, window, error)) return false;
    } else if (!u.commitData(w, value, error))
        return false;
    u.field = Field::none;
    u.touch();
    return true;
}
} // namespace px
