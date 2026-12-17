#pragma once
#include "../core/numeric.h"
#include "../core/model.h"
#include <span>
#include <string_view>

#ifdef _WINDOWS_
#error Physics must be independent of the Windows SDK
#endif

namespace px {

inline constexpr double noMetric = missing;
inline constexpr double defaultLeakageFactor = 3;

struct Metric {
    std::string_view
        key; // Physics vocabulary has static storage; branches and reasons are measured or reviewed text.
    Text branch;
    double value = noMetric;
    std::string_view status = "Auto";
    Text reason;
    double xMin = noMetric, xMax = noMetric, r2 = noMetric, slope = noMetric, intercept = noMetric;
    size_t n = 0;
    bool manual = false;         // Fit-window provenance, independent of Warn or Err status.
    size_t tlmGate = Text::npos; // Index into this analysis's gate scopes, also for derived metrics.
};

struct Curve {
    std::string_view key;
    Text branch;
    Vector<Point> points;
};

// Bounds retain all signed readbacks, not just a representative voltage. An empty
// programmed span means there was no recorded setpoint (a readback can still be known).
struct VoltageSpan {
    double low = INFINITY, high = -INFINITY;
    void include(double voltage);
    bool merge(const VoltageSpan& other);
};
struct TlmDrain {
    VoltageSpan start, end, nominal;
    bool swept = false;
    VoltageSpan nominalEnd{}; // Programmed stop for a declared sweep (nominal is its start).
};
struct TlmGate {
    Text branch;
    TlmDrain drain;
    Text condition;
};
// Within one cohort, assign a label per branch and bounded drain population.
void labelTlmPopulations(Vector<TlmGate*>& gates);

struct Analysis {
    Vector<Metric> metrics;
    Vector<Curve> curves;
    Vector<Text> diagnostics;
    Vector<TlmGate> tlmGates; // In gate order, including rejected gates.
};

struct TlmInput {
    const Sweep* sweep;
    Geometry geometry;
    Text source;
};

struct Summary {
    size_t n = 0, rejected = 0;
    double mean = noMetric, sd = noMetric, cov = noMetric, gsd = noMetric;
};
enum class Spread { none, cov, gsd };
Spread spreadFor(std::string_view key);

// Ci is nF/cm² throughout the public interface. Voltages are V and currents are A.
double stackCi(std::span<const DielectricLayer> layers);
double resolvedCi(const Geometry& geometry);
double fixedDrain(const Sweep& sweep, bool measuredOnly = false);
bool heldGateSteps(const Sweep& sweep);
Analysis transfer(const Sweep& sweep, const Geometry& geometry, std::span<const Override> windows = {},
                  double leakageFactor = defaultLeakageFactor);
// Reuse the resolved branch and measured curves for a Studio drag.
Analysis previewTransfer(const Sweep&, const Geometry&, const Analysis&, const Override&);
Analysis output(const Sweep& sweep, std::span<const Override> windows = {});
Analysis tlm(std::span<const TlmInput> inputs, std::span<const Override> windows = {},
             double leakageFactor = defaultLeakageFactor);
Summary summarize(std::string_view key, std::span<const double> values);

} // namespace px
