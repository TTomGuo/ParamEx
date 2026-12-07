#include "studio_impl.h"

namespace px {
using namespace ui;
void Studio::Impl::drawer(Workspace& w) {
    R r = s.layout.drawer;
    const bool tr = s.mode == 0, out = s.mode == 1;
    const Result* active = s.selected < w.results.size() ? &w.results[s.selected] : nullptr;
    Str branch = branches.empty() ? (tr ? Str("Forward") : Str{}) : branches[tr ? branchIndex : gate];
    const Text pair = pairName(branchIndex);
    Str family = tr ? "Transfer" : out ? "Output" : "TLM";
    // A corrupt file has no bias of its own. Keep the comparable devices' summary visible.
    const Result* reference = active;
    if (s.tlm && active && !active->source.empty()) {
        for (const auto& group : w.results)
            if (group.family == "TLM" && group.source.empty() && group.cohort == active->cohort &&
                group.substrate == active->substrate) {
                reference = &group;
                if (!group.analysis.tlmGates.empty()) branch = group.analysis.tlmGates.front().branch;
                break;
            }
    } else if (active && (active->family != family || active->analysis.metrics.empty()))
        for (auto& a : w.results)
            if (a.family == family && a.cohort == active->cohort && !a.analysis.metrics.empty()) {
                reference = &a;
                break;
            }
    const Str condition = reference ? Str(reference->conditionFor(branch)) : Str{};
    const char* transfer[]{
        "Device", "VT",  "Von",      reference && findMetric(*reference, "gm_max", branch) ? "mu_lin" : "mu_sat",
        "SS",     "Ion", "Ion/Ioff", "DeltaVT"};
    constexpr const char* drain[]{"Device", "V_{GS}", "g_ohmic", "Ron", "gds", "ro", "VA", "lambda"};
    constexpr const char* group[]{"Group", "V_{GS}", "2Rc", "Rc", "RcW", "Rsh", "LT", "mu0"};
    const auto* keys = tr ? transfer : out ? drain : group;
    float widths[9]{}, xs[9]{};
    widths[0] = std::min(156.f, r.w * .18f);
    widths[8] = std::min(136.f, r.w * .15f);
    constexpr float weights[]{.91f, .91f, 1.16f, 1.04f, .94f, 1.16f, .88f};
    for (int i = 1; i <= 7; ++i) widths[i] = (r.w - widths[0] - widths[8]) * weights[i - 1] / 7;
    xs[0] = r.x;
    for (int i = 1; i < 9; ++i) xs[i] = xs[i - 1] + widths[i - 1];
    auto cell = [&](int i, float y, Str value, float size, Ink ink, bool bold = false) {
        float pad = i == 0 ? 10.f : 3.f, gap = i == 7 ? 12.f : 3.f; // keep the last value clear of Status
        const float available = widths[i] - pad - gap;
        if (measure.advance(value, size, bold) > available) size = std::min(size, 9.f);
        float used = measure.advance(value, size, bold);
        if (used > available) size *= (available - 1) / used;
        label({xs[i] + pad, y, available, 21}, value, {size, ink, bold, i && i < 8 ? 2 : 0});
    };
    add(Mark::fill, {r.x, r.y, r.w, 31}, 0xf7fafb);
    line(r.x, r.y, r.x + r.w, r.y, edge);
    for (int i = 0; i < 8; ++i) {
        Str key = keys[i];
        Text title(metricName(key));
        Str unit = key == "Ion" ? "µA" : key.starts_with("mu") ? "cm²/V·s" : metricUnit(key);
        if (!unit.empty()) title.append(" (").append(unit).append(")");
        cell(i, r.y + 8, title, r.w < 850 ? 9.2f : 11, muted);
    }
    cell(8, r.y + 8, tr && both ? Text(branch) + " status" : "Status", 11, muted);
    constexpr float footerHeight = 66;
    float top = r.y + 31, bottom = r.y + r.h - footerHeight;
    const int previousCapacity = tableCapacity;
    tableCapacity = std::max(0, int((bottom - top) / 32));
    int count = 0, measured = 0, selectedRow = -1;
    const Result* last = nullptr;
    for (size_t i = 0; i < w.results.size(); ++i) {
        auto& a = w.results[i];
        if (a.family != family || (s.tlm && !a.source.empty())) continue;
        const bool hasBranch = std::ranges::any_of(a.analysis.metrics, [&](const Metric& m) {
            return !branch.empty() && m.branch == branch;
        });
        if (reference && a.conditionFor(branch) == condition && a.cohort == reference->cohort && hasBranch &&
            (!last || !sameDevice(a, *last))) {
            last = &a;
            ++measured;
        }
        auto row = [&](Str br, size_t series) {
            const bool selected = (&a == active || (s.tlm && &a == reference)) && (tr || gate == series);
            if (selected) selectedRow = count;
            int pos = count++ - tableScroll;
            if (pos < 0 || pos >= tableCapacity) return;
            float y = top + 32 * pos;
            R rect{r.x, y, r.w, 32};
            if (selected) box(rect, selectedFill);
            State st = status(a, br);
            line(r.x, y + 32, r.x + r.w, y + 32, grid);
            hit(rect, Act::row, i);
            targets.back().series = series;
            const auto& rowCondition = a.conditionFor(br);
            const bool showDrain = s.tlm && !rowCondition.empty();
            cell(0, y + (showDrain ? 1 : 7), middle(measure, s.tlm ? a.substrate : a.device, widths[0] - 13, 12, &a == active),
                 12, st == State::error ? muted : primary, &a == active);
            if (showDrain) cell(0, y + 16, middle(measure, rowCondition, widths[0] - 13, 10, false), 10, muted);
            Str pill = st == State::error ? "No valid data" : "";
            if (st == State::error && a.analysis.metrics.empty() && a.source.ends_with(".xlsx")) {
                Str problem = a.analysis.diagnostics.empty() ? Str{} : a.analysis.diagnostics.front();
                pill = problem.find("SHA-256") != Str::npos ? "Source mismatch"
                       : problem.starts_with("Cannot open missing file") ? "Missing file"
                       : problem.starts_with("Cannot open ") ? "Cannot open file"
                       : problem.find("ZIP") != Str::npos || problem.find("workbook XML") != Str::npos ? "Corrupt workbook"
                       : "Rejected sheet";
            }
            for (int k = 1; k <= 7; ++k) {
                Str key = keys[k];
                if (!tr && k == 1) {
                    Text name = branchName(br);
                    if (name.starts_with("V_{GS} = ")) name.erase(0, 9);
                    if (name.ends_with(" V")) name.resize(name.size() - 2);
                    cell(k, y + 7, name, 12, primary);
                    continue;
                }
                auto* m = findMetric(a, key, key == "DeltaVT" ? Str(pair) : br);
                cell(k, y + 7, fmt(m ? m->value * (key == "Ion" ? 1e6 : 1) : missing, 3, true), r.w < 850 ? 10.f : 12.f,
                     primary);
                if (m && m->key == "SS" && m->status == "Err")
                    pill = m->reason.starts_with("Insufficient leakage-qualified") ? "SS leakage-limited" : "SS rejected";
            }
            R badges{xs[8] + 3, y + 7, widths[8] - 13, 18};
            if (std::ranges::any_of(a.analysis.metrics, [&](const Metric& m) { return m.branch == br && m.manual; })) {
                badge({badges.x, badges.y, 45, badges.h}, State::manual);
                if (st == State::ok) return;
                badges.x += 49;
                badges.w -= 49;
                // Fall back to the short status when its detail does not fit beside Manual.
                if (!pill.empty() && measure.advance(pill, 10, true) + 10 > badges.w) pill = {};
            }
            if (tr && !hasBranch && !a.analysis.metrics.empty())
                cell(8, y + 7, "Not measured", 10, muted);
            else
                badge(badges, st, pill);
        };
        if (tr)
            row(branch, 0);
        else {
            size_t n = 0;
            if (out) {
                for (const auto& c : a.analysis.curves) if (c.key == "Output") row(c.branch, n++);
            } else for (const auto& step : a.analysis.tlmGates) {
                if (sweep || step.branch == branch) row(step.branch, n);
                ++n;
            }
            if (!n) row({}, 0);
        }
    }
    if (selectedRow >= 0 && tableCapacity && (selectedRow != lastTableRow || tableCapacity < previousCapacity))
        tableScroll = std::clamp(tableScroll, std::max(0, selectedRow - tableCapacity + 1), selectedRow);
    lastTableRow = selectedRow;
    tableScroll = std::clamp(tableScroll, 0, std::max(0, count - tableCapacity));
    if (count > tableCapacity && tableCapacity) {
        float unit = 32.f * tableCapacity / count;
        box({r.x + r.w - 3, top + tableScroll * unit, 2.5f, tableCapacity * unit}, edge, 1);
    }
    add(Mark::fill, {r.x, bottom, r.w, footerHeight}, 0xf6f9fb);
    line(r.x, bottom, r.x + r.w, bottom, edge);
    if (!reference) {
        cell(0, bottom + 4, "No summary", 11, muted);
        return;
    }
    Text context = "Summary · Lot: " + reference->cohort;
    // TLM setpoints can be closer than the usual display precision. Keep the exact scope visible.
    if (!condition.empty()) context += " · " + (s.tlm ? Text(condition) : branchName(condition));
    else if (tr) context += " · Unspecified drain bias";
    if (!branch.empty()) context += " · " + branchName(branch);
    context += (s.tlm ? " · Groups: " : " · Devices: ") + std::to_string(measured);
    label({r.x + 10, bottom + 2, r.w - 20, 18}, middle(measure, context, r.w - 20, 11, true), {11, primary, true});
    cell(0, bottom + 20, "Mean", 10, muted);
    cell(0, bottom + 35, "Spread", 10, muted);
    cell(0, bottom + 49, "n / rejected", 10, muted);
    auto averages = deviceAverages(w.results);
    for (int k = tr ? 1 : 2; k <= 7; ++k) {
        Str key = keys[k];
        Vector<double> values;
        for (auto& d : averages)
            if (d.result->cohort == reference->cohort && d.result->family == family &&
                d.condition == condition && d.metric->key == key &&
                d.metric->branch == (key == "DeltaVT" ? Str(pair) : branch))
                values.push_back(d.value * (key == "Ion" ? 1e6 : 1));
        auto stat = summarize(key, values);
        Text value = fmt(stat.mean, 3, true), spread;
        bool zero = stat.sd < 1e-12 * std::abs(stat.mean);
        if (std::isfinite(stat.gsd))
            spread = " ×" + fmt(stat.gsd, 3, true);
        else if (std::isfinite(stat.cov))
            spread = " ± " + fmt(zero ? 0 : stat.cov, 3) + "%";
        else if ((key == "VT" || key == "Von" || key == "DeltaVT") && std::isfinite(stat.sd))
            spread = " ± " + fmt(zero ? 0 : stat.sd, 2, true);
        const float sz = r.w < 850 ? 9.5f : 11.f;
        cell(k, bottom + 20, value, sz, primary, true);
        if (!spread.empty()) cell(k, bottom + 35, spread, sz, muted);
        cell(k, bottom + 49, std::to_string(stat.n) + " / " + std::to_string(stat.rejected), sz, muted);
    }
}
} // namespace px
