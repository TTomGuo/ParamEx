#include "studio_impl.h"
#include "platform/files.h"
#include "core/version.h"

namespace px {
using namespace ui;

void Studio::Impl::welcomeTools() {
    const R help = itemRect(s.layout.rail, {16, 16, 30, 28}, true);
    constexpr float w = 76;
    const R theme{help.x - 6 - w, help.y, w, 28};
    for (auto r : {help, theme}) {
        add(Mark::fill, r, themeColors[1][pressed && r.contains(pointerX, pointerY) ? selectedFill : surface], Tokens::control);
        add(Mark::stroke, r, themeColors[1][r.contains(pointerX, pointerY) ? accent : edge], Tokens::control);
    }
    add(Mark::theme, {theme.x, theme.y, 30, 28}, colors[white]);
    centerText({theme.x + 30, theme.y, 38, 28}, s.dark ? "Light" : "Dark", {12, white, true});
    centerText(help, "?", {14, white, true, 1});
    hit(theme, Act::theme);
    hit(help, Act::guide);
}
namespace {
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
bool Studio::isCaptionDrag(float x, float y) const {
    if (y < 0 || y >= Tokens::commandH || x < 0 || x >= impl->width - Tokens::captionW ||
        impl->scrub.contains(x, y)) return false;
    return std::ranges::none_of(impl->targets, [=](const Target& t) { return t.r.contains(x, y); });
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
    const Color cross = closeOver ? 0xffffff : ink;
    p.line(mid + w - 5, y - 5, mid + w + 5, y + 5, cross);
    p.line(mid + w - 5, y + 5, mid + w + 5, y - 5, cross);
}
void Studio::Impl::header(Workspace& w) {
    box(s.layout.bar, surface);
    auto pane = [&](float x, Act act, bool active, float offset) {
        R r{x, 8, 28, 28};
        const bool over = r.contains(pointerX, pointerY);
        if (active || over) box(r, over && pressed ? accentBg : selectedFill, 6);
        add(Mark::pane, r, colors[active ? accent : primary], offset);
        hit(r, act);
    };
    pane(Tokens::pad, Act::toggleRail, railClosed, 12);
    const R logo{48, 11, 22, 22};
    box(logo, brandBg, 5);
    add(Mark::tft, logo);
    const float brandW = measure.advance("ParamEx", 14, true);
    centerText({78, 0, brandW, s.layout.bar.h}, "ParamEx", {14, primary, true});
    const float rule = 78 + brandW + 10, crumb = rule + 10;
    line(rule, 13, rule, 31, divider);
    constexpr float gap = 8;
    const float dividerX = width - Tokens::captionW;
    line(dividerX, 12, dividerX, 32, divider);
    const R exp{dividerX - Tokens::pad - 78, 8, 78, 28};
    float x = exp.x;
    button(exp, "Export", Act::exports, {12, Chevron::down, true});
    if (menu == Act::exports) menuBox = exp;
    pane(x -= 28 + gap, Act::toggleInspector, !inspectorClosed, 16);
    const R help{x -= 28 + gap, 8, 28, 28};
    const R theme{x -= 28 + gap, 8, 28, 28};
    for (auto r : {help, theme}) if (r.contains(pointerX, pointerY)) box(r, pressed ? selectedFill : raised, 6);
    centerText(help, "?", {14, primary, true, 1});
    hit(help, Act::guide);
    add(Mark::theme, theme, colors[primary]);
    hit(theme, Act::theme);
    const R compare{x -= 80 + gap, 8, 80, 28};
    const bool overCompare = compare.contains(pointerX, pointerY);
    if (comparing || overCompare) box(compare, overCompare && pressed ? accentBg : selectedFill, 6);
    for (float dy : {0.f, 3.f}) {
        line(x + 6, 23 + dy, x + 10, 18 + dy, shade);
        line(x + 10, 18 + dy, x + 14, 21 + dy, shade);
        line(x + 14, 21 + dy, x + 18, 16 + dy, shade);
    }
    centerText({x + 23, 8, 56, 28}, "Compare", {12, comparing ? shade : primary, true});
    hit(compare, Act::compare);

    const Result* data = s.selected < w.results.size() ? &w.results[s.selected] : nullptr;
    const bool transfer = data && data->family == "Transfer";
    const bool output = data && data->family == "Output";
    const bool pairs = transfer && branches.size() > 2;
    const bool group = s.tlm && data && data->source.empty();
    const bool slider = group && !branches.empty();
    // Preserve the lot breadcrumb when the full selector would push it out.
    const float transferBase = 136 + gap + (pairs ? 60 + gap : 0);
    constexpr float forwardW = 68, backwardW = 78, dualW = 48, shortW = 42;
    constexpr float fullSweep = forwardW + backwardW + dualW + 6;
    constexpr float lotThreshold = 145;
    const bool compact = x - gap - transferBase - fullSweep - crumb - gap <= lotThreshold;
    const float sweepW = compact ? 2 * shortW + dualW + 6 : fullSweep;
    const float controls = group ? (slider ? 302.f : 122.f) : s.tlm ? 0.f :
        transfer ? transferBase + sweepW : output && !branches.empty() ? 280.f : 136.f;
    const float start = std::min((width - controls) / 2, x - gap - controls);
    const float nameW = start - crumb - gap;
    if (nameW > 20) {
        const Str lot = s.sessionName.empty() ? "Unsaved" : Str(s.sessionName);
        const Str device = data ? (group ? data->substrate : data->device) : Str{};
        Str branch = branches.empty() ? Str{} : branches[transfer ? branchIndex : gate];
        const Text bias = data && nameW > 190 ? branchName(data->conditionFor(branch)) : "";
        const float pill = !bias.empty() ? std::min(nameW * .38f, measure.advance(bias, 11) + 14) : 0;
        float lotW = nameW > lotThreshold ? std::min((nameW - pill) * .55f, measure.advance(lot, 12) + 20) : 0;
        if (lotW) centerText({crumb, 0, lotW, s.layout.bar.h}, middle(measure, lot, lotW - 16, 12, false) + "  /", {12, muted});
        const float deviceW = nameW - lotW - pill - (pill ? 7 : 0);
        const auto name = middle(measure, device, deviceW, 12, true);
        const float used = lotW + measure.advance(name, 12, true);
        const R save{crumb, 8, std::min(nameW, std::max(68.f, used + pill + 12)), 28};
        if (save.contains(pointerX, pointerY)) box(save, pressed ? selectedFill : raised, Tokens::control);
        hit(save, Act::save);
        if (menu == Act::save) menuBox = save;
        centerText({crumb + lotW, 0, deviceW, s.layout.bar.h}, name, {12, primary, true});
        if (pill) {
            R tag{crumb + 7 + used, 12, pill, 20};
            box(tag, raised, 4);
            centerText(tag, middle(measure, bias, pill - 10, 11, false), {11, muted, false, 1});
        }
    }
    x = start;
    auto tab = [&](Str label, float span, Act act, size_t index, bool active) {
        segment({x, 8, span, 28}, label, act, index, active);
        x += span;
    };
    if (!s.tlm) {
        box({x, 5, 136, 34}, raised, 8);
        x += 3;
        beginSegments(viewPill, x);
        for (Str family : {"Transfer", "Output"}) {
            const size_t match = ivRow(w, s.selected, family);
            tab(family, family == "Transfer" ? 68.f : 62.f, match == Str::npos ? Act::none : Act::ivView,
                match, data && data->family == family);
        }
        x += 11;
    }
    if (transfer) {
        const size_t forward = branchIndex / 2 * 2;
        box({x, 5, sweepW, 34}, raised, 8);
        x += 3;
        beginSegments(branchPill, x);
        tab(compact ? "Fwd" : "Forward", compact ? shortW : forwardW,
            branches.empty() ? Act::none : Act::branch, forward, !both && branchIndex == forward);
        tab(compact ? "Bwd" : "Backward", compact ? shortW : backwardW,
            forward + 1 < branches.size() ? Act::branch : Act::none, forward + 1, !both && branchIndex != forward);
        tab("Dual", dualW, forward + 1 < branches.size() ? Act::branch : Act::none, branches.size(), both);
        if (pairs) compactButton({x + 11, 8, 60, 28}, "Pair " + std::to_string(branchIndex / 2 + 1),
                                 Act::branch, (forward + 2) % branches.size(), Chevron::right);
    } else if (group) {
        box({x, 5, 122, 34}, raised, 8);
        x += 3;
        beginSegments(sweepPill, x);
        tab("Gate", 52, Act::sweep, 0, !sweep);
        tab("Sweep", 64, Act::sweep, 1, sweep);
        if (slider) {
            scrub = {x + 15, 8, 64, 28};
            centerText({scrub.x + scrub.w + 12, 8, 88, 28},
                       middle(measure, branchName(branches[gate]), 88, 12, true), {12, shade, true});
            line(scrub.x, 22, scrub.x + scrub.w, 22, edge, 3);
            add(Mark::dot, {scrub.x + scrub.w * gate / std::max<size_t>(1, branches.size() - 1), 22}, colors[accent], 4);
        }
    } else if (output && !branches.empty())
        button({x, 8, 136, 28}, middle(measure, branchName(branches[gate]), 110, 12, true), Act::gate, {.chevron = Chevron::right});
}
void Studio::Impl::welcome() {
    const R stage = s.layout.stage;

    const float x = 32, y = height / 2 - 64, span = stage.x - 2 * x;
    add(Mark::tft, {x, y, 48, 48});
    centerText({x, y + 62, 112, 34}, "ParamEx", {24, white, true});
    add(Mark::fill, {x + 116, y + 68, 60, 23}, themeColors[1][raised], Tokens::control);
    centerText({x + 116, y + 68, 60, 23}, Text("v").append(appVersion), {11, white, true, 1});
    centerText({x, y + 102, span, 24}, "TFT & TLM Parameter Extraction", {15, white});
    line(x, height - 68, x + span, height - 68, railEdge);
    float shortcutX = x;
    for (Str text : {"Ctrl+O Open", "·", "T Theme", "·", "? Guide"}) {
        const float w = measure.advance(text, Tokens::body, true);
        centerText({shortcutX, height - 64, w, 50}, text, {Tokens::body, white, true});
        shortcutX += w + Tokens::pad;
    }
    const float widthDip = std::min(570.f, stage.w - 96), cx = stage.x + stage.w / 2;
    const size_t rows = std::min<size_t>(5, s.recentSessions.size());
    const float listH = float(rows) * 42, cardH = 248;
    const float stackH = cardH + (rows ? 60 + listH : 0) + (s.message.empty() ? 0 : 36);
    const R card{cx - widthDip / 2, stage.y + (stage.h - stackH) / 2, widthDip, cardH};
    const bool over = s.dragHover || card.contains(pointerX, pointerY);
    box(card, over ? selectedFill : surface, 12);
    add(over ? Mark::highlight : Mark::stroke, card, colors[over ? accent : muted], 12, 1);
    hit(card, Act::open);
    add(Mark::folder, {cx - 21, card.y + 38, 42, 34}, colors[accent]);
    centerText({card.x, card.y + 91, card.w, 30}, s.dragHover ? "Drop to open" : "Drop files, folders, or .paramex sessions",
               {20, primary, true, 1});
    centerText({card.x, card.y + 124, card.w, 22}, ".csv · .tsv · .txt · .dat · .xlsx · .paramex",
               {12, muted, false, 1});
    button({cx - 132, card.y + 172, 126, 36}, "Open files…", Act::loadFiles, {.active = true});
    button({cx + 6, card.y + 172, 126, 36}, "Open folder…", Act::loadFolder);
    const R list{card.x, card.y + card.h + 60, card.w, listH};
    if (rows) {
        centerText({list.x, list.y - 36, list.w, 26}, "Recent sessions", {15, primary, true});
        plate(list, surface, edge, Tokens::card);
    }
    for (size_t i = 0; i < rows; ++i) {
        const R row{list.x, list.y + float(i) * 42, list.w, 42};
        const bool rowOver = row.contains(pointerX, pointerY);
        if (rowOver) box(insetRect(row, {2, 1, 2, 1}), pressed ? selectedFill : raised, Tokens::control);
        if (i) line(row.x + 10, row.y, row.x + row.w - 10, row.y, divider);
        const R remove{row.x + row.w - 28, row.y + 11, 20, 20};
        const R left{row.x + 12, row.y, row.w * .48f - 16, row.h};
        const R right{row.x + row.w * .48f + 4, row.y, remove.x - (row.x + row.w * .48f + 4) - 6, row.h};
        const auto& path = s.recentSessions[i];
        centerText(left, middle(measure, fileName(path), left.w, Tokens::body, true), {Tokens::body, primary, true});
        centerText(right, middle(measure, parentPath(path), right.w, Tokens::small, false), {Tokens::small, muted, false, 2});
        hit(row, Act::openRecent, i);
        // Keep both hit regions for hover transitions, even while the glyph is hidden.
        hit(remove, Act::removeRecent, i);
        if (rowOver) {
            const bool removeOver = remove.contains(pointerX, pointerY);
            plate(remove, removeOver ? selectedFill : surface, edge, Tokens::pill);
            add(Mark::close, remove, colors[removeOver ? primary : muted]);
        }
    }
    if (!s.message.empty()) {
        const float bottom = rows ? list.y + list.h : card.y + card.h;
        const R status{card.x, bottom + 12, card.w, 24};
        const auto text = insetRect(status, {10, 0, 10, 0});
        Text notice = s.message;
        std::ranges::replace(notice, '\r', ' ');
        std::ranges::replace(notice, '\n', ' ');
        box(status, raised, Tokens::control);
        centerText(text, middle(measure, notice, text.w, Tokens::small, false), {Tokens::small, muted, false, 1});
    }
}
void Studio::Impl::dropOverlay() {
    const R workspace{0, 0, width, height};
    box(workspace, dropWash);
    add(Mark::highlight, insetRect(workspace, {8, 8, 8, 8}), colors[accent], Tokens::card);
    const R card{(width - 260) / 2, workspace.y + (workspace.h - 56) / 2, 260, 56};
    plate(card, surface, edge, Tokens::card);
    centerText({card.x, card.y + 8, card.w, 20}, "Drop files or folders to add", {Tokens::title, primary, true, 1});
    centerText({card.x, card.y + 28, card.w, 20}, "Drop .paramex to open session", {Tokens::small, muted, false, 1});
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
void Studio::Impl::enterTab(bool tlm, size_t row) {
    s.dismissTransient();
    s.tlm = tlm;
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
    case Act::toggleRail: railClosed = !railClosed; break;
    case Act::toggleInspector: inspectorClosed = !inspectorClosed; break;
    case Act::toggleTable: tableClosed = !tableClosed; break;
    case Act::clearSearch:
        query.clear();
        railScroll = 0;
        [[fallthrough]];
    case Act::search:
        menu = Act::none;
        railClosed = false;
        searching = true;
        s.resetCaret();
        break;
    case Act::filter: filter = t.index; railScroll = 0; break;
    case Act::compare:
        comparing = !comparing;
        if (comparing && compared.empty() && s.selected < w.results.size()) {
            const auto& current = w.results[s.selected];
            for (size_t k = 0; k < w.results.size() && compared.size() < 2; ++k)
                if (k != s.selected && !w.results[k].excluded && canCompare(current, w.results[k]))
                    compared.push_back(k);
        }
        break;
    case Act::check:
        if (t.index != s.selected) {
            if (!std::erase(compared, t.index)) {
                if (compared.size() < 5) compared.push_back(t.index);
                else s.message = "Compare up to six devices. Clear a check first.";
            }
        }
        break;
    case Act::kpi: {
        const auto region = static_cast<FitRegion>(t.index);
        highlight = highlight == region ? FitRegion::none : region;
        if (zoom >= 0 && highlight != FitRegion::none)
            zoom = highlight == FitRegion::subthreshold ? 1 : 0;
        break;
    }
    case Act::resetAll:
        if (!s.readOnly) for (const auto& b : bands) w.reset(s.selected, b.metric, b.branch);
        break;
    case Act::theme:
        s.dark = !s.dark;
        break;
    case Act::zoom:
        zoom = zoom < 0 ? int(t.index) : -1;
        break;
    case Act::loadFiles: return StudioAction::loadFiles;
    case Act::loadFolder: return StudioAction::loadFolder;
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
    case Act::branch:
        if (t.index != (both ? branches.size() : branchIndex)) stageReveal = {};
        both = t.index == branches.size();
        if (!both) branchIndex = t.index;
        break;
    case Act::gate:
        if (!branches.empty()) gate = (gate + 1) % branches.size();
        break;
    case Act::gateStep:
        if (t.index < branches.size()) gate = t.index;
        break;
    case Act::open:
    case Act::save:
    case Act::regime:
    case Act::exports:
        menu = menu == t.act ? Act::none : t.act;
        popover = {};
        if (menu == Act::open && w.results.empty()) menuBox = {pointerX, pointerY, 0, 0};
        break;
    case Act::choice:
        if (menu == Act::regime) {
            menu = Act::none;
            if (!s.readOnly) w.setRegime(s.selected, Regime(t.index), s.message);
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
            setField(t.index % 2 ? Field::upper : Field::lower, t.editorRect(), number(t.index % 2 ? b.right : b.left));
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
        const Override window{b.metric, b.branch, high ? b.left : v, high ? v : b.right, {}};
        if (!w.review(selected, window, error)) return false;
    } else if (!u.commitData(w, value, error))
        return false;
    u.field = Field::none;
    u.touch();
    return true;
}
} // namespace px
