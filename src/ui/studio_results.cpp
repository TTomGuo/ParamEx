#include "studio_impl.h"
#include <charconv>
#include <map>

namespace px {
using namespace ui;
namespace {
struct Column {
    Str key, unit;
    double scale;
    Summary overall;

    Text title(Str label) const {
        Text text(label);
        if (!unit.empty()) text.append(" (").append(unit).append(")");
        return text;
    }
};
struct TableRow {
    size_t index, series;
    Str name, cohort, condition, branch;
    State state;
    bool excluded, manual, notMeasured;
    Str pill;
    double cells[8];
};
struct ResultsTable {
    const Result* reference = nullptr;
    Str branch, condition;
    Column columns[8];
    int firstMetric = 1, selectedRow = -1;
    Vector<TableRow> rows;
    size_t devices = 0, rejected = 0;

    ResultsTable(const Studio::Impl& view, const Workspace& w);
};

ResultsTable::ResultsTable(const Studio::Impl& view, const Workspace& w) {
    const auto& s = view.s;
    const auto& branches = view.branches;
    const bool tr = !s.tlm && !s.outputView, out = !s.tlm && s.outputView;
    const Result* active = s.selected < w.results.size() ? &w.results[s.selected] : nullptr;
    branch = branches.empty() ? (tr ? Str("Forward") : Str{}) : branches[tr ? view.branchIndex : view.gate];
    const Text pair = pairName(view.branchIndex);
    Str family = tr ? "Transfer" : out ? "Output" : "TLM";
    // A corrupt file has no bias of its own. Keep the comparable devices' summary visible.
    reference = active;
    if (s.tlm && active && !active->source.empty()) {
        for (const auto& group : w.results)
            if (group.family == "TLM" && group.source.empty() && group.cohort == active->cohort &&
                group.substrate == active->substrate) {
                reference = &group;
                if (!group.analysis.tlmGates.empty()) branch = group.analysis.tlmGates.front().branch;
                break;
            }
    } else if (active && (active->family != family || active->analysis.metrics.empty()))
        for (const auto& a : w.results)
            if (a.family == family && a.cohort == active->cohort && !a.analysis.metrics.empty()) {
                reference = &a;
                break;
            }
    condition = reference ? Str(reference->conditionFor(branch)) : Str{};
    const bool linear = reference && findMetric(*reference, "gm_max", branch);
    const char* transfer[]{"Device", linear ? "mu_lin" : "mu_sat", linear ? "r_lin" : "r_sat",
                           "VT", "Von", "SS", "Ion/Ioff", "DeltaVT"};
    constexpr const char* drain[]{"Device", "V_{GS}", "Ron", "g_ohmic", "ro", "gds", "VA", "lambda"};
    constexpr const char* group[]{"Group", "V_{GS}", "RcW", "Rsh", "LT", "mu0", "Rc", "2Rc"};
    const auto* keys = tr ? transfer : out ? drain : group;
    // The clipboard uses drawer units. File exports have their own unit columns.
    constexpr double outputScale[]{1, 1, 1e-3, 1e6, 1e-6, 1e6, 1, 1};
    constexpr Str outputUnit[]{"", "V", "kΩ", "µS", "MΩ", "µS", "V", "V⁻¹"};
    firstMetric = tr ? 1 : 2;
    for (int k = 0; k < 8; ++k)
        columns[k] = {keys[k], out ? outputUnit[k] : metricUnit(keys[k]), out ? outputScale[k] : 1, {}};

    for (size_t i = 0; i < w.results.size(); ++i) {
        const auto& a = w.results[i];
        if (a.family != family || (s.tlm && !a.source.empty())) continue;
        auto row = [&](Str br, size_t series) {
            if ((&a == active || (s.tlm && &a == reference)) && (tr || view.gate == series))
                selectedRow = int(rows.size());
            const auto st = status(a, br);
            bool manual = false, measured = false;
            for (const auto& m : a.analysis.metrics)
                if (m.branch == br) {
                    measured = true;
                    manual |= m.manual;
                }
            Str pill = st == State::error ? "No valid data" : "";
            if (st == State::error && a.analysis.metrics.empty() && a.source.ends_with(".xlsx")) {
                Str problem = a.analysis.diagnostics.empty() ? Str{} : a.analysis.diagnostics.front();
                pill = problem.find("SHA-256") != Str::npos ? "Source mismatch"
                       : problem.starts_with("Cannot open missing file") ? "Missing file"
                       : problem.starts_with("Cannot open ") ? "Cannot open file"
                       : problem.find("ZIP") != Str::npos || problem.find("workbook XML") != Str::npos ? "Corrupt workbook"
                       : "Rejected sheet";
            }
            auto& entry = rows.emplace_back(TableRow{i, series, s.tlm ? a.substrate : a.device, a.cohort,
                                                     a.conditionFor(br), br, st, a.excluded, manual,
                                                     tr && !measured && !a.analysis.metrics.empty(), pill, {}});
            for (int k = firstMetric; k < 8; ++k) {
                const auto& col = columns[k];
                const auto* m = findMetric(a, col.key, col.key == "DeltaVT" ? Str(pair) : br);
                entry.cells[k] = m ? m->value * col.scale : missing;
                if (m && col.key == "SS" && m->status == "Err")
                    entry.pill = m->reason.starts_with("Insufficient leakage-qualified") ? "SS leakage-limited" : "SS rejected";
            }
        };
        if (tr)
            row(branch, 0);
        else {
            size_t n = 0;
            if (out) {
                for (const auto& c : curvesFor(a, "Output")) row(c.branch, n++);
            } else for (const auto& step : a.analysis.tlmGates) {
                if (view.sweep || step.branch == branch) row(step.branch, n);
                ++n;
            }
            if (!n) row({}, 0);
        }
    }

    if (!reference) return;
    // A device is rejected only if none of its comparable branch metrics contributes.
    std::map<std::pair<Str, Str>, bool> contributes;
    const auto averages = deviceAverages(w.results);
    for (int k = firstMetric; k < 8; ++k) {
        const auto key = columns[k].key;
        Vector<double> values;
        for (auto& d : averages)
            if (d.result->cohort == reference->cohort && d.result->family == family &&
                d.condition == condition && d.metric->key == key &&
                d.metric->branch == (key == "DeltaVT" ? Str(pair) : branch)) {
                values.push_back(d.value * columns[k].scale);
                if (key != "DeltaVT") contributes[{d.result->substrate, d.result->device}] |= std::isfinite(d.value);
            }
        columns[k].overall = summarize(key, values);
    }
    devices = size_t(std::ranges::count_if(contributes, [](const auto& entry) { return entry.second; }));
    rejected = contributes.size() - devices;
}

void tsvField(Text& tsv, Str text) {
    if (!text.empty() && Str("=+-@").find(text.front()) != Str::npos) tsv += '\'';
    for (char c : text) tsv += static_cast<unsigned char>(c) < ' ' ? ' ' : c;
    tsv += '\t';
}
} // namespace

Text Studio::resultsTsv(Workspace& w) {
    if (impl->dirty) impl->lists(w);
    if (selected >= w.results.size()) return {};
    const ResultsTable table(*impl, w);
    const bool tr = table.firstMetric == 1;
    Text tsv(table.columns[0].key);
    tsv += "\tCohort\tCondition\tBranch\t";
    for (int k = 1; k < 8; ++k) {
        const auto& col = table.columns[k];
        tsvField(tsv, col.title(!tr && k == 1 ? "VGS" : col.key));
    }
    tsv += "Status\r\n";
    for (const auto& row : table.rows) {
        tsvField(tsv, row.name);
        tsvField(tsv, row.cohort);
        tsvField(tsv, row.condition);
        tsvField(tsv, row.branch);
        if (!tr) {
            if (row.branch.starts_with("VGS=")) tsv.append(row.branch.substr(4, row.branch.find(' ') - 4));
            tsv += '\t';
        }
        for (int k = table.firstMetric; k < 8; ++k) tsv.append(number(row.cells[k])).append("\t");
        if (row.manual && !row.excluded && row.state != State::ok) tsv += "Manual / ";
        tsv.append(row.excluded ? "Excluded" : row.notMeasured ? "Not measured" :
                   row.state == State::error ? "Rejected" : row.state == State::geometry ? "Geometry" :
                   row.state == State::warn ? "Warn" : row.manual ? "Manual" : "Auto").append("\r\n");
    }
    constexpr Str labels[]{"Mean", "SD", "CoV (%)", "GSD", "n", "Rejected"};
    for (size_t i = 0; i < std::size(labels); ++i) {
        tsv.append("Overall ").append(labels[i]).append("\t");
        tsvField(tsv, table.reference->cohort);
        tsvField(tsv, table.condition);
        tsvField(tsv, table.branch);
        if (!tr) tsv += '\t';
        for (int k = table.firstMetric; k < 8; ++k) {
            const auto& stat = table.columns[k].overall;
            const double values[]{stat.mean, stat.sd, stat.cov, stat.gsd, double(stat.n), double(stat.rejected)};
            tsv.append(number(values[i])).append("\t");
        }
        tsv.append("\r\n");
    }
    return tsv;
}

namespace {
constexpr float drawerHeaderH = 31, overallFooterH = 46;

// Header, scrollable rows and the fixed footer must use the same column boundaries.
struct Drawer {
    Studio::Impl& view;
    const ResultsTable& table;
    const R r;
    const bool tr;
    float widths[9]{}, xs[9]{};

    Drawer(Studio::Impl& studio, const ResultsTable& data)
        : view(studio), table(data), r(studio.s.layout.drawer), tr(data.firstMetric == 1) {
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
    }

    R cellRect(int i, float y) const {
        float pad = i == 0 ? 10.f : 3.f, gap = i == 7 && !tr ? 12.f : 3.f; // keep the last value clear of Status
        return {xs[i] + pad, y, widths[i] - pad - gap, 21};
    }

    void cell(int i, float y, Str value, float size, Ink ink, bool bold = false, float height = Tokens::rowH) {
        auto rect = cellRect(i, y);
        rect.h = height;
        const float available = rect.w;
        float used = view.measure.advance(value, size, bold);
        if (used > available) size *= (available - 1) / used;
        view.centerText(rect, value, {size, ink, bold, i && i < 8 ? 2 : 0});
    }

    void header();
    void rows(float top, float bottom);
    void overall(float bottom);
};

void Drawer::header() {
    view.box(r, surface);
    view.box({r.x, r.y, r.w, drawerHeaderH}, mat);
    view.line(r.x, r.y, r.x + r.w, r.y, edge);
    for (int k = view.s.copied ? 1 : 0; k < 8; ++k) {
        const auto& col = table.columns[k];
        cell(k, r.y, col.title(metricName(col.key)), r.w < 850 ? Tokens::caption : Tokens::small, muted, false, drawerHeaderH);
    }
    cell(8, r.y, tr && view.both ? Text(table.branch) + " status" : "Status", Tokens::small, muted, false, drawerHeaderH);
    R buttonRect{r.x + 52, r.y + 4, 46, 23};
    if (view.s.copied) {
        view.badge({r.x + 9, r.y + 5, widths[0] - 12, 21}, State::ok, "Copied TSV");
    } else if (table.reference) view.compactButton(buttonRect, "Copy", Act::copy);
}

void Drawer::rows(float top, float bottom) {
    const int previousCapacity = view.tableCapacity;
    view.tableCapacity = std::max(0, int((bottom - top) / Tokens::rowH));
    const int count = int(table.rows.size()), selectedRow = table.selectedRow;
    if (selectedRow >= 0 && view.tableCapacity && (selectedRow != view.lastTableRow || view.tableCapacity < previousCapacity))
        view.tableScroll = std::clamp(view.tableScroll, std::max(0, selectedRow - view.tableCapacity + 1), selectedRow);
    view.lastTableRow = selectedRow;
    view.tableScroll = std::clamp(view.tableScroll, 0, std::max(0, count - view.tableCapacity));
    for (int i = view.tableScroll; i < std::min(count, view.tableScroll + view.tableCapacity); ++i) {
        const auto& row = table.rows[i];
        const float y = top + Tokens::rowH * (i - view.tableScroll);
        R rect{r.x, y, r.w, Tokens::rowH};
        if (i == selectedRow) view.box(rect, selectedFill);
        else if (rect.contains(view.pointerX, view.pointerY)) view.box(rect, raised);
        else if (i % 2) view.box(rect, bg);
        view.line(r.x, y + Tokens::rowH, r.x + r.w, y + Tokens::rowH, grid);
        view.hit(rect, Act::row, row.index);
        view.targets.back().series = row.series;
        const bool showDrain = view.s.tlm && !row.condition.empty(), active = row.index == view.s.selected;
        const auto name = middle(view.measure, row.name, widths[0] - 13, 12, active);
        const auto ink = row.excluded ? muted : primary;
        cell(0, y, name, 12, row.state == State::error ? muted : ink, active, showDrain ? 16.f : rect.h);
        if (showDrain)
            cell(0, y + 16, middle(view.measure, row.condition, widths[0] - 13, 10, false), 10, muted, false, 16);
        if (!tr) {
            Text bias = branchName(row.branch);
            if (bias.starts_with("V_{GS} = ")) bias.erase(0, 9);
            if (bias.ends_with(" V")) bias.resize(bias.size() - 2);
            cell(1, y, bias, 12, ink);
        }
        for (int k = table.firstMetric; k < 8; ++k)
            cell(k, y, fmt(row.cells[k], 3, true), r.w < 850 ? 10.f : 12.f, ink);
        R badges{xs[8] + 3, y + (rect.h - 18) / 2, widths[8] - 13, 18};
        if (row.excluded) {
            const float strikeY = y + (showDrain ? 9 : 17);
            view.line(r.x + 10, strikeY, r.x + 10 + view.measure.advance(name, 12, active), strikeY, muted);
            view.badge(badges, State::excluded);
            continue;
        }
        Str pill = row.pill;
        if (row.manual) {
            view.badge({badges.x, badges.y, 45, badges.h}, State::manual);
            if (row.state == State::ok) continue;
            badges.x += 49;
            badges.w -= 49;
            // Fall back to the short status when its detail does not fit beside Manual.
            if (!pill.empty() && view.measure.advance(pill, 10, true) + 10 > badges.w) pill = {};
        }
        if (row.notMeasured)
            cell(8, y, "Not measured", 10, muted);
        else
            view.badge(badges, row.state, pill);
    }
    if (count > view.tableCapacity && view.tableCapacity) {
        float unit = Tokens::rowH * view.tableCapacity / count;
        view.box({r.x + r.w - 5, top + view.tableScroll * unit, 4, view.tableCapacity * unit}, gray, 2);
    }
}

void Drawer::overall(float bottom) {
    view.box({r.x, bottom, r.w, overallFooterH}, raised);
    view.line(r.x, bottom, r.x + r.w, bottom, edge, 1.5f);
    if (!table.reference) return;
    constexpr float line1Y = 4, line1H = 18, line2Y = 23, line2H = 14; // Keeps bottom >= 9 DIP clear of drop outline.
    const auto n = table.devices;
    const float valueSz = r.w < 850 ? Tokens::small : Tokens::body;
    const float spreadSz = Tokens::caption;
    for (int k = table.firstMetric; k < 8; ++k) {
        const auto key = table.columns[k].key;
        const auto& stat = table.columns[k].overall;
        int exponent = 0;
        const bool reliability = key == "r_sat" || key == "r_lin";
        Text value = fmt(stat.mean, reliability ? 4 : 3, true, &exponent), spread;
        bool zero = stat.sd < 1e-12 * std::abs(stat.mean);
        if (std::isfinite(stat.gsd))
            spread = "×/÷ " + fmt(stat.gsd, 3, true);
        else if (std::isfinite(stat.cov))
            spread = "± " + fmt(zero ? 0 : stat.cov, 3) + "%";
        else if ((reliability || key == "VT" || key == "Von" || key == "DeltaVT") && std::isfinite(stat.sd)) {
            // Match the last printed mean digit; share its exponent when using scientific notation.
            double sd = zero ? 0 : stat.sd;
            Text mantissa = value, suffix;
            if (const auto at = value.find(" × "); at != Text::npos) {
                suffix = value.substr(at);
                mantissa = value.substr(0, at);
                sd = sd / std::pow(10., exponent / 2) / std::pow(10., exponent - exponent / 2);
            }
            const auto point = mantissa.find('.');
            const int decimals = point == Text::npos ? 0 : int(mantissa.size() - point - 1);
            char digits[320]; // fixed-format double (at most 309 integer digits)
            auto end = std::to_chars(std::begin(digits), std::end(digits), sd, std::chars_format::fixed, decimals);
            spread = "± " + Text(digits, end.ptr) + suffix;
        }
        auto rect = cellRect(k, bottom + line1Y);
        rect.h = line1H;
        const bool partial = stat.n && stat.n < n;
        if (partial) {
            const Text tag = "n=" + std::to_string(stat.n);
            const float pillW = std::round(view.measure.advance(tag, Tokens::caption) + 8);
            const float gap = 5;
            const float maxValW = std::max(12.f, rect.w - pillW - gap);
            float sz = valueSz;
            const float used = view.measure.advance(value, sz, true);
            if (used > maxValW) sz *= (maxValW - 1) / used;
            const float valW = view.measure.advance(value, sz, true);
            const float pillX = std::max(rect.x, rect.x + rect.w - valW - gap - pillW);
            const R pill{pillX, bottom + line1Y + 2, pillW, 14};
            view.plate(pill, surface, edge, Tokens::pill);
            view.centerText(pill, tag, {Tokens::caption, muted, false, 1});
            view.centerText({rect.x, rect.y, rect.w, rect.h}, value, {sz, primary, true, 2});
        } else {
            cell(k, bottom + line1Y, value, valueSz, primary, true, line1H);
        }
        if (!spread.empty()) cell(k, bottom + line2Y, spread, spreadSz, muted, false, line2H);
    }
    Text countLabel = "n = " + std::to_string(n);
    if (table.rejected) countLabel += ", " + std::to_string(table.rejected) + " rej.";
    cell(0, bottom + line1Y, "Overall", valueSz, primary, true, line1H);
    cell(0, bottom + line2Y, countLabel, spreadSz, muted, false, line2H);
}
} // namespace

void Studio::Impl::drawer(const Workspace& w) {
    const R r = s.layout.drawer;
    if (!r.h) return;
    const ResultsTable table(*this, w);
    Drawer panel(*this, table);
    const float bottom = r.y + r.h - overallFooterH;
    panel.header();
    panel.rows(r.y + drawerHeaderH, bottom);
    panel.overall(bottom);
}
} // namespace px
