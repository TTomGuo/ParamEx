#pragma once
#include "analysis.h"
#include <algorithm>
#include <cmath>

namespace px::detail {

// Within a monotone branch (or sorted output fit) repeated voltages are adjacent.
inline size_t nthDistinctVoltage(std::span<const Point> points, size_t n) {
    if (points.size() >= n)
        for (size_t i = 0; i < points.size(); ++i)
            if ((i == 0 || points[i].x != points[i - 1].x) && --n == 0) return i;
    return points.size();
}

inline bool positive(double value) {
    return std::isfinite(value) && value > 0;
}
inline double drainTolerance(double bias) {
    return (std::max)(.002, .001 * std::abs(bias));
}
inline double cell(const Vector<double>* column, size_t index) {
    return column && index < column->size() ? (*column)[index] : noMetric;
}
inline double parameter(const Sweep& s, const char* key) {
    auto found = s.meta.find(key);
    if (found == s.meta.end()) return noMetric;
    double v = noMetric;
    return parseNumber(found->second, v) ? v : noMetric;
}
inline Text gateLabel(double gate) {
    // Saved Output and TLM overrides use this label as their branch identifier.
    return "VGS=" + number(gate) + " V";
}
// This is a readback noise envelope, not a minimum separation between programmed holds.
inline constexpr double gateNoiseSpan = .002;
Vector<double> gateReadings(const Sweep& sweep);

inline Metric metric(std::string_view key, std::string_view branch, double value, std::string_view reason = {}) {
    Metric m;
    m.key = key;
    m.branch = branch;
    m.value = value;
    m.reason = reason;
    if (!std::isfinite(value)) m.status = "Err";
    return m;
}
inline void addDerived(Analysis& a, const Metric& fit, const char* key, double value, const char* failure) {
    auto m = fit;
    m.key = key;
    m.value = value;
    if (!std::isfinite(value)) {
        m.status = "Err";
        if (std::isfinite(fit.value) || m.reason.empty()) m.reason = failure;
    }
    a.metrics.push_back(std::move(m));
}
inline const Override* window(std::span<const Override> windows, std::string_view group,
                              std::initializer_list<std::string_view> keys) {
    for (const auto& w : windows)
        if (w.branch == group && std::find(keys.begin(), keys.end(), w.metric) != keys.end()) return &w;
    return nullptr;
}
inline bool validWindow(const Override& w) {
    return std::isfinite(w.xMin) && std::isfinite(w.xMax) && w.xMin < w.xMax;
}
inline void windowBounds(Metric& m, const Override& w) {
    m.manual = true;
    m.xMin = w.xMin;
    m.xMax = w.xMax;
}
inline void manualFit(Metric& m, const Override& w) {
    windowBounds(m, w);
    m.status = "Manual";
    m.reason = w.hasReason() ? w.reason : Text{};
}
inline void warnFit(Metric& m, std::string_view warning) {
    m.status = "Warn";
    if (!m.reason.empty()) m.reason += ' ';
    m.reason += warning;
}
inline void setFit(Metric& m, const Fit& f, std::span<const Point> points, const Override* w) {
    const auto [low, high] =
        std::minmax_element(points.begin(), points.end(), [](Point a, Point b) { return a.x < b.x; });
    m.xMin = low->x;
    m.xMax = high->x;
    m.slope = f.slope;
    m.intercept = f.intercept;
    m.r2 = f.r2;
    m.n = points.size();
    m.status = "Auto";
    m.reason.clear();
    if (w) manualFit(m, *w);
}
inline void failedReview(Metric& m, const Override* w) {
    if (!w) return;
    windowBounds(m, *w);
    if (!validWindow(*w)) m.reason = "Manual window requires finite ordered bounds.";
    if (w->hasReason()) m.reason += " (review: " + w->reason + ")";
}
inline void invalidRows(Analysis& a, size_t count, const char* kind) {
    if (count) a.diagnostics.push_back(std::to_string(count) + " invalid " + kind + " row(s).");
}
} // namespace px::detail
