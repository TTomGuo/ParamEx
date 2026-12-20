#pragma once
#include "physics/analysis.h"
#include "io/workbook.h"
#include <optional>

namespace px {
// Unscaled result units. Numeric reports may choose a shared SI prefix per metric.
std::string_view resultUnit(std::string_view key);
struct Result {
    Text cohort, substrate, device, family, source, sweep, condition;
    Analysis analysis;
    double lengthUm = missing;             // Effective channel length of this raw TLM input.
    std::optional<Geometry> fitGeometry{}; // Resolved inputs of this sweep, shared by the solver and Studio.
    bool excluded = false;
    // Stable through workspace copies. Rebuilt with the rows after structural changes.
    struct Origin {
        size_t cohort = Text::npos, substrate = Text::npos, device = Text::npos;
        size_t firstInput = 0, input = Text::npos, sweep = Text::npos;
    } origin{};
    bool inTlmGroup(std::string_view lot, std::string_view sub) const {
        return !excluded && family == "TLM" && !source.empty() && cohort == lot && substrate == sub;
    }
    const Text& conditionFor(std::string_view branch) const;
    const Text& conditionFor(const Metric& m) const {
        return m.tlmGate == Text::npos ? condition : analysis.tlmGates[m.tlmGate].condition;
    }
};
struct SourceWarning {
    size_t input;
    Text cohort, substrate, device, source, reason;
};
struct DeviceAverage {
    const Result* result;
    const Metric* metric;
    double value;
    std::string_view condition;
};
// Summary group first (cohort, family, condition, branch), then metric, substrate, device.
Vector<DeviceAverage> deviceAverages(std::span<const Result> results);
// The Results and Diagnostics sheets retain source identity. Summary counts physical devices.
Vector<Sheet> resultTables(std::span<const Result> results, std::span<const SourceWarning> warnings = {});
} // namespace px
