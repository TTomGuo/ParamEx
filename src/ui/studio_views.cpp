#include "studio_impl.h"
#include "platform/files.h"

namespace px {
using namespace ui;

void Studio::Impl::header(Workspace& w) {
    box(s.layout.bar, primary);
    R logo{14, 10, 28, 28};
    add(Mark::fill, logo, 0x1e293b, Tokens::control);
    add(Mark::stroke, logo, 0x24ffffff, Tokens::control);
    add(Mark::tft, logo);
    centerText({50, 0, 58, s.layout.bar.h}, "ParamEx", {Tokens::brand, white, true});
    constexpr Str names[] = {"I–V", "TLM"};
    const size_t counts[]{ivCount, tlmCount};
    constexpr float tabWidth = 84, pillWidth = tabWidth * std::size(names);
    float start = (width - pillWidth) / 2;
    R track{start - 3, 8, pillWidth + 6, 32};
    const float maxSessionW = std::max(0.f, track.x - 114.f - 16.f);
    const bool untitled = s.sessionName.empty() && !w.hasDocument();
    const Str name = s.sessionName.empty() ? (untitled ? "Untitled" : "Unsaved") : Str(s.sessionName);
    const auto shown = middle(measure, name, std::max(0.f, maxSessionW - 16.f), Tokens::small, false);
    const float pillW = std::min(maxSessionW, measure.advance(shown, Tokens::small, false) + 16.f);
    R session{114, 13, pillW, 22};
    add(Mark::fill, session, untitled ? 0x0cffffff : 0x12ffffff, Tokens::pill);
    centerText(session, shown, {Tokens::small, untitled ? 0x78ffffff : 0xc0ffffff, false, 1});
    add(Mark::fill, track, 0x6c000000, Tokens::card);
    add(Mark::stroke, track, 0x18ffffff, Tokens::card);
    for (unsigned i = 0; i < std::size(names); ++i) {
        R r{start + i * tabWidth, 11, tabWidth, 26};
        bool active = s.mode == i;
        if (active)
            box(r, white, Tokens::control);
        else if (r.contains(pointerX, pointerY))
            add(Mark::fill, r, 0x1affffff, Tokens::control);
        auto count = std::to_string(counts[i]);
        float nameW = measure.advance(names[i], 12, true), countW = measure.advance(count, 10);
        float nameX = r.x + (r.w - nameW - 4 - countW) / 2;
        const auto baseline = centerText({nameX, r.y, nameW, r.h}, names[i],
                                         {Tokens::body, active ? colors[primary] : 0xbeffffff, true});
        baselineText({nameX + nameW + 4, r.y, countW, r.h}, baseline, count,
                     {Tokens::caption, active ? colors[muted] : 0x94ffffff, false});
        hit(r, Act::workspace, i);
    }
    R help{width - 38, 12, 24, 24};
    constexpr float saveWidth = 66, exportWidth = 74, gap = 6;
    float bx = help.x - saveWidth - exportWidth - 2 * gap;
    if (!s.updateVersion.empty()) {
        const float space = bx - track.x - track.w - 2 * gap;
        const auto title = middle(measure, "Restart · v" + s.updateVersion, space - 16, 12, true);
        const float pill = measure.advance(title, 12, true) + 16;
        button({bx - gap - pill, 10, pill, 28}, title, Act::restartUpdate, {.active = true});
    }
    for (auto act : {Act::save, Act::exports}) {
        bool exp = act == Act::exports;
        bool enabled = exp ? !w.results.empty() : w.hasDocument();
        R r{bx, 10, exp ? exportWidth : saveWidth, 28};
        add(Mark::fill, r, exp && enabled ? colors[accent] : 0x10ffffff, Tokens::control);
        add(Mark::stroke, r, 0x1affffff, Tokens::control);
        Color ink = enabled ? colors[white] : 0x55ffffff;
        centerText(insetRect(r, {0, 0, 14, 0}), exp ? "Export" : "Save", {Tokens::body, ink, true, 1});
        add(Mark::downChevron, itemRect(r, {7, 0, 14, 28}, true), ink);
        if (enabled) hit(r, act);
        if (menu == act) menuBox = r;
        bx += r.w + gap;
    }
    add(Mark::stroke, help, help.contains(pointerX, pointerY) ? 0xebffffff : 0xa5ffffff, 12);
    centerText(help, "?", {Tokens::brand, white, true, 1});
    hit(help, Act::guide);
}
void Studio::Impl::welcome() {
    const R stage = s.layout.stage;
    const float widthDip = std::min(460.f, stage.w - 64), cx = stage.x + stage.w / 2;
    const size_t rows = std::min<size_t>(5, s.recentSessions.size());
    const float listH = float(rows) * 30, cardH = 162;
    const R card{cx - widthDip / 2, stage.y + (stage.h - cardH - (rows ? 40 + listH : 0)) / 2, widthDip, cardH};
    const bool over = s.dragHover || card.contains(pointerX, pointerY);
    add(Mark::fill, card, over ? colors[selectedFill] : 0xf8fbfd, Tokens::card);
    add(over ? Mark::highlight : Mark::stroke, card, over ? colors[accent] : 0xb9cbd4, Tokens::card, 1);
    hit(card, Act::open);
    add(Mark::folder, {cx - 17, card.y + 18, 34, 27}, over ? colors[accent] : colors[muted]);
    centerText({card.x, card.y + 53, card.w, 23}, s.dragHover ? "Drop to open" : "Drop files or folders",
               {Tokens::brand, primary, true, 1});
    centerText({card.x, card.y + 78, card.w, 18}, "CSV · XLSX · TXT · .paramex — auto-routed to I–V & TLM",
               {Tokens::small, muted, false, 1});
    button({cx - 108, card.y + 114, 104, 28}, "Open files…", Act::loadFiles);
    button({cx + 4, card.y + 114, 104, 28}, "Open folder…", Act::loadFolder);
    const R list{card.x, card.y + card.h + 40, card.w, listH};
    if (rows) {
        centerText({list.x, list.y - 24, list.w, 20}, "Recent sessions", {Tokens::small, muted, true, 1});
        plate(list, white, edge, Tokens::card);
    }
    for (size_t i = 0; i < rows; ++i) {
        const R row{list.x, list.y + float(i) * 30, list.w, 30};
        const bool rowOver = row.contains(pointerX, pointerY);
        if (rowOver) box(insetRect(row, {2, 1, 2, 1}), pressed ? selectedFill : raised, Tokens::control);
        if (i) line(row.x + 10, row.y, row.x + row.w - 10, row.y, divider);
        const R remove{row.x + row.w - 28, row.y + 5, 20, 20};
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
            plate(remove, removeOver ? selectedFill : white, edge, Tokens::pill);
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
    const R workspace{0, s.layout.bar.h, width, height - s.layout.bar.h};
    add(Mark::fill, workspace, 0x28000f30);
    add(Mark::highlight, insetRect(workspace, {8, 8, 8, 8}), colors[accent], Tokens::card);
    const R card{(width - 260) / 2, workspace.y + (workspace.h - 56) / 2, 260, 56};
    plate(card, white, edge, Tokens::card);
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
        s.guideTab = s.tlm ? 2 : s.outputView ? 1 : 0;
        guideScroll = 0;
        s.guideOpen = true;
        break;
    case Act::guideTab:
        s.guideTab = t.index == guideIvMode ? (s.guideTab == 1 ? 1 : 0) : t.index;
        guideScroll = 0;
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
        if (!s.readOnly && s.tlm && gate < branches.size()) {
            w.reset(s.selected, "TLM", branches[gate]);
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
        if (parseNumber(value, v)) {
            if (v == (high ? b.right : b.left)) {
                u.field = Field::none;
                u.touch();
                return true;
            }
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
