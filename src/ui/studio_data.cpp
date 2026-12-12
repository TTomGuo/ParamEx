#include "studio_impl.h"
#include "core/utf.h"
#include "platform/files.h"

namespace px {
using namespace ui;
namespace {
bool sameGroup(const Result& a, const Result& b) {
    return a.cohort == b.cohort && a.substrate == b.substrate;
}
RemovalScope scopeFor(Act act) {
    return act == Act::group ? RemovalScope::group : act == Act::device ? RemovalScope::device : RemovalScope::source;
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
        if ((branch.empty() || m.branch == branch) && !m.reason.empty() && (m.status == "Warn" || m.status == "Err"))
            return describe(m.reason);
    return {};
}
size_t fitLine(DirectWriteMeasurer& measure, Str text, float width, float size) {
    text = text.substr(0, text.find_first_of("\r\n"));
    auto fits = [&](size_t end) {
        return measure.layout(text.substr(0, end), size, false).advance <= width;
    };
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
    if (auto* d = w.device(row))
        return inheritGeometry(c->geometry, d->geometry);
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
// Row boundaries relative to the top of the Parameters dock.
constexpr float gridEnd = Tokens::headerH + 2 * Tokens::rowH;
constexpr float calculatorTop = gridEnd + Tokens::gap;
constexpr float calculatorEnd = calculatorTop + Tokens::controlH;
constexpr float stackTop = calculatorEnd + Tokens::gap;
constexpr float addGap = 6, addButtonH = 24, addRowH = addGap + addButtonH;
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
constexpr Parameter parameters[] = {{Field::width, &Geometry::widthUm},
                                    {Field::length, &Geometry::lengthUm},
                                    {Field::ci, &Geometry::ci},
                                    {Field::epsilon, nullptr},
                                    {Field::thickness, nullptr},
                                    {Field::gateValue, nullptr},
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
        if (fits(shorten(keep))) low = keep;
        else high = keep - 1;
    }
    return shorten(low);
}
void Studio::Impl::lists(Workspace& w) {
    devices.clear();
    tree.clear();
    branches.clear();
    activeDevice = 0;
    bool selectedVisible = false;
    auto& rows = w.results;
    tlmCount = std::ranges::count_if(rows, [](const Result& r) { return r.family == "TLM" && r.source.empty(); });
    ivCount = 0;
    for (size_t i = 0; i < rows.size();) {
        size_t first = i++;
        while (i < rows.size() && sameDevice(rows[first], rows[i])) ++i;
        while (first < i && rows[first].family == "TLM") ++first;
        if (first == i || rows[first].source.empty()) continue;
        ++ivCount;
        if (s.tlm) continue;
        if (s.selected >= first && s.selected < i && rows[s.selected].family != "TLM") {
            selectedVisible = true;
            activeDevice = devices.size();
        }
        devices.push_back({first, i});
        size_t main = first;
        for (size_t k = first; k < i; ++k)
            if (rows[k].family == "Transfer") {
                main = k;
                break;
            }
        const size_t parent = tree.size();
        tree.push_back({Act::device, main});
        for (size_t k = first; k < i; ++k) {
            const auto& a = rows[k];
            if (k == main || a.family == "TLM") continue;
            if (rows[main].family == "Transfer" && a.family == "Output" && !failed(a) && tree[parent].output == Str::npos)
                tree[parent].output = k;
            else
                tree.push_back({Act::member, k});
        }
    }
    if (s.tlm) {
        // Aggregate results follow the raw files. A wholly failed group has only raw results.
        for (size_t i = 0; i < rows.size(); ++i) {
            if (rows[i].family != "TLM") continue;
            auto head = std::find_if(devices.begin(), devices.end(),
                                     [&](const DeviceRow& d) { return sameGroup(rows[d.first], rows[i]); });
            if (head == devices.end())
                devices.push_back({i, i + 1});
            else if (rows[i].source.empty())
                *head = {i, i + 1};
        }
        for (size_t n = 0; n < devices.size(); ++n) {
            const auto i = devices[n].first;
            const auto& group = rows[i];
            tree.push_back({Act::group, i});
            if (s.selected < rows.size() && sameGroup(rows[s.selected], group) &&
                (rows[s.selected].family == "TLM" || failed(rows[s.selected]))) {
                selectedVisible = true;
                activeDevice = n;
            }
            if (std::find(folded.begin(), folded.end(), i) != folded.end()) continue;
            for (size_t k = 0; k < rows.size(); ++k) {
                auto& r = rows[k];
                if (r.source.empty() || !sameGroup(r, group) || (r.family != "TLM" && !failed(r))) continue;
                tree.push_back({Act::member, k});
            }
        }
    }
    if (!selectedVisible) {
        if (devices.empty())
            s.selected = rows.size();
        else
            selectDevice(w, devices.front().first);
    }
    s.outputView = !s.tlm && s.selected < rows.size() && rows[s.selected].family == "Output";
    if (s.selected >= rows.size()) return;
    auto& r = rows[s.selected];
    if (r.family == "TLM") {
        for (const auto& step : r.analysis.tlmGates) branches.push_back(step.branch);
    } else {
        Str key = r.family == "Transfer" ? "Id" : "Output";
        for (const auto& c : curvesFor(r, key)) branches.push_back(c.branch);
    }
    if (gate >= branches.size()) gate = 0;
    if (branchIndex >= branches.size()) branchIndex = 0;
    if (branches.size() < 2) both = false;
}
void Studio::Impl::rail(Workspace& w) {
    const auto r = s.layout.rail;
    if (!r.w) return;
    constexpr float railPad = 10, actionsY = 94, actionH = 26, listGap = 10;
    constexpr float actionInset = 2, actionGap = 6, clearW = 68;
    const float x = railPad, ww = r.w - 2 * railPad;
    const R clear{x + ww - actionInset - clearW, actionsY, clearW, actionH};
    const R open{x + actionInset, actionsY, clear.x - actionGap - (x + actionInset), actionH};
    compactButton(open, "Open", Act::open, 0, Chevron::down);
    if (menu == Act::open) menuBox = open;
    compactButton(clear, "Clear", w.hasDocument() ? Act::clear : Act::none);
    const float top = actionsY + actionH + listGap, rowH = s.tlm ? 40.f : 44.f;
    float bottom = r.y + r.h - Tokens::gap;
    railNotice.box = {};
    if (s.selected < w.results.size()) {
        const auto& data = w.results[s.selected];
        const Str br = branches.empty() ? Str{} : branches[data.family == "Transfer" ? branchIndex : gate];
        Text problem = diagnostic(data, br);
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
            notice({x, top + rowH, ww, bottom - top - rowH},
                   problem.empty() ? Str(s.message) : Str(problem), problem.empty() ? raised : error ? errorFill : warnFill,
                   problem.empty() ? primary : error ? errorInk : warnInk, &railNotice);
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
    for (int j = 0; j < railCapacity && railScroll + j < static_cast<int>(tree.size()); ++j) {
        const auto entry = tree[static_cast<size_t>(railScroll + j)];
        const auto& data = w.results[entry.row];
        const float y = top + j * rowH;
        R item{x, y, ww, rowH - 3};
        auto centered = [&](float h) { return item.y + (item.h - h) / 2; };
        bool active =
            s.selected < w.results.size() &&
            (entry.row == s.selected || (entry.act == Act::device && sameDevice(data, w.results[s.selected])));
        if (active) {
            plate(item, railPanel, railEdge, Tokens::card);
            box({x, centered(26), 3, 26}, accent, 1.5f);
        } else if (item.contains(pointerX, pointerY))
            box(item, raised, Tokens::card);
        hit(item, entry.act, entry.row);
        const bool companion = s.selected == entry.output;
        const auto& row = companion ? w.results[s.selected] : data;
        auto state = status(row);
        Text name = entry.act == Act::member ? fileName(data.source) : data.device;
        if (entry.act == Act::member && !data.sweep.empty() && data.sweep != name)
            name.append(" · ").append(data.sweep);
        float right = x + ww - 25;
        if (!s.readOnly && item.contains(pointerX, pointerY)) {
            R remove{right, centered(20), 20, 20};
            bool hover = remove.contains(pointerX, pointerY);
            if (hover) box(remove, selectedFill, Tokens::pill);
            add(Mark::close, remove, colors[hover ? red : muted]);
            hit(remove, Act::remove, static_cast<size_t>(railScroll + j));
        }
        const bool group = entry.act == Act::group;
        if (group) {
            bool expanded = std::ranges::find(folded, entry.row) == folded.end();
            name = fileName(data.substrate);
            if (name.empty() || name == ".") name = "Length series";
            R chevron = itemRect(item, {18, 0, 16, 22});
            add(expanded ? Mark::downChevron : Mark::rightChevron, chevron, colors[muted]);
            hit(chevron, Act::fold, entry.row);
            if (state == State::ok && std::any_of(w.results.begin(), w.results.end(), [&](const Result& member) {
                    return sameGroup(member, data) && failed(member);
                })) state = State::warn;
        }
        const Ink dot = data.excluded ? gray : state == State::error ? errorInk :
                        state == State::ok ? okInk : warnInk;
        add(Mark::dot, {x + 13, y + 12}, colors[dot], 3.5f);
        if (data.excluded || state != State::ok) {
            right -= 55;
            badge({right, y + 3, 55, 17}, data.excluded ? State::excluded : state);
        }
        const float nameX = x + (group || entry.act == Act::member ? 34 : 23);
        const float nameW = right - nameX - (entry.output == Str::npos ? 2 : 35);
        name = middle(measure, name, nameW, Tokens::body, active);
        centerText({nameX, item.y + 2, nameW, 18}, name, {Tokens::body, data.excluded ? muted : primary, active});
        if (const auto k = entry.output; k != Str::npos) {
            R tag{nameX + measure.advance(name, Tokens::body, active) + 4, y + 3, 28, 17};
            plate(tag, companion ? selectedFill : raised, companion ? accent : edge, Tokens::pill);
            centerText(tag, "Out", {10, companion ? primary : muted, true, 1});
            hit(tag, Act::member, k);
        }
        const bool tr = row.family == "Transfer";
        const Str br = (companion || entry.row == s.selected) && !branches.empty() ? branches[tr ? branchIndex : gate] : Str{};
        auto value = [&](Str key, double scale = 1.) {
            auto* m = findMetric(row, key, br);
            return fmt(m ? m->value * scale : missing, 3);
        };
        Text summary;
        if (row.excluded) summary = "Excluded";
        else if (row.analysis.curves.empty()) summary = "No valid data";
        else if (group) {
            size_t lengths = 0;
            for (const auto& c : curvesFor(row, "RtotW"))
                if (br.empty() || c.branch == br) lengths = std::max(lengths, c.points.size());
            summary = "R_{c}·W " + value("RcW") + " Ω·cm · " + std::to_string(lengths) + " lengths";
        } else if (row.family == "TLM") summary = "L " + fmt(row.lengthUm) + " µm";
        else if (tr) summary = "µ " + value(findMetric(row, "mu_lin", br) ? "mu_lin" : "mu_sat") +
                               " · V_{TH} " + value("VT") + " V";
        else summary = "g_{ds} " + value("gds", 1e6) + " µS · V_{A} " + value("VA") + " V";
        const float space = x + ww - nameX - 24;
        centerText({nameX, y + 20, space, 16}, middle(measure, summary, space, 10.5f, false), {10.5f, muted});
    }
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
    if (scroll) border(rect, fill == raised ? divider : ink, Tokens::control);
    const int max = int(lines.size()) - shown;
    const int offset = scroll ? std::clamp(scroll->offset, 0, max) : 0;
    if (scroll) *scroll = {rect, offset, max};
    for (int i = 0; i < shown; ++i)
        centerText({area.x + 9, rect.y + 7 + i * step, lineWidth, step}, lines[offset + i],
                   {Tokens::small, ink});
    if (scroll && max) {
        const float unit = (h - 12) / float(lines.size());
        box({area.x + area.w - 7, rect.y + 6 + offset * unit, 3, shown * unit}, ink, 1.5f);
    }
    return rect;
}
float Studio::Impl::inspectorHeight(const Workspace& w) const {
    if (w.results.empty()) return 0;
    if (stackOpen && !s.tlm)
        return stackTop + float(layerRows(geometryAt(w, s.selected), inheritedRows)) * Tokens::rowH + addRowH + Tokens::pad;
    return (s.tlm ? gridEnd : calculatorEnd) + Tokens::pad;
}
void Studio::Impl::inspector(Workspace& w) {
    if (!s.layout.inspector.h) return;
    auto r = s.layout.inspector;
    line(0, r.y, r.w, r.y, edge);
    const float x = r.x + Tokens::pad, ww = r.w - 2 * Tokens::pad, half = ww / 2;
    float y = r.y + Tokens::headerH;
    const auto g = geometryAt(w, s.selected);
    const bool available = s.selected < w.results.size();
    auto* d = w.device(s.selected);
    float labelEnd = x + ww;
    if (available && !s.readOnly) {
        constexpr float applyW = 64, applyH = 24, gap = 6;
        const R applyCi{x + ww - applyW, r.y + (Tokens::headerH - applyH) / 2, applyW, applyH};
        labelEnd = applyCi.x - gap;
        if (!s.tlm && d) {
            const R applyWL{labelEnd - applyW, applyCi.y, applyW, applyH};
            compactButton(applyWL, "W/L → All", Act::apply);
            labelEnd = applyWL.x - gap;
        }
        compactButton(applyCi, "C_{ox} → All", Act::applyLotCi);
    }
    centerText({x, r.y, labelEnd - x, Tokens::headerH}, "Parameters", {Tokens::small, muted, true});
    plate({x, y, ww, 2 * Tokens::rowH}, railPanel, divider, Tokens::control);
    line(x, y + Tokens::rowH, x + ww, y + Tokens::rowH, divider);
    line(x + half, y, x + half, y + (s.tlm ? 2 : 1) * Tokens::rowH, divider);
    const double voltage = gate < branches.size() ? gateVoltage(branches[gate]) : missing;
    bool rawLength = s.tlm && available && w.results[s.selected].family == "TLM" && !w.results[s.selected].source.empty();
    auto fieldBox = [&](float xx, float wwCell, Field id, Str name, Str unit, float h = Tokens::rowH, size_t layer = 0) {
        R cell{xx, y, wwCell, h};
        float labelW = measure.advance(name, Tokens::small);
        double number = rawLength && id == Field::length ? w.results[s.selected].lengthUm
                                                         : fieldValue(g, parameter(id), voltage, w.fallbackVds, layer);
        const bool ohmic = id == Field::gateValue && gate < branches.size() && branches[gate] == "Ohmic";
        Text value = ohmic ? Text("Ohmic")
                     : id == Field::fallback && !s.tlm && !std::isfinite(number) ? Text("—")
                     : fmt(number, 4).append(unit);
        float valueX = xx + 8 + labelW + 6;
        float valueW = xx + wwCell - 8 - valueX;
        float size = Tokens::body;
        auto advance = measure.advance(value, size, true);
        if (advance > valueW) size *= valueW / advance;
        auto baseline = centerText({valueX, y, valueW, h}, value, {size, primary, true, 2});
        baselineText({xx + 8, y, labelW, h}, baseline, name, {Tokens::small, muted});
        if (available && !s.readOnly && (id != Field::gateValue || std::isfinite(voltage)))
            targets.push_back({cell, Act::edit, static_cast<size_t>(id), layer, valueX - xx});
    };
    if (s.tlm) {
        if (rawLength) fieldBox(x, half, Field::length, "L", " µm");
        else fieldBox(x, half, Field::gateValue, "V_{GS}", " V");
        fieldBox(x + half, half, Field::width, "W", " µm");
        y += Tokens::rowH;
        fieldBox(x, half, Field::ci, "C_{ox}", " nF/cm²");
        fieldBox(x + half, half, Field::fallback, "V_{DS} (fb)", " V");
        return;
    }
    fieldBox(x, half, Field::width, "W", " µm");
    fieldBox(x + half, half, Field::length, "L", " µm");
    y += Tokens::rowH;
    const bool transfer = d && available && w.results[s.selected].family == "Transfer";
    fieldBox(x, ww - (transfer ? 54 : 0), Field::ci, "C_{ox}", " nF/cm²");
    if (transfer) {
        const auto regime = d->geometry.regime;
        compactButton({x + ww - 50, y + 3, 46, Tokens::rowH - 6},
                      regime == Regime::sat ? "Sat" : regime == Regime::lin ? "Lin" : "Auto",
                      s.readOnly ? Act::none : Act::regime, 0, Chevron::none, regime != Regime::auto_);
    }
    y = r.y + calculatorTop;
    if (available && w.results[s.selected].family == "Transfer" &&
               !w.results[s.selected].analysis.curves.empty() &&
               (w.results[s.selected].condition.empty() || w.results[s.selected].condition.starts_with("Fallback"))) {
        plate({x, y, half - 3, Tokens::controlH}, surface, divider, Tokens::control);
        fieldBox(x, half - 3, Field::fallback, "V_{DS}", " V", Tokens::controlH);
    } else if (available) {
        auto condition = branchName(w.results[s.selected].condition);
        centerText({x + 8, y, half - 11, Tokens::controlH}, condition, {Tokens::small, muted});
    }
    const R stack{x + half, y, half, Tokens::controlH};
    compactButton(stack, "C_{ox} calculator", Act::source, 0, stackOpen ? Chevron::down : Chevron::right, stackOpen);
    if (stackOpen) {
        y = r.y + stackTop;
        const size_t rows = layerRows(g, inheritedRows);
        constexpr float labelW = 48;
        const float h = float(rows) * Tokens::rowH, cell = (ww - labelW - (rows > 1 ? 28 : 0)) / 2;
        plate({x, y, ww, h}, surface, divider, Tokens::control);
        const float numericX = x + labelW;
        line(numericX, y, numericX, y + h, divider);
        line(numericX + cell, y, numericX + cell, y + h, divider);
        if (rows > 1) line(numericX + 2 * cell, y, numericX + 2 * cell, y + h, divider);
        for (size_t i = 0; i < rows; ++i, y += Tokens::rowH) {
            if (i) line(x, y, x + ww, y, divider);
            const Text name = i < g.layers.size() && !g.layers[i].label.empty() ? g.layers[i].label : "L" + std::to_string(i + 1);
            const R labelCell{x, y, labelW, Tokens::rowH};
            centerText(labelCell, middle(measure, name, labelW - 6, Tokens::small, true), {Tokens::small, muted, true, 1});
            if (d && !s.readOnly) targets.push_back({labelCell, Act::edit, size_t(Field::layerLabel), i});
            fieldBox(numericX, cell, Field::epsilon, "ε_{r}", "", Tokens::rowH, i);
            fieldBox(numericX + cell, cell, Field::thickness, "t", " nm", Tokens::rowH, i);
            if (rows > 1 && d && !s.readOnly) {
                R remove{x + ww - 24, y + 6, 20, 20};
                const bool over = remove.contains(pointerX, pointerY);
                if (over) box(remove, selectedFill, Tokens::pill);
                add(Mark::close, remove, colors[over ? primary : muted]);
                hit(remove, Act::removeLayer, i);
            }
        }
        if (d && !s.readOnly) {
            if (rows < maxLayers) compactButton({x, y + addGap, ww, addButtonH}, "+ Add layer", Act::addLayer);
            else centerText({x + 4, y + addGap, ww - 8, addButtonH}, "Max 4 layers", {Tokens::small, muted});
        }
    }
}
void Studio::Impl::selectTarget(Workspace& w, Act act, size_t row, size_t series) {
    if (act == Act::member) {
        select(row);
        s.outputView = !s.tlm && w.results[row].family == "Output";
    } else if (act == Act::row) {
        const auto previous = branchIndex;
        select(row);
        branchIndex = previous;
        gate = series;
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
            if (inherited) inheritedRows = std::max(shared.size(), inheritedRows) + 1;
            else g.layers.resize(layerRows(g, 0) + 1);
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
    } else if (t.act == Act::regime) {
        const auto current = w.device(s.selected)->geometry.regime;
        w.setRegime(s.selected, current == Regime::auto_ ? Regime::sat : current == Regime::sat ? Regime::lin : Regime::auto_, s.message);
    } else if (t.act == Act::clear) {
        return StudioAction::clear;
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
        const double v = s.tlm && id == Field::length ? w.results[s.selected].lengthUm
                           : fieldValue(g, parameter(id), voltage, w.fallbackVds, editLayer);
        setField(id, t.editorRect(), std::isfinite(v) ? number(v) : Text{});
        return StudioAction::edit;
    } else if (t.act == Act::applyLotCi) {
        if (w.setLotCi(s.selected, geometryAt(w, s.selected), s.message)) {
            inheritedRows = 0;
            s.message = "Applied capacitance to all devices.";
        }
    } else if (t.act == Act::apply) {
        if (w.setLotWL(s.selected, geometryAt(w, s.selected), s.message)) s.message = "Applied W/L to all devices.";
    }
    touch();
    return StudioAction::none;
}
std::optional<ContextTarget> Studio::contextAt(Workspace& w, float x, float y) {
    if (savePrompt) return {};
    impl->build(w);
    if (guideOpen || impl->menu != Act::none) return {};
    TreeRow entry{Act::member, selected};
    if (x < 0 && y < 0) {
        auto it = std::ranges::find(impl->tree, selected, &TreeRow::row);
        if (it != impl->tree.end()) entry = *it;
    } else {
        const auto& targets = impl->targets;
        auto t = std::find_if(targets.rbegin(), targets.rend(), [&](const Target& hit) { return hit.r.contains(x, y); });
        if (t == targets.rend()) return {};
        if (t->act == Act::remove) entry = impl->tree[t->index];
        else if (t->act == Act::group || t->act == Act::fold) entry = {Act::group, t->index};
        else if (t->act == Act::device || t->act == Act::member || t->act == Act::row) entry = {t->act, t->index};
        else return {};
        if (entry.row < w.results.size()) impl->selectTarget(w, entry.act, entry.row, t->series);
    }
    if (entry.row >= w.results.size()) return {};
    const auto& r = w.results[entry.row];
    if (entry.act == Act::group || r.source.empty()) return ContextTarget{entry.row, RemovalScope::group, r.substrate, {}};
    Text label = r.device + " · " + r.source;
    if (!r.sweep.empty() && r.sweep != fileName(r.source)) label += " · " + r.sweep;
    Text error;
    auto path = joinPath(w.base, r.source, error);
    if (!exists(path, error) || isDirectory(path, error) || !error.empty()) path.clear();
    return ContextTarget{entry.row, scopeFor(entry.act), std::move(label), std::move(path)};
}
void Studio::remove(Workspace& w, size_t row, RemovalScope scope) {
    if (readOnly || row >= w.results.size()) return;
    if (scope == RemovalScope::group) {
        // Each removal rebuilds the results; resolve the next member by group identity.
        const Text group = w.results[row].substrate, lot = w.results[row].cohort;
        for (;;) {
            auto it = std::find_if(w.results.begin(), w.results.end(), [&](const Result& a) {
                return a.inTlmGroup(lot, group);
            });
            if (it == w.results.end()) break;
            size_t before = w.results.size();
            w.remove(static_cast<size_t>(it - w.results.begin()), false);
            if (w.results.size() >= before) break;
        }
    } else
        w.remove(row, scope == RemovalScope::device);
    impl->folded.clear();
    impl->select(std::min(selected, w.results.size()));
    invalidate();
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
        double distance = INFINITY;
        for (size_t i = 0; i < branches.size(); ++i) {
            const double delta = std::abs(gateVoltage(branches[i]) - v);
            if (delta < distance) {
                distance = delta;
                gate = i;
            }
        }
        if (!std::isfinite(distance)) error = "This series has no measured gate voltages.";
        return error.empty();
    }
    auto assign = [&](Device& d) {
        auto& g = d.geometry;
        if (calculator) {
            if (g.layers.empty()) g.layers = w.cohort(s.selected)->geometry.layers;
            g.layers.resize(std::max({g.layers.size(), editLayer + 1, inheritedRows}));
            inheritedRows = 0;
            auto& layer = g.layers[editLayer];
            if (label) layer.label = value;
            else {
                (field == Field::epsilon ? layer.epsilonR : layer.thicknessNm) = v;
                selectCompleteStack(g);
            }
        } else {
            g.*parameter(field).member = v;
            if (field == Field::width || field == Field::length) w.clearGlobalWL(d);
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
