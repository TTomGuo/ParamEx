#include "studio_impl.h"
#include "platform/files.h"
#include "core/version.h"

namespace px {
using namespace ui;

void Studio::Impl::tools(float right, float y, bool caption) {
    const R help{right - 30, y, 30, 28};
    const float w = caption ? 82.f : 30.f;
    const R theme{help.x - 6 - w, y, w, 28};
    for (auto r : {help, theme}) {
        add(Mark::fill, r, themeColors[1][surface], Tokens::control);
        add(Mark::stroke, r, themeColors[1][r.contains(pointerX, pointerY) ? accent : edge], Tokens::control);
    }
    add(Mark::theme, {theme.x, y, 30, 28}, colors[white]);
    if (caption) centerText({theme.x + 33, y, 48, 28}, s.dark ? "Light" : "Dark", {12, white, true});
    centerText(help, "?", {14, white, true, 1});
    hit(theme, Act::theme);
    hit(help, Act::guide);
}
void Studio::Impl::header(Workspace& w) {
    const float left = s.layout.rail.w;
    add(Mark::tft, {14, 12, 28, 28});
    centerText({52, 5, 90, 23}, "ParamEx", {15, white, true});
    const Str name = s.sessionName.empty() ? (w.hasDocument() ? "Unsaved" : "Untitled") : Str(s.sessionName);
    centerText({52, 26, left - 138, 18}, middle(measure, name, left - 138, 10.5f, false),
               {10.5f, white});
    tools(left - 12, 12, false);
    const float tab = (left - 28) / 2;
    box({11, 53, left - 22, 34}, railPanel, 8);
    for (unsigned i = 0; i < 2; ++i) {
        R r{14 + i * tab, 56, tab, 28};
        if (s.mode == i || r.contains(pointerX, pointerY))
            box(r, s.mode == i ? actionFill : actionHover, Tokens::control);
        centerText(r, (i ? "TLM · " : "I–V · ") + std::to_string(i ? tlmCount : ivCount), {12, white, true, 1});
        hit(r, Act::workspace, i);
    }
}
void Studio::Impl::welcome() {
    const R stage = s.layout.stage;

    const float x = 32, y = height / 2 - 64, span = stage.x - 2 * x;
    add(Mark::tft, {x, y, 48, 48});
    centerText({x, y + 62, 112, 34}, "ParamEx", {24, white, true});
    box({x + 116, y + 68, 60, 23}, railPanel, Tokens::control);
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
    const R card{cx - widthDip / 2, (height - cardH - (rows ? 60 + listH : 0)) / 2, widthDip, cardH};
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
void Studio::Impl::setTab(Workspace& w, size_t index) {
    if (s.mode == index) return;
    s.mode = index;
    change();
    tableScroll = 0;
    lastTableRow = -1;
    s.tlm = index == 1;
    lists(w);
}
StudioAction Studio::Impl::activate(Workspace& w, const Target& t) {
    dirty = true;
    switch (t.act) {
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
    case Act::guideSection:
        selectGuidePage(t.index == 0 ? guideIvMode : t.index + 1);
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
        setTab(w, t.index);
        break;
    case Act::sweep:
        sweep = t.index != 0;
        break;
    case Act::branch:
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
    case Act::exports:
        menu = menu == t.act ? Act::none : t.act;
        if (menu == Act::open && w.results.empty()) menuBox = {pointerX, pointerY, 0, 0};
        break;
    case Act::choice:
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
            boundIndex = t.index / 2;
            auto& b = bands[boundIndex];
            setField(t.index % 2 ? Field::upper : Field::lower, t.r, number(t.index % 2 ? b.right : b.left));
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
