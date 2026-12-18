#include "studio_impl.h"
#include "core/utf.h"
#include "platform/files.h"
#include <cstdlib>
#include <numeric>

namespace px {
using namespace ui;
namespace {
bool sameGroup(const Result& a, const Result& b) {
    return a.cohort == b.cohort && a.substrate == b.substrate;
}
RemovalScope scopeFor(Act act) {
    return act == Act::group    ? RemovalScope::group
           : act == Act::device ? RemovalScope::device
                                : RemovalScope::source;
}
bool failed(const Result& r) {
    return r.analysis.metrics.empty() && !r.analysis.diagnostics.empty();
}
auto* memberDevice(auto& w, size_t row, const Result& group) {
    return w.results[row].inTlmGroup(group.cohort, group.substrate) ? w.device(row) : nullptr;
}
Text diagnostic(const Result& r, Str branch) {
    auto describe = [&](Str raw) {
        auto text = diagnosticText(raw);
        return r.sweep.empty() ? text : r.sweep + " · " + text;
    };
    if (r.family == "TLM") {
        if (const auto* fit = findMetric(r, "Rsh", branch); fit && fit->status == "Err")
            return describe(fit->reason);
    }
    if (!r.analysis.diagnostics.empty()) return describe(r.analysis.diagnostics.front());
    for (const auto& m : r.analysis.metrics)
        if ((branch.empty() || m.branch == branch) && !m.reason.empty() &&
            (m.status == "Warn" || m.status == "Err"))
            return describe(m.reason);
    return {};
}
size_t fitLine(DirectWriteMeasurer& measure, Str text, float width, float size) {
    text = text.substr(0, text.find_first_of("\r\n"));
    auto fits = [&](size_t end) { return measure.layout(text.substr(0, end), size, false).advance <= width; };
    size_t lo = 0, hi = text.size();
    if (fits(hi)) return hi;
    while (lo < hi) {
        const auto mid = lo + (hi - lo + 1) / 2;
        const auto end = utf8Ceil(text, mid);
        if (fits(end))
            lo = end;
        else
            hi = mid - 1;
    }
    const auto space = text.rfind(' ', lo);
    return space == Str::npos || space == 0 ? lo : space;
}
Geometry geometryAt(const Workspace& w, size_t row) {
    if (row < w.results.size() && w.results[row].fitGeometry) return *w.results[row].fitGeometry;
    auto* c = w.cohort(row);
    if (!c) return {};
    if (auto* d = w.device(row)) return inheritGeometry(c->geometry, d->geometry);
    Geometry g = c->geometry;
    bool first = true;
    for (size_t k = 0; k < w.results.size(); ++k) {
        auto* d = memberDevice(w, k, w.results[row]);
        if (!d) continue;
        const auto& fit = w.results[k].fitGeometry;
        auto member = fit ? *fit : inheritGeometry(c->geometry, d->geometry);
        if (first)
            g = member;
        else {
            if (g.widthUm != member.widthUm) g.widthUm = missing;
            if (resolvedCi(g) != resolvedCi(member)) {
                g.ci = missing;
                g.ciSource = "Manual";
            }
        }
        first = false;
    }
    return g;
}
double gateVoltage(Str br) {
    double v;
    return br.starts_with("VGS=") && br.ends_with(" V") && parseNumber(br.substr(4, br.size() - 6), v) ? v
                                                                                                       : missing;
}
double gateMidpoint(double a, double b) {
    // Use integer decimal ticks when both gates round-trip. Even (-0.4 + -0.2) / 2 can miss -0.3.
    // Binary64 represents powers of ten through 10^22 and sums of two 52-bit integers exactly.
    for (double scale = 1; scale <= 1e22; scale *= 10) {
        const double x = std::round(a * scale), y = std::round(b * scale);
        if (std::max(std::abs(x), std::abs(y)) > 0x1p52) break;
        if (x / scale == a && y / scale == b) return (x + y) / (2 * scale);
    }
    return std::midpoint(a, b);
}
constexpr float labelWidth = 76, valueOffset = labelWidth + 8;
constexpr float rowGap = 7, rowStep = Tokens::controlH + rowGap;
constexpr float addGap = 6, addButtonH = 24;
constexpr size_t maxLayers = 4;
size_t layerRows(const Geometry& g, size_t inheritedRows) {
    return std::clamp<size_t>(std::max(g.layers.size(), inheritedRows), 1, maxLayers);
}
void selectCompleteStack(Geometry& g) {
    if (stackCi(g.layers) > 0) {
        g.ci = missing;
        g.ciSource = "Stack";
    }
}
struct Parameter {
    Field id;
    double Geometry::* member;
};
constexpr Parameter parameters[] = {{Field::width, &Geometry::widthUm}, {Field::length, &Geometry::lengthUm},
                                    {Field::ci, &Geometry::ci},         {Field::epsilon, nullptr},
                                    {Field::thickness, nullptr},        {Field::gateValue, nullptr},
                                    {Field::fallback, nullptr}};
const Parameter& parameter(Field f) {
    for (const auto& p : parameters)
        if (p.id == f) return p;
    std::abort(); // Only parameter field targets enter this path.
}
double fieldValue(const Geometry& g, const Parameter& p, double gate, double fallback, size_t layer) {
    if (p.id == Field::epsilon || p.id == Field::thickness) {
        if (layer >= g.layers.size()) return missing;
        return p.id == Field::epsilon ? g.layers[layer].epsilonR : g.layers[layer].thicknessNm;
    }
    if (p.id == Field::gateValue) return gate;
    if (p.id == Field::fallback) return fallback;
    return p.id == Field::ci ? resolvedCi(g) : g.*p.member;
}
} // namespace
Text ui::middle(DirectWriteMeasurer& measure, Str name, float width, float size, bool bold) {
    auto fits = [&](Str text) { return measure.advance(text, size, bold) <= width; };
    if (fits(name)) return Text(name);
    if (!fits("…")) return {};
    auto shorten = [&](size_t keep) {
        const auto left = utf8Floor(name, (keep + 1) / 2);
        const auto right = utf8Ceil(name, name.size() - keep / 2);
        return Text(name.substr(0, left)).append("…").append(name.substr(right));
    };
    size_t low = 0, high = name.size() - 1;
    while (low < high) {
        const auto keep = low + (high - low + 1) / 2;
        if (fits(shorten(keep)))
            low = keep;
        else
            high = keep - 1;
    }
    return shorten(low);
}
bool ui::canCompare(const Result& active, const Result& candidate) {
    if (active.family != "Transfer" || candidate.family != "Transfer" || active.excluded || candidate.excluded ||
        sameDevice(active, candidate))
        return false;
    const auto measured = [](const Result& row) {
        return std::ranges::any_of(curvesFor(row, "Id"), [](const Curve& c) {
            return std::ranges::any_of(c.points, [](Point p) { return std::isfinite(p.x) && std::isfinite(p.y); });
        });
    };
    return measured(active) && measured(candidate);
}
void Studio::Impl::lists(Workspace& w) {
    fets.clear();
    tlmGroups.clear();
    tree.clear();
    branches.clear();
    activeDevice = 0;
    bool selectedVisible = false;
    auto& rows = w.results;
    // Aggregate results follow the raw files. A wholly failed group has only raw results.
    for (size_t i = 0; i < rows.size(); ++i) {
        if (rows[i].family != "TLM") continue;
        auto head = std::find_if(tlmGroups.begin(), tlmGroups.end(),
                                 [&](const DeviceRow& d) { return sameGroup(rows[d.first], rows[i]); });
        if (head == tlmGroups.end())
            tlmGroups.push_back({i, i + 1});
        else if (rows[i].source.empty())
            *head = {i, i + 1};
    }
    for (size_t i = 0; i < rows.size();) {
        size_t first = i++;
        while (i < rows.size() && sameDevice(rows[first], rows[i])) ++i;
        while (first < i && (rows[first].family == "TLM" || rows[first].source.empty())) ++first;
        if (first < i) fets.push_back({first, i});
    }
    const bool tlmOnly = fets.empty() && !tlmGroups.empty();
    if (!showSwitcher() && s.tlm != tlmOnly) enterTab(tlmOnly, Str::npos);
    devices = s.tlm ? tlmGroups : fets;
    for (size_t n = 0; n < devices.size(); ++n) {
        if (s.tlm) {
            const auto i = devices[n].first;
            const auto& group = rows[i];
            tree.push_back({Act::group, i});
            if (s.selected < rows.size() && sameGroup(rows[s.selected], group) &&
                (rows[s.selected].family == "TLM" || failed(rows[s.selected]))) {
                selectedVisible = true;
                activeDevice = n;
                if (lastSelected == Str::npos && s.selected != i) std::erase(folded, i);
            }
            if (std::find(folded.begin(), folded.end(), i) != folded.end()) continue;
            for (size_t k = 0; k < rows.size(); ++k) {
                auto& r = rows[k];
                if (r.source.empty() || !sameGroup(r, group) || (r.family != "TLM" && !failed(r))) continue;
                tree.push_back({Act::member, k});
            }
            continue;
        }
        const auto [first, end] = devices[n];
        if (s.selected >= first && s.selected < end && rows[s.selected].family != "TLM") {
            selectedVisible = true;
            activeDevice = n;
        }
        size_t main = first;
        for (size_t k = first; k < end; ++k)
            if (rows[k].family == "Transfer") {
                main = k;
                break;
            }
        const size_t parent = tree.size();
        tree.push_back({Act::device, main});
        for (size_t k = first; k < end; ++k) {
            const auto& a = rows[k];
            if (k == main || a.family == "TLM") continue;
            if (rows[main].family == "Transfer" && a.family == "Output" && !failed(a) &&
                tree[parent].output == Str::npos)
                tree[parent].output = k;
            else
                tree.push_back({Act::member, k});
        }
    }
    if (!query.empty() || filter) {
        const auto needle = asciiLower(query);
        std::erase_if(tree, [&](const TreeRow& entry) {
            const auto& r = rows[entry.row];
            if (!needle.empty() &&
                asciiLower(r.device + " " + r.substrate + " " + r.source).find(needle) == Str::npos)
                return true;
            if (!filter) return false;
            const auto manual = [&] { return std::ranges::any_of(r.analysis.metrics, &Metric::manual); };
            if (filter == 2) return !manual();
            const bool flagged = r.excluded || status(r) != State::ok;
            return filter == 3 ? !flagged : flagged || manual();
        });
    }
    if (!selectedVisible) {
        if (devices.empty())
            s.selected = rows.size();
        else
            selectDevice(w, devices.front().first);
    }
    s.outputView = !s.tlm && s.selected < rows.size() && rows[s.selected].family == "Output";
    overlay.clear();
    compareEnabled = transferActive(w) && std::ranges::any_of(rows, [&](const Result& other) {
                         return canCompare(rows[s.selected], other);
                     });
    if (!compareEnabled) {
        comparing = false;
        compared.clear();
    }
    if (s.selected >= rows.size()) return;
    auto& r = rows[s.selected];
    overlay.push_back(&r);
    std::erase_if(compared,
                  [&](size_t i) { return i == s.selected || i >= rows.size() || !canCompare(r, rows[i]); });
    if (comparing)
        for (size_t i : compared) overlay.push_back(&rows[i]);
    if (r.family == "TLM") {
        for (const auto& step : r.analysis.tlmGates) branches.push_back(step.branch);
    } else {
        Str key = r.family == "Transfer" ? "Id" : "Output";
        for (const auto& c : curvesFor(r, key)) branches.push_back(c.branch);
    }
    if (gate >= branches.size()) gate = 0;
    if (branchIndex >= branches.size()) {
        branchIndex = 0;
        branchPill = {};
    }
    // The last pair may have only a Forward sweep.
    if (branchIndex / 2 * 2 + 1 >= branches.size()) {
        both = false;
        branchPill = {};
    }
}
void Studio::Impl::rail(Workspace& w) {
    auto r = s.layout.rail;
    const bool compact = r.w == Tokens::collapsedRailW;
    if (!compact) r.w = Tokens::railW;
    if (!r.w) return;
    constexpr float inset = 10, gap = 8;
    const float x = r.x + inset, ww = r.w - 2 * inset;
    constexpr float rowH = 50;
    float top = r.y + gap;
    const R open{x, r.y + r.h - gap - Tokens::controlH, ww, Tokens::controlH};
    float bottom = open.y - 2 * gap;
    line(r.x, bottom + gap, r.x + r.w, bottom + gap, edge);
    compactButton(open, compact ? "" : "Open Lot", Act::open, 0, compact ? Chevron::none : Chevron::down);
    if (menu == Act::open) menuBox = open;
    if (!compact) {
        if (showSwitcher()) {
            box({x, top, ww, Tokens::headerH}, raised, Tokens::control);
            const float tabW = (ww - 6) / 2;
            beginSegments(workspacePill, x + 3);
            segment({x + 3, top + 3, tabW, 28}, "FET · " + std::to_string(fets.size()), Act::workspace, 0, !s.tlm);
            segment({x + 3 + tabW, top + 3, tabW, 28}, "TLM · " + std::to_string(tlmGroups.size()), Act::workspace,
                    1, s.tlm);
            top += Tokens::headerH + gap;
        }
        const R search{x, top, ww, Tokens::controlH};
        plate(search, surface, edge, Tokens::pill);
        if (searching) add(Mark::highlight, search, colors[accent], Tokens::pill);
        constexpr float pad = 26;
        add(Mark::search, {x, top, pad, search.h}, colors[muted]);
        R input{x + pad, top, ww - 2 * pad, search.h};
        const auto text = middle(measure, query, input.w - 3, Tokens::body, false);
        if (searching) {
            constexpr float h = Tokens::body + 4;
            const R caret{input.x + measure.advance(text, Tokens::body), top + (search.h - h) / 2, 1.5f, h};
            add(Mark::caret, caret, colors[accent]).live = true;
            if (query.empty()) input = insetRect(input, {4, 0, 0, 0});
        }
        const Str placeholder = s.tlm ? "Filter TLM…" : "Filter FETs…";
        centerText(input, query.empty() ? placeholder : Str(text),
                   {Tokens::body, query.empty() ? muted : primary});
        hit({search.x, search.y, search.w - (query.empty() ? 0 : 24), search.h}, Act::search);
        if (!query.empty()) {
            const R clear{x + ww - 24, top + 4, 20, 20};
            if (hovered(clear, Act::clearSearch)) box(clear, raised, Tokens::pill);
            add(Mark::close, clear, colors[muted]);
            hit(clear, Act::clearSearch);
        }
        top += search.h + gap;
        beginSegments(filterPill, x);
        const Text tabs[]{"All " + std::to_string(devices.size()), "Auto", "Manual", "Flagged"};
        // Reserve the larger count across both tabs, including when a query hides rows.
        const Text widest = "All " + std::to_string(std::max(fets.size(), tlmGroups.size()));
        float widths[std::size(tabs)], spare = ww;
        for (size_t i = 0; i < std::size(tabs); ++i) {
            widths[i] = measure.advance(i ? tabs[i] : widest, Tokens::body, true);
            spare -= widths[i];
        }
        const float padding = spare / std::size(tabs);
        float left = x;
        for (size_t i = 0; i < std::size(tabs); ++i) {
            const float right = i + 1 == std::size(tabs) ? x + ww : left + widths[i] + padding;
            segment({left, top, right - left, 24}, tabs[i], Act::filter, i, filter == i);
            left = right;
        }
        top += 24 + gap;
        line(r.x, top, r.x + r.w, top, divider);
        top += gap;
        if (tree.empty()) {
            const Str empty = s.tlm ? "No TLM arrays" : "No FET devices";
            const Str noMatch = s.tlm ? "No matching TLM arrays" : "No matching FETs";
            centerText({x, top, ww, 36}, devices.empty() ? empty : noMatch, {12, muted});
        }
    }
    railNotice.box = {};
    if (!compact && s.selected < w.results.size()) {
        const auto& data = w.results[s.selected];
        const Str br = branches.empty() ? Str{} : branches[data.family == "Transfer" ? branchIndex : gate];
        Text problem = diagnostic(data, br);
        for (const auto& warning : w.sourceWarnings) {
            if (warning.input != data.origin.input) continue;
            if (!problem.empty()) problem += "\n";
            problem += fileName(warning.source) + " · " + warning.reason;
        }
        if (data.family == "TLM" && data.source.empty() && problem.empty()) {
            for (const auto& member : w.results)
                if (sameGroup(member, data) && failed(member) && !member.excluded) {
                    problem = member.device + " · " + diagnostic(member, {});
                    break;
                }
        }
        if (!s.message.empty() || !problem.empty()) {
            const bool error = !problem.empty() && status(data, br) == State::error;
            if (!problem.empty() && !s.message.empty()) problem.append("\n").append(s.message);
            const float noticeTop = top + rowH + Tokens::gap;
            notice({x, noticeTop, ww, bottom - noticeTop}, problem.empty() ? Str(s.message) : Str(problem),
                   problem.empty() ? infoFill
                   : error         ? errorFill
                                   : warnFill,
                   problem.empty() ? infoInk
                   : error         ? rose
                                   : warnInk,
                   &railNotice);
            bottom = railNotice.box.y - Tokens::gap;
        }
    }
    const int previousCapacity = railCapacity;
    railCapacity = std::max(0, static_cast<int>((bottom - top) / rowH));
    if ((lastSelected != s.selected || railCapacity < previousCapacity) && !devices.empty()) scrollSelection();
    railScroll = std::clamp(railScroll, 0, std::max(0, static_cast<int>(tree.size()) - railCapacity));
    int visible = std::min(railCapacity, static_cast<int>(tree.size()));
    if (visible && tree.size() > size_t(visible)) {
        float scale = rowH * visible / tree.size();
        box({r.w - 4, top + railScroll * scale, 2.5f, visible * scale}, gray, 1);
    }
    // Reserve the card behind all row labels, including the rows it passes through.
    const size_t card = items.size();
    box({}, selectedFill, Tokens::pill);
    if (selectionScroll != railScroll) selectionPill = {-1};
    selectionScroll = railScroll;
    for (int j = 0; j < visible; ++j) {
        const auto entry = tree[static_cast<size_t>(railScroll + j)];
        const auto& data = w.results[entry.row];
        const float y = top + j * rowH;
        R item{x, y, ww, rowH - 3};
        auto centered = [&](float h) { return item.y + (item.h - h) / 2; };
        bool active =
            s.selected < w.results.size() &&
            (entry.row == s.selected || (entry.act == Act::device && sameDevice(data, w.results[s.selected])));
        if (active && !items[card].r.w) {
            if (lastSelected == s.selected && selectionPill.to != y) selectionPill = {-1};
            items[card].r = {x, animate(selectionPill, y, 180), ww, item.h};
        } else if (active) {
            box(item, selectedFill, Tokens::pill);
        } else
            hoverBox(item, entry.act, entry.row);
        if (compact) {
            hit(item, entry.act, entry.row);
            centerText(item, std::to_string(railScroll + j + 1), {12, active ? shade : muted, active, 1});
            continue;
        }
        rowHover.push_back(exposed(item, entry.act));
        const bool companion = entry.output != Str::npos && s.selected == entry.output;
        const auto& row = companion ? w.results[s.selected] : data;
        auto state = status(row);
        const bool manual = std::ranges::any_of(row.analysis.metrics, &Metric::manual);
        Text name = entry.act == Act::member ? fileName(data.source) : data.device;
        if (entry.act == Act::member && !data.sweep.empty() && data.sweep != name)
            name.append(" · ").append(data.sweep);
        const float actionX = x + ww - 18;
        // The primary row action owns the space between the fold and trailing controls.
        const bool group = entry.act == Act::group;
        const auto primaryHit = targets.size();
        hit(group ? insetRect(item, {34, 0, 0, 0}) : item, entry.act, entry.row);
        if (comparing && (s.selected == entry.row || canCompare(w.results[s.selected], row))) {
            const auto it = std::ranges::find(overlay, &row);
            const R check{actionX - 8, y + 27, 16, 16};
            if (it == overlay.end())
                border(check, muted, 4);
            else {
                box(check, seriesInk[it - overlay.begin()], 4);
                line(check.x + 4, check.y + 8, check.x + 7, check.y + 11, checkInk, 1.5f);
                line(check.x + 7, check.y + 11, check.x + 12, check.y + 5, checkInk, 1.5f);
            }
            hit({actionX - 12, y + 23, 24, 24}, Act::check, entry.row);
        } else if (!s.readOnly && hovered(item, entry.act)) {
            R remove{actionX - 10, y + 23, 20, 20};
            bool hover = remove.contains(pointerX, pointerY);
            if (hover) box(remove, selectedFill, Tokens::pill);
            add(Mark::close, remove, colors[hover ? rose : muted]);
            hit(remove, Act::remove, static_cast<size_t>(railScroll + j));
        }
        if (group) {
            bool expanded = std::ranges::find(folded, entry.row) == folded.end();
            name = fileName(data.substrate);
            if (name.empty() || name == ".") name = "Length series";
            R chevron = itemRect(item, {18, 3, 16, 22});
            add(expanded ? Mark::downChevron : Mark::rightChevron, chevron, colors[muted]);
            hit({item.x, item.y, 34, item.h}, Act::fold, entry.row);
            if (state == State::ok && std::any_of(w.results.begin(), w.results.end(), [&](const Result& member) {
                    return sameGroup(member, data) && failed(member);
                }))
                state = State::warn;
        }
        const Ink dot = data.excluded           ? gray
                        : state == State::error ? errorInk
                        : state == State::ok    ? (manual ? accent : okInk)
                                                : warnInk;
        add(Mark::dot, {x + 12, centered(0)}, colors[dot], 3.5f);
        // Keep Out at the right edge above the check or remove action. Badges grow left.
        float right = x + ww - 8;
        if (const auto k = entry.output; k != Str::npos) {
            const R tag{right - 28, y + 5, 28, 18};
            plate(tag, companion ? selectedFill : raised, companion ? accent : edge, Tokens::pill);
            centerText(tag, "Out", {10, companion ? primary : muted, true, 1});
            hit(tag, Act::member, k);
            right -= 34;
        }
        auto& primaryRow = targets[primaryHit].r;
        for (const auto& child : std::span(targets).subspan(primaryHit + 1))
            if (child.act != Act::fold) primaryRow.w = std::min(primaryRow.w, child.r.x - primaryRow.x);
        if (data.excluded || state != State::ok)
            right = badge({right - 56, y + 5, 56, 18}, data.excluded ? State::excluded : state, {}, true) - 6;
        const float nameX = x + (group || entry.act == Act::member ? 34 : 23);
        const float nameW = right - nameX;
        name = middle(measure, name, nameW, Tokens::body, active);
        centerText({nameX, item.y + 5, nameW, 18}, name, {Tokens::body, data.excluded ? muted : primary, active});
        const bool tr = row.family == "Transfer";
        const Str br = (companion || entry.row == s.selected) && !branches.empty()
                           ? branches[tr ? branchIndex : gate]
                           : Str{};
        auto value = [&](Str key, double scale = 1.) {
            auto* m = findMetric(row, key, br);
            return fmt(m ? m->value * scale : missing, 3);
        };
        Text summary;
        if (row.excluded)
            summary = "Excluded";
        else if (row.analysis.curves.empty())
            summary = "No valid data";
        else if (group) {
            size_t lengths = 0;
            for (const auto& c : curvesFor(row, "RtotW"))
                if (br.empty() || c.branch == br) lengths = std::max(lengths, c.points.size());
            summary = "R_{c}·W " + value("RcW") + " Ω·cm · " + std::to_string(lengths) + " lengths";
        } else if (row.family == "TLM")
            summary = "L " + fmt(row.lengthUm) + " µm";
        else if (tr)
            summary = "µ " + value(findMetric(row, "mu_lin", br) ? "mu_lin" : "mu_sat") + " · V_{TH} " +
                      value("VT") + " V";
        else
            summary = "g_{ds} " + value("gds", 1e6) + " µS · V_{A} " + value("VA") + " V";
        const float space = actionX - 16 - nameX;
        centerText({nameX, y + 23, space, 16}, middle(measure, summary, space, 11.f, false), {11.f, muted});
    }
    if (!items[card].r.w) selectionPill = {-1};
}
R Studio::Impl::notice(R area, Str text, Ink fill, Ink ink, NoticeScroll* scroll) {
    const float step = measure.layout("M", Tokens::small, false).height + 1;
    const float lineWidth = area.w - 22;
    Vector<Str> lines;
    while (!text.empty()) {
        const auto start = text.find_first_not_of(" \r\n");
        if (start == Str::npos) break;
        text.remove_prefix(start);
        const auto cut = fitLine(measure, text, lineWidth, Tokens::small);
        if (!cut) break;
        lines.push_back(text.substr(0, cut));
        text.remove_prefix(cut);
    }
    const int shown = std::clamp(int((area.h - 14) / step), 0, int(lines.size()));
    const float h = step * shown + 14;
    const R rect{area.x, area.y + area.h - h, area.w, h};
    box(rect, fill, Tokens::control);
    if (scroll) border(rect, edge, Tokens::control);
    const int max = int(lines.size()) - shown;
    const int offset = scroll ? std::clamp(scroll->offset, 0, max) : 0;
    if (scroll) *scroll = {rect, offset, max};
    for (int i = 0; i < shown; ++i)
        centerText({area.x + 9, rect.y + 7 + i * step, lineWidth, step}, lines[offset + i], {Tokens::small, ink});
    if (scroll && max) {
        const float unit = (h - 12) / float(lines.size());
        box({area.x + area.w - 7, rect.y + 6 + offset * unit, 3, shown * unit}, ink, 1.5f);
    }
    return rect;
}
Studio::Impl::R Studio::Impl::inspectorInput(Target target, Str unit, bool enabled) {
    const auto cell = target.r;
    const bool editable = enabled && !s.readOnly;
    plate(cell, editable ? raised : bg, edge, Tokens::control);
    if (!unit.empty()) target.suffix = measure.advance(unit, 11) + 12;
    if (editable) control(target, items.size() - 1, {}, Feedback::input);
    if (!unit.empty()) {
        const auto digits = measure.layout("0", 12, true);
        const float baseline = centeredLine(cell, digits).y + digits.baseline;
        baselineText({cell.x + cell.w - target.suffix, cell.y, target.suffix - 9, cell.h}, baseline, unit,
                     {11, muted, false, 2});
    }
    return target.editorRect();
}
bool Studio::Impl::edits(const Target& target) const {
    if (field == Field::lower || field == Field::upper)
        return target.act == Act::bound && target.index == boundIndex * 2 + (field == Field::upper) &&
               inspectorBound == (target.r.x >= s.layout.inspector.x);
    return target.act == Act::edit && target.index == size_t(field) && target.series == editLayer;
}
void Studio::Impl::scrollInspector(float distance) {
    if (field != Field::none || !inspectorMax) return;
    inspectorScroll = std::clamp(inspectorScroll + distance, 0.f, inspectorMax);
    touch();
}
void Studio::Impl::inspector(Workspace& w) {
    const R panel = s.layout.inspector;
    if (!panel.w) return;
    R r = panel;
    r.w = Tokens::inspectorW;
    sidePanel(r, compactInspector);
    const bool hasFooter = s.selected < w.results.size() && !w.results[s.selected].source.empty();
    const float footer = panel.y + panel.h - (hasFooter ? Tokens::controlH + 16 : 0);
    const R viewport{panel.x, panel.y, panel.w, std::max(0.f, footer - panel.y - Tokens::gap)};
    const float bottom = viewport.y + viewport.h;
    inspectorPage = std::max(0.f, viewport.h - rowStep);
    const auto first = targets.size(), clip = items.size();
    add(Mark::clip, viewport);
    auto drawBody = [&] {
        R content = r;
        content.y -= inspectorScroll;
        return inspectorBody(w, content) + inspectorScroll;
    };
    inspectorMax = std::max(0.f, drawBody() - bottom);
    float offset = std::min(inspectorScroll, inspectorMax);
    // A native editor must follow its field when a resize pushes the field past the footer.
    if (field != Field::none) {
        for (const auto& t : std::span(targets).subspan(first)) {
            if (!edits(t)) continue;
            const float visibleY = std::clamp(t.r.y, viewport.y, std::max(viewport.y, bottom - t.r.h));
            offset = std::clamp(inspectorScroll + t.r.y - visibleY, 0.f, inspectorMax);
            break;
        }
    }
    if (offset != inspectorScroll) {
        inspectorScroll = offset;
        targets.resize(first);
        items.resize(clip + 1);
        drawBody();
    }
    add(Mark::endClip, {});
    if (inspectorMax > 0) {
        // The cached backdrop and live controls replay separately. Keep both clip marks with the controls.
        for (auto& item : std::span(items).subspan(clip)) item.live = true;
        const float scale = viewport.h / (viewport.h + inspectorMax);
        box({r.x + r.w - 6, viewport.y + inspectorScroll * scale, 3, viewport.h * scale}, gray, 1.5f);
    }
    targets.erase(std::remove_if(targets.begin() + first, targets.end(),
                                 [&](const Target& t) {
                                     return t.r.y < viewport.y || t.r.y + t.r.h > bottom || t.r.x + t.r.w > width;
                                 }),
                  targets.end());
    // Apply feedback only to surviving cells, after both nested clips and any scroll correction.
    for (const auto& target : std::span(targets).subspan(first))
        if (target.feedback != Feedback::none) tint(target);
    if (hasFooter) {
        const R exclude{r.x + Tokens::inspectorPad, footer + 8, r.w - 2 * Tokens::inspectorPad, Tokens::controlH};
        line(r.x, footer, width, footer, edge);
        plate(exclude, raised, edge, 6);
        centerText(exclude, w.results[s.selected].excluded ? "Include Device" : "Exclude Device",
                   {12, errorInk, true, 1});
        if (!s.readOnly && exclude.x + exclude.w <= width) hit(exclude, Act::exclude);
    }
}
float Studio::Impl::inspectorBody(Workspace& w, R r) {
    const float x = r.x + Tokens::inspectorPad, ww = r.w - 2 * Tokens::inspectorPad;
    const float valueX = x + valueOffset, valueW = ww - valueOffset;
    const auto g = geometryAt(w, s.selected);
    const bool available = s.selected < w.results.size();
    auto* d = w.device(s.selected);
    float y = r.y + 42;
    centerText({x, r.y + 8, 128, 32}, "Device Geometry", {13, primary, true});
    if (d && !s.tlm && !s.readOnly) {
        R apply{x + ww - 103, r.y + 8, 103, 32};
        centerText(apply, "Apply W/L → All", {11, shade, true, 2});
        hit(apply, Act::apply);
    }
    const double voltage = gate < branches.size() ? gateVoltage(branches[gate]) : missing;
    const bool rawLength =
        s.tlm && available && w.results[s.selected].family == "TLM" && !w.results[s.selected].source.empty();
    auto fieldBox = [&](float xx, float wwCell, Field id, Str name, Str unit, size_t layer = 0) {
        constexpr float h = Tokens::controlH;
        R cell{xx, y, wwCell, h};
        const double v = rawLength && id == Field::length
                             ? w.results[s.selected].lengthUm
                             : fieldValue(g, parameter(id), voltage, w.fallbackVds, layer);
        const bool ohmic = id == Field::gateValue && gate < branches.size() && branches[gate] == "Ohmic";
        const Text value = ohmic ? Text("Ohmic") : fmt(v, 4);
        const bool layerCell = id == Field::epsilon || id == Field::thickness;
        const float pad = layerCell ? measure.advance(name, 11) + 9 : 10;
        const R numberBox =
            inspectorInput({cell, Act::edit, size_t(id), layer, pad}, !ohmic && std::isfinite(v) ? unit : Str{},
                           available && (id != Field::gateValue || std::isfinite(voltage)));
        centerText(layerCell ? R{xx + 4, y, pad - 6, h} : R{x, y, labelWidth, h}, name,
                   {layerCell ? 11.f : 12.f, muted});
        centerText(numberBox, middle(measure, value, numberBox.w, 12, true), {12, primary, true});
    };
    auto row = [&](Field id, Str name, Str unit) {
        fieldBox(valueX, valueW, id, name, unit);
        y += rowStep;
    };
    if (s.tlm && !rawLength)
        row(Field::gateValue, "Gate V_{GS}", "V");
    else if (s.tlm)
        row(Field::length, "Length L", "µm");
    row(Field::width, "Width W", "µm");
    if (!s.tlm) row(Field::length, "Length L", "µm");
    row(Field::ci, "Gate C_{ox}", "nF/cm²");
    if (!s.tlm) {
        const R stack{valueX, y, valueW, Tokens::controlH};
        centerText({x, y, labelWidth, stack.h}, "Dielectric", {12, muted});
        const bool open = stackOpen && !fets.empty();
        const auto first = items.size();
        box(stack, raised, Tokens::control);
        add(Mark::stroke, stack, colors[edge], Tokens::control, 1);
        centerText({valueX + 10, y, valueW - 36, stack.h}, open ? "Hide calculator" : "C_{ox} calculator",
                   {12, shade, true});
        centerText({valueX + valueW - 26, y, 24, stack.h}, open ? "−" : "+", {13, shade, false, 1});
        // Replay the labels with the opaque fill when the window caches the inspector.
        if (!fets.empty()) control({stack, Act::source, 0}, first, {}, Feedback::disclosure);
        y += rowStep;
    }
    const float reveal = animate(stackReveal, stackOpen && !s.tlm, 180);
    if (reveal > 0 && !s.tlm) {
        const float top = y;
        const auto first = targets.size(), clip = items.size();
        if (reveal < 1) add(Mark::clip, r);
        const size_t rows = layerRows(g, inheritedRows);
        constexpr float labelW = 48, gap = 4;
        const float cell = (ww - labelW - 2 * gap - (rows > 1 ? 28 : 0)) / 2;
        const float numericX = x + labelW + gap;
        for (size_t i = 0; i < rows; ++i) {
            if (i) y += gap;
            const Text name = i < g.layers.size() && !g.layers[i].label.empty() ? g.layers[i].label
                                                                                : "L" + std::to_string(i + 1);
            const R labelCell{x, y, labelW, Tokens::controlH};
            inspectorInput({labelCell, Act::edit, size_t(Field::layerLabel), i}, {}, d != nullptr);
            centerText(labelCell, middle(measure, name, labelW - 6, Tokens::small, true),
                       {Tokens::small, muted, true, 1});
            fieldBox(numericX, cell, Field::epsilon, "ε_{r}", "", i);
            fieldBox(numericX + cell + gap, cell, Field::thickness, "t_{ox}", "nm", i);
            if (rows > 1 && d && !s.readOnly) {
                R remove{x + ww - 24, y + 4, 20, 20};
                const auto mark = items.size();
                box({}, selectedFill, Tokens::pill);
                add(Mark::close, remove, colors[muted]);
                control({remove, Act::removeLayer, i}, mark, {}, Feedback::removeLayer);
            }
            y += Tokens::controlH;
        }
        if (d && !s.readOnly) {
            if (rows < maxLayers)
                compactButton({x, y + addGap, ww, addButtonH}, "+ Add layer", Act::addLayer);
            else
                centerText({x + 4, y + addGap, ww - 8, addButtonH}, "Max 4 layers", {Tokens::small, muted});
        }
        y += addGap + addButtonH + 1 + rowGap;
        if (reveal < 1) {
            y = top + (y - top) * reveal;
            // Keep the following link clear of the clipped rows throughout the transition.
            const float bottom = std::max(top, y - rowGap);
            items[clip].r = {r.x, top, r.w, bottom - top};
            add(Mark::endClip, {});
            while (targets.size() > first && targets.back().r.y + targets.back().r.h > bottom) targets.pop_back();
        }
    }
    const bool transfer = d && transferActive(w);
    if (s.tlm ||
        (transfer && !w.results[s.selected].analysis.curves.empty() &&
         (w.results[s.selected].condition.empty() || w.results[s.selected].condition.starts_with("Fallback"))))
        row(Field::fallback, "Fallback V_{DS}", "V");
    if (available && !s.readOnly) {
        R apply{x + ww - 64, y - rowGap, 64, 24};
        centerText(apply, "C_{ox} → All", {11, shade, true, 2});
        hit(apply, Act::applyLotCi);
    }
    return inspectorFits(w, y + 28, transfer);
}
float Studio::Impl::inspectorFits(Workspace& w, float y, bool transfer) {
    auto r = s.layout.inspector;
    r.w = Tokens::inspectorW;
    const float x = r.x + Tokens::inspectorPad, ww = r.w - 2 * Tokens::inspectorPad;
    const float valueX = x + valueOffset, valueW = ww - valueOffset;
    line(r.x, y, width, y, edge);
    if (transfer || !bands.empty()) {
        centerText({x, y + 9, 158, 32}, "Extraction & Fit", {13, primary, true});
        if (!bands.empty()) {
            const R reset{x + ww - 78, y + 9, 78, 32};
            centerText(reset, "Reset to Auto", {11, shade, true, 2});
            if (!s.readOnly) hit(reset, Act::resetAll);
        }
        y += 43;
    }
    if (transfer) {
        const auto current = w.device(s.selected)->geometry.regime;
        centerText({x, y, labelWidth, Tokens::controlH}, "Regime", {12, muted});
        box({valueX, y, valueW, Tokens::controlH}, railBg, Tokens::control);
        beginSegments(regimePill, valueX);
        const float tabW = valueW / std::size(regimeOptions);
        for (size_t i = 0; i < std::size(regimeOptions); ++i) {
            const auto& option = regimeOptions[i];
            segment({valueX + i * tabW, y, tabW, Tokens::controlH}, option.title,
                    s.readOnly ? Act::none : Act::regime, i, current == option.value, 2);
        }
        y += rowStep;
    }
    for (size_t i = 0; i < bands.size(); ++i) {
        const auto& b = bands[i];
        const Str title = b.metric == "SS" ? "SS (V)" : b.metric == "VT" ? "V_{TH} / µ (V)" : "Output (V)";
        centerText({x, y, labelWidth, Tokens::controlH}, title, {12, muted});
        constexpr float gutter = 20;
        const float boxW = (valueW - gutter) / 2;
        centerText({valueX + boxW, y, gutter, Tokens::controlH}, "→", {12, muted, false, 1});
        for (int side : {0, 1}) {
            const R bound{valueX + side * (boxW + gutter), y, boxW, Tokens::controlH};
            const auto index = i * 2 + side;
            const R numberBox = inspectorInput({bound, Act::bound, index, 0, 8}, {}, true);
            const auto value = boundValue(side ? b.right : b.left);
            const float advance = measure.advance(value, Tokens::body, true);
            const float size = advance > numberBox.w ? Tokens::body * (numberBox.w - 1) / advance : Tokens::body;
            add(Mark::boundText, centeredLine(numberBox, measure.layout(value, size, true)), colors[primary], size,
                int(index))
                .inspectorBound = true;
        }
        y += rowStep;
    }
    return y;
}
void Studio::Impl::selectTarget(Workspace& w, Act act, size_t row, size_t series) {
    if (act == Act::member) {
        select(row);
        s.outputView = !s.tlm && w.results[row].family == "Output";
    } else if (act == Act::row) {
        const auto previous = branchIndex;
        select(row);
        branchIndex = previous;
        lists(w);
        selectGate(series);
    } else
        selectDevice(w, row);
}
StudioAction Studio::Impl::dataAction(Workspace& w, const Target& t) {
    if (t.act == Act::fold) {
        const auto pos = std::find(folded.begin(), folded.end(), t.index);
        if (pos == folded.end())
            folded.push_back(t.index);
        else
            folded.erase(pos);
    } else if (t.act == Act::member || t.act == Act::device || t.act == Act::group || t.act == Act::row) {
        selectTarget(w, t.act, t.index, t.series);
    } else if (t.act == Act::source) {
        stackOpen = !stackOpen;
    } else if (s.readOnly) {
        return StudioAction::none;
    } else if (t.act == Act::addLayer || t.act == Act::removeLayer) {
        auto& g = w.device(s.selected)->geometry;
        const auto& shared = w.cohort(s.selected)->geometry.layers;
        const bool inherited = g.layers.empty() && !shared.empty();
        if (t.act == Act::addLayer) {
            // Keep untouched inherited rows inherited: a blank placeholder is not a device override.
            if (inherited)
                inheritedRows = std::max(shared.size(), inheritedRows) + 1;
            else
                g.layers.resize(layerRows(g, 0) + 1);
        } else if (inherited && t.index >= shared.size()) {
            --inheritedRows;
        } else {
            if (inherited) {
                g.layers = shared;
                g.layers.resize(std::max(g.layers.size(), inheritedRows));
            }
            inheritedRows = 0;
            const bool blank = g.layers[t.index].blank();
            g.layers.erase(g.layers.begin() + t.index);
            if (!blank) {
                // A stack of placeholders cannot mask the cohort after a save/reopen.
                if (!shared.empty() && std::ranges::all_of(g.layers, &DielectricLayer::blank)) g.layers.clear();
                selectCompleteStack(g);
            }
        }
        w.recompute();
    } else if (t.act == Act::remove) {
        const auto& entry = tree[t.index];
        s.remove(w, entry.row, scopeFor(entry.act));
    } else if (t.act == Act::edit) {
        const auto id = static_cast<Field>(t.index);
        editLayer = t.series;
        const auto g = geometryAt(w, s.selected);
        if (id == Field::layerLabel) {
            setField(id, t.editorRect(), editLayer < g.layers.size() ? g.layers[editLayer].label : Text{});
            return StudioAction::edit;
        }
        const double voltage = gate < branches.size() ? gateVoltage(branches[gate]) : missing;
        const double v = s.tlm && id == Field::length
                             ? w.results[s.selected].lengthUm
                             : fieldValue(g, parameter(id), voltage, w.fallbackVds, editLayer);
        setField(id, t.editorRect(), std::isfinite(v) ? number(v) : Text{});
        return StudioAction::edit;
    } else if (t.act == Act::applyLotCi) {
        if (w.setLotCi(s.selected, geometryAt(w, s.selected), s.message)) {
            inheritedRows = 0;
            s.message = "Applied capacitance to all devices.";
        }
    } else if (t.act == Act::apply) {
        if (w.setLotWL(s.selected, geometryAt(w, s.selected), s.message))
            s.message = "Applied W/L to all devices.";
    }
    touch();
    return StudioAction::none;
}
std::optional<ContextTarget> Studio::contextAt(Workspace& w, float x, float y) {
    if (savePrompt) return {};
    impl->build(w);
    if (!impl->accepts(Act::none, x, y) || impl->overInspector(x, y)) return {};
    TreeRow entry{Act::member, selected};
    if (x < 0 && y < 0) {
        auto it = std::ranges::find(impl->tree, selected, &TreeRow::row);
        if (it != impl->tree.end()) entry = *it;
    } else {
        const auto* t = impl->targetAt(x, y);
        if (!t) return {};
        if (t->act == Act::remove)
            entry = impl->tree[t->index];
        else if (t->act == Act::group || t->act == Act::fold)
            entry = {Act::group, t->index};
        else if (t->act == Act::device || t->act == Act::member || t->act == Act::row)
            entry = {t->act, t->index};
        else
            return {};
        if (entry.row < w.results.size()) impl->selectTarget(w, entry.act, entry.row, t->series);
    }
    if (entry.row >= w.results.size()) return {};
    const auto& r = w.results[entry.row];
    if (entry.act == Act::group || r.source.empty())
        return ContextTarget{entry.row, RemovalScope::group, r.substrate, {}};
    Text label = r.device + " · " + r.source;
    if (!r.sweep.empty() && r.sweep != fileName(r.source)) label += " · " + r.sweep;
    Text error;
    auto path = joinPath(w.base, r.source, error);
    if (!std::filesystem::is_regular_file(fileStatus(path, error)) || !error.empty()) path.clear();
    return ContextTarget{entry.row, scopeFor(entry.act), std::move(label), std::move(path)};
}
void Studio::remove(Workspace& w, size_t row, RemovalScope scope) {
    if (readOnly || row >= w.results.size()) return;
    // Removing a file can renumber every later sweep, including the other tab's selection.
    auto& remembered = tlm ? impl->lastFetRow : impl->lastTlmRow;
    Result key;
    if (remembered < w.results.size()) {
        const auto& r = w.results[remembered];
        key = {r.cohort, r.substrate, r.device, r.family, r.source, r.sweep, {}, {}};
    } else
        remembered = Str::npos;
    w.remove(row, scope);
    if (w.results.empty()) return resetWorkspace(w);
    if (remembered != Str::npos) {
        const auto found = std::ranges::find_if(w.results, [&](const Result& r) {
            return sameDevice(r, key) && r.family == key.family && r.source == key.source && r.sweep == key.sweep;
        });
        remembered = found == w.results.end() ? Str::npos : size_t(found - w.results.begin());
    }
    impl->compared.clear();
    impl->folded.clear();
    impl->select(std::min(selected, w.results.size()));
    impl->lists(w);
}
bool Studio::Impl::commitData(Workspace& w, Str value, Text& error) {
    if (s.readOnly || s.selected >= w.results.size()) {
        error = "Select an available measurement.";
        return false;
    }
    constexpr Str whitespace = " \t\n\r\f\v";
    const auto first = value.find_first_not_of(whitespace);
    value = first == Str::npos ? Str{} : value.substr(first, value.find_last_not_of(whitespace) - first + 1);
    if (value.empty() && s.editValue.empty()) return true;
    if (field == Field::fallback && value.empty()) return w.setFallbackVds(missing, error);
    const bool label = field == Field::layerLabel;
    if (label && s.editValue == value) return true;
    double v = missing;
    if (!label && (!parseNumber(value, v) || !std::isfinite(v) ||
                   (field == Field::fallback ? v == 0 : field != Field::gateValue && v <= 0))) {
        error = field == Field::gateValue  ? "Enter a measured gate voltage."
                : field == Field::fallback ? "Enter a nonzero drain bias, or clear the field."
                                           : "Enter a finite positive number.";
        return false;
    }
    double original;
    const bool calculator = label || field == Field::epsilon || field == Field::thickness;
    if (!calculator && parseNumber(s.editValue, original) && original == v) return true;
    if (field == Field::fallback) return w.setFallbackVds(v, error);
    if (s.tlm && field == Field::length) return w.setLengthUm(s.selected, v, error);
    if (field == Field::gateValue) {
        // TLM gates are ordered by voltage. Only the two bracketing values can compete.
        size_t nearest = Str::npos;
        double lower = missing;
        for (size_t i = 0; i < branches.size(); ++i) {
            const double candidate = gateVoltage(branches[i]);
            if (!std::isfinite(candidate)) continue;
            if (candidate > v && nearest != Str::npos && v <= gateMidpoint(lower, candidate)) break;
            nearest = i;
            if (candidate >= v) break;
            lower = candidate;
        }
        if (nearest == Str::npos)
            error = "This series has no measured gate voltages.";
        else
            selectGate(nearest);
        return error.empty();
    }
    auto assign = [&](Device& d) {
        auto& g = d.geometry;
        if (calculator) {
            if (g.layers.empty()) g.layers = w.cohort(s.selected)->geometry.layers;
            g.layers.resize(std::max({g.layers.size(), editLayer + 1, inheritedRows}));
            inheritedRows = 0;
            auto& layer = g.layers[editLayer];
            if (label)
                layer.label = value;
            else {
                (field == Field::epsilon ? layer.epsilonR : layer.thicknessNm) = v;
                selectCompleteStack(g);
            }
        } else {
            g.*parameter(field).member = v;
            if (field == Field::ci) g.ciSource = "Manual";
        }
    };
    if (auto* d = w.device(s.selected))
        assign(*d);
    else {
        for (size_t i = 0; i < w.results.size(); ++i) {
            if (auto* member = memberDevice(w, i, w.results[s.selected])) assign(*member);
        }
    }
    w.recompute();
    return true;
}
} // namespace px
