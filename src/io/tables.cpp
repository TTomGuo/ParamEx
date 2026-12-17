#include "tables.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>

namespace px {
namespace {
Cell numericCell(double value) {
    return std::isfinite(value) ? Cell(value) : Cell{};
}
struct Unit {
    const char* name = "";
    double factor = 1;
};
Unit displayUnit(std::string_view key, Vector<double> values) {
    const bool current = key == "Ion" || key == "Ioff" || key == "Isat";
    const bool gm = key == "gm_max" || key == "gds" || key == "g_ohmic";
    if (current || gm) {
        auto magnitude = quantile(std::move(values), 0.5);
        if (magnitude < 1e-9) return {current ? "pA" : "pS", 1e12};
        if (magnitude < 1e-6) return {current ? "nA" : "nS", 1e9};
        if (magnitude < 1e-3) return {current ? "µA" : "µS", 1e6};
        if (magnitude < 1) return {current ? "mA" : "mS", 1e3};
        return {current ? "A" : "S"};
    }
    static constexpr struct {
        const char* metric;
        const char* unit;
    } units[] = {{"VT", "V"},
                 {"Von", "V"},
                 {"DeltaVT", "V"},
                 {"VA", "V"},
                 {"SS", "mV/dec"},
                 {"mu_lin", "cm²/(V·s)"},
                 {"mu_sat", "cm²/(V·s)"},
                 {"mu0", "cm²/(V·s)"},
                 {"r_lin", "%"},
                 {"r_sat", "%"},
                 {"K", "A/V²"},
                 {"Rsh", "Ω/□"},
                 {"RcW", "Ω·cm"},
                 {"LT", "µm"},
                 {"Rc", "Ω"},
                 {"2Rc", "Ω"},
                 {"ro", "Ω"},
                 {"Ron", "Ω"},
                 {"lambda", "1/V"}};
    for (const auto& u : units)
        if (key == u.metric) return {u.unit};
    return {};
}
void appendText(Vector<Cell>& row, std::initializer_list<std::string_view> fields) {
    for (auto field : fields) row.emplace_back(std::in_place_type<Text>, field);
}
void appendNumbers(Vector<Cell>& row, std::initializer_list<double> values) {
    for (double value : values) row.push_back(numericCell(value));
}
Vector<Cell>& addResultRow(Grid& grid, const Result& r, std::string_view condition) {
    auto& row = grid.emplace_back();
    row.reserve(grid.front().size());
    appendText(row, {r.cohort, r.substrate, r.device, r.family, r.source, r.sweep, condition});
    return row;
}
bool internalMetric(std::string_view key) {
    return key == "direction" || key == "rows";
}
auto groupKey(const DeviceAverage& row) {
    const auto& r = *row.result;
    return std::tie(r.cohort, r.family, row.condition, row.metric->branch);
}
auto deviceKey(const DeviceAverage& row) {
    const auto& r = *row.result;
    const auto& m = *row.metric;
    return std::tie(r.cohort, r.family, row.condition, m.branch, m.key, r.substrate, r.device);
}
} // namespace

const Text& Result::conditionFor(std::string_view branch) const {
    for (const auto& gate : analysis.tlmGates)
        if (gate.branch == branch) return gate.condition;
    return condition;
}

Vector<DeviceAverage> deviceAverages(std::span<const Result> results) {
    Vector<DeviceAverage> rows;
    for (const auto& r : results) {
        if (r.excluded) continue;
        for (const auto& m : r.analysis.metrics)
            if (!internalMetric(m.key))
                rows.push_back({&r, &m, m.status == "Err" ? missing : m.value, r.conditionFor(m)});
    }
    std::ranges::sort(rows, {}, deviceKey);
    size_t written = 0;
    for (size_t i = 0; i < rows.size();) {
        auto row = rows[i];
        size_t n = 0;
        double average = 0;
        do {
            const double value = rows[i++].value;
            if (std::isfinite(value)) average += (value - average) / ++n;
        } while (i < rows.size() && deviceKey(row) == deviceKey(rows[i]));
        row.value = n ? average : missing;
        rows[written++] = row;
    }
    rows.resize(written);
    return rows;
}

Vector<Sheet> resultTables(std::span<const Result> results, std::span<const SourceWarning> warnings) {
    Vector<Sheet> sheets(3);
    auto& detail = sheets[0];
    auto& summary = sheets[1];
    auto& diag = sheets[2];
    detail.name = "Results";
    appendText(detail.rows.emplace_back(), {"Cohort",
                                            "Substrate",
                                            "Device",
                                            "Family",
                                            "Source",
                                            "Sweep",
                                            "Condition",
                                            "Branch",
                                            "Metric",
                                            "Value",
                                            "Unit",
                                            "Status",
                                            "Reason",
                                            "xMin",
                                            "xMax",
                                            "R²",
                                            "Points",
                                            "Slope (native units)",
                                            "Intercept (native units)",
                                            "Fit mode",
                                            "Lot status"});
    diag.name = "Diagnostics";
    appendText(diag.rows.emplace_back(), {"Cohort", "Substrate", "Device", "Family", "Source", "Sweep",
                                          "Condition", "Status", "Diagnostic"});
    for (const auto& w : warnings)
        appendText(diag.rows.emplace_back(),
                   {w.cohort, w.substrate, w.device, {}, w.source, {}, {}, "Warn", w.reason});
    struct Column {
        Vector<double> magnitudes;
        Unit unit;
        Spread spread;
    };
    std::map<std::string_view, Column> columns;
    for (const auto& r : results)
        for (const auto& m : r.analysis.metrics) {
            auto& column = columns[m.key];
            if (std::isfinite(m.value) && m.value != 0) column.magnitudes.push_back(std::abs(m.value));
        }
    for (auto& [key, column] : columns) {
        column.unit = displayUnit(key, std::move(column.magnitudes));
        column.spread = spreadFor(key);
    }
    for (auto& r : results) {
        for (const auto& reason : r.analysis.diagnostics) {
            auto& row = addResultRow(diag.rows, r, r.condition);
            appendText(row, {r.analysis.metrics.empty() ? "Err" : "Warn", reason});
        }
        if (r.analysis.metrics.empty()) {
            auto& row = addResultRow(detail.rows, r, r.condition);
            row.resize(row.size() + 4);
            appendText(row, {"Err", r.analysis.diagnostics.empty() ? "No supported measurement"
                                                                   : r.analysis.diagnostics.front()});
            row.resize(detail.rows.front().size() - 1);
            appendText(row, {r.excluded ? "Excluded" : ""});
        }
        for (auto& m : r.analysis.metrics) {
            const auto& u = columns.at(m.key).unit;
            auto& row = addResultRow(detail.rows, r, r.conditionFor(m));
            appendText(row, {m.branch, m.key});
            row.push_back(numericCell(m.value * u.factor));
            appendText(row, {u.name, m.status, m.reason});
            appendNumbers(row,
                          {m.xMin, m.xMax, m.r2, m.n ? static_cast<double>(m.n) : missing, m.slope, m.intercept});
            appendText(row, {m.manual ? "Manual" : "", r.excluded ? "Excluded" : ""});
        }
    }
    summary.name = "Summary";
    appendText(summary.rows.emplace_back(), {"Cohort", "Family", "Condition", "Branch"});
    appendText(summary.rows.emplace_back(), {"", "", "", ""});
    std::erase_if(columns, [](const auto& entry) { return internalMetric(entry.first); });
    auto devices = deviceAverages(results);
    for (size_t i = 0; i < devices.size();) {
        // Every reportable metric has a device row, even if rejected. Emit headers with the first group.
        const bool firstGroup = i == 0;
        const auto& group = devices[i];
        const auto& r = *group.result;
        auto& row = summary.rows.emplace_back();
        appendText(row, {r.cohort, r.family, group.condition, group.metric->branch});
        for (const auto& [key, column] : columns) {
            Vector<double> perDevice;
            while (i < devices.size() && groupKey(group) == groupKey(devices[i]) && devices[i].metric->key == key)
                perDevice.push_back(devices[i++].value);
            auto s = summarize(key, perDevice);
            auto stat = [&](const char* name, double value) {
                if (firstGroup) {
                    Text label(key);
                    if (column.unit.name[0]) label.append(" (").append(column.unit.name).append(")");
                    summary.rows[0].emplace_back(std::move(label));
                    summary.rows[1].emplace_back(name);
                }
                row.push_back(numericCell(value));
            };
            stat("Mean", s.mean * column.unit.factor);
            stat("SD", s.sd * column.unit.factor);
            if (column.spread == Spread::cov) stat("CoV (%)", s.cov);
            if (column.spread == Spread::gsd) stat("GSD", s.gsd);
            stat("n", static_cast<double>(s.n));
            stat("n_rejected", static_cast<double>(s.rejected));
        }
    }
    return sheets;
}
} // namespace px
