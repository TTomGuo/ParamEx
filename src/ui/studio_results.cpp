#include "studio_impl.h"
#include <charconv>
#include <map>

namespace px {
using namespace ui;
void Studio::Impl::drawer(Workspace& w) {
    R r = s.layout.drawer;
    if (!r.h) return;
    const bool tr = !s.tlm && !s.outputView, out = !s.tlm && s.outputView;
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
    const bool linear = reference && findMetric(*reference, "gm_max", branch);
    const char* transfer[]{"Device", linear ? "mu_lin" : "mu_sat", linear ? "r_lin" : "r_sat",
                           "VT", "Von", "SS", "Ion/Ioff", "DeltaVT"};
    constexpr const char* drain[]{"Device", "V_{GS}", "Ron", "g_ohmic", "ro", "gds", "VA", "lambda"};
    constexpr const char* group[]{"Group", "V_{GS}", "RcW", "Rsh", "LT", "mu0", "Rc", "2Rc"};
    const auto* keys = tr ? transfer : out ? drain : group;
    // Display units only: stored metrics and export tables stay in SI.
    constexpr double outputScale[]{1, 1, 1e-3, 1e6, 1e-6, 1e6, 1, 1};
    constexpr Str outputUnit[]{"", "V", "kΩ", "µS", "MΩ", "µS", "V", "V⁻¹"};
    float widths[9]{}, xs[9]{};
    widths[0] = std::min(156.f, r.w * (tr ? .155f : .18f));
    widths[8] = std::min(136.f, r.w * .15f);
    constexpr float weights[]{1.14f, .92f, .95f, .95f, 1.f, 1.16f, .88f};
    for (int i = 1; i <= 7; ++i) widths[i] = (r.w - widths[0] - widths[8]) * weights[i - 1] / 7;
    if (tr) { // Reserve room for a signed mean ± SD before the Status column.
        widths[0] -= 14;
        widths[7] += 14;
    }
    xs[0] = r.x;
    for (int i = 1; i < 9; ++i) xs[i] = xs[i - 1] + widths[i - 1];
    auto cellRect = [&](int i, float y) -> R {
        float pad = i == 0 ? 10.f : 3.f, gap = i == 7 && !tr ? 12.f : 3.f; // keep the last value clear of Status
        return {xs[i] + pad, y, widths[i] - pad - gap, 21};
    };
    auto cell = [&](int i, float y, Str value, float size, Ink ink, bool bold = false, float height = Tokens::rowH) {
        auto rect = cellRect(i, y);
        rect.h = height;
        const float available = rect.w;
        float used = measure.advance(value, size, bold);
        if (used > available) size *= (available - 1) / used;
        centerText(rect, value, {size, ink, bold, i && i < 8 ? 2 : 0});
    };
    add(Mark::fill, {r.x, r.y, r.w, 31}, 0xf7fafb);
    line(r.x, r.y, r.x + r.w, r.y, edge);
    for (int i = 0; i < 8; ++i) {
        Str key = keys[i];
        Text title(metricName(key));
        Str unit = out ? outputUnit[i] : metricUnit(key);
        if (!unit.empty()) title.append(" (").append(unit).append(")");
        cell(i, r.y, title, r.w < 850 ? Tokens::caption : Tokens::small, muted, false, 31);
    }
    cell(8, r.y, tr && both ? Text(branch) + " status" : "Status", Tokens::small, muted, false, 31);
    constexpr float footerHeight = 40;
    constexpr float footerContentHeight = 31; // Keep footer ink inside the 8 DIP drop outline.
    float top = r.y + 31, bottom = r.y + r.h - footerHeight;
    const int previousCapacity = tableCapacity;
    tableCapacity = std::max(0, int((bottom - top) / 32));
    int count = 0, selectedRow = -1;
    for (size_t i = 0; i < w.results.size(); ++i) {
        auto& a = w.results[i];
        if (a.family != family || (s.tlm && !a.source.empty())) continue;
        const bool hasBranch = std::ranges::any_of(a.analysis.metrics, [&](const Metric& m) {
            return !branch.empty() && m.branch == branch;
        });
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
            cell(0, y, middle(measure, s.tlm ? a.substrate : a.device, widths[0] - 13, 12, &a == active),
                 12, st == State::error || a.excluded ? muted : primary, &a == active, showDrain ? 16.f : rect.h);
            if (showDrain) cell(0, y + 16, middle(measure, rowCondition, widths[0] - 13, 10, false), 10, muted, false, 16);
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
                    cell(k, y, name, 12, a.excluded ? muted : primary);
                    continue;
                }
                auto* m = findMetric(a, key, key == "DeltaVT" ? Str(pair) : br);
                cell(k, y, fmt(m ? m->value * (out ? outputScale[k] : 1) : missing, 3, true), r.w < 850 ? 10.f : 12.f,
                     a.excluded ? muted : primary);
                if (m && m->key == "SS" && m->status == "Err")
                    pill = m->reason.starts_with("Insufficient leakage-qualified") ? "SS leakage-limited" : "SS rejected";
            }
            R badges{xs[8] + 3, y + (rect.h - 18) / 2, widths[8] - 13, 18};
            if (a.excluded) {
                badge(badges, State::excluded);
                return;
            }
            if (std::ranges::any_of(a.analysis.metrics, [&](const Metric& m) { return m.branch == br && m.manual; })) {
                badge({badges.x, badges.y, 45, badges.h}, State::manual);
                if (st == State::ok) return;
                badges.x += 49;
                badges.w -= 49;
                // Fall back to the short status when its detail does not fit beside Manual.
                if (!pill.empty() && measure.advance(pill, 10, true) + 10 > badges.w) pill = {};
            }
            if (tr && !hasBranch && !a.analysis.metrics.empty())
                cell(8, y, "Not measured", 10, muted);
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
        box({r.x + r.w - 5, top + tableScroll * unit, 4, tableCapacity * unit}, gray, 2);
    }
    add(Mark::fill, {r.x, bottom, r.w, footerHeight}, 0xf6f9fb);
    line(r.x, bottom, r.x + r.w, bottom, edge);
    if (!reference) return;
    // A device is rejected only if none of its comparable branch metrics contributes.
    std::map<std::pair<Str, Str>, bool> contributes;
    const auto averages = deviceAverages(w.results);
    Summary stats[8];
    for (int k = tr ? 1 : 2; k <= 7; ++k) {
        Str key = keys[k];
        Vector<double> values;
        for (auto& d : averages)
            if (d.result->cohort == reference->cohort && d.result->family == family &&
                d.condition == condition && d.metric->key == key &&
                d.metric->branch == (key == "DeltaVT" ? Str(pair) : branch)) {
                values.push_back(d.value * (out ? outputScale[k] : 1));
                if (key != "DeltaVT") contributes[{d.result->substrate, d.result->device}] |= std::isfinite(d.value);
            }
        stats[k] = summarize(key, values);
    }
    const auto n = size_t(std::ranges::count_if(contributes, [](auto& entry) { return entry.second; }));
    for (int k = tr ? 1 : 2; k <= 7; ++k) {
        Str key = keys[k];
        const auto& stat = stats[k];
        int exponent = 0;
        const bool reliability = key == "r_sat" || key == "r_lin";
        Text value = fmt(stat.mean, reliability ? 4 : 3, true, &exponent), spread;
        bool zero = stat.sd < 1e-12 * std::abs(stat.mean);
        if (std::isfinite(stat.gsd))
            spread = " ×/÷ " + fmt(stat.gsd, 3, true);
        else if (std::isfinite(stat.cov))
            spread = " ± " + fmt(zero ? 0 : stat.cov, 3) + "%";
        else if ((reliability || key == "VT" || key == "Von" || key == "DeltaVT") && std::isfinite(stat.sd)) {
            // Match the last printed mean digit; share its exponent when using scientific notation.
            double sd = zero ? 0 : stat.sd;
            Text suffix;
            if (const auto at = value.find(" × "); at != Text::npos) {
                suffix = ")" + value.substr(at);
                value = "(" + value.substr(0, at);
                sd = sd / std::pow(10., exponent / 2) / std::pow(10., exponent - exponent / 2);
            }
            const auto point = value.find('.');
            const int decimals = point == Text::npos ? 0 : int(value.size() - point - 1);
            char digits[320]; // fixed-format double (at most 309 integer digits)
            auto end = std::to_chars(std::begin(digits), std::end(digits), sd, std::chars_format::fixed, decimals);
            spread = " ± " + Text(digits, end.ptr) + suffix;
        }
        const float sz = r.w < 850 ? Tokens::caption : Tokens::small;
        auto rect = cellRect(k, bottom);
        const bool partial = stat.n && stat.n < n;
        rect.h = partial ? 18.f : footerContentHeight;
        if (partial) cell(k, bottom + rect.h, "n=" + std::to_string(stat.n), Tokens::caption, muted, false, footerContentHeight - rect.h);
        const float spreadW = spread.empty() ? 0.f : measure.advance(spread, sz);
        if (spread.empty()) {
            cell(k, rect.y, value, sz, primary, true, rect.h);
        } else if (measure.advance(value, sz, true) + spreadW <= rect.w) {
            rect.w -= spreadW;
            auto baseline = centerText(rect, value, {sz, primary, true, 2});
            baselineText({rect.x + rect.w, rect.y, spreadW, rect.h}, baseline, spread, {sz, muted});
        } else {
            cell(k, bottom, value, sz, primary, true, rect.h / 2);
            cell(k, bottom + rect.h / 2, spread, sz, muted, false, rect.h / 2);
        }
    }
    Text title = "Overall (n = " + std::to_string(n);
    if (n < contributes.size()) title += ", " + std::to_string(contributes.size() - n) + " rej.";
    cell(0, bottom, title + ")", Tokens::small, primary, true, footerContentHeight);
}
} // namespace px
