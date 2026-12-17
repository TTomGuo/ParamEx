#include "detail.h"

namespace px {
using namespace detail;
namespace {
// For repeated ADC codes, require excursions to both sides of the declared hold
// and back again. Three distinct ramp voltages at a different constant bias
// already support a separate fit; don't erase that plateau as readback noise.
bool quantizedHold(std::span<const double> values, double recorded) {
    if (!std::isfinite(recorded)) return false;
    int previousSide = 0, crossings = 0;
    bool isolated = false;
    for (size_t i = 0; i < values.size();) {
        size_t end = i + 1;
        while (end < values.size() && values[end] == values[i]) ++end;
        isolated |= end - i == 1;
        if (values[i] != recorded) {
            if (end - i >= 3) return false;
            const int side = values[i] > recorded ? 1 : -1;
            if (previousSide && previousSide != side) ++crossings;
            previousSide = side;
        }
        i = end;
    }
    return isolated && crossings >= 3;
}

// A noisy hold fluctuates during one uninterrupted ramp of the other bias.
Vector<double> resolveReadback(const Vector<double>& measured, const Vector<double>& ramp, double noiseSpan,
                               double recorded, bool useRecordedCenter) {
    auto resolved = measured;
    const size_t n = (std::min)(ramp.size(), resolved.size());
    for (size_t i = 0; i + 1 < n;) {
        const bool up = ramp[i + 1] > ramp[i];
        size_t end = i + 1;
        while (end < n && std::isfinite(ramp[end - 1]) && std::isfinite(ramp[end]) &&
               (up ? ramp[end] > ramp[end - 1] : ramp[end] < ramp[end - 1]))
            ++end;
        auto first = resolved.begin() + i, last = resolved.begin() + end;
        if (end - i >= 3 && std::all_of(first, last, [](double v) { return std::isfinite(v); }) &&
            !std::is_sorted(first, last) && !std::is_sorted(first, last, std::greater<>())) {
            auto [lo, hi] = std::minmax_element(first, last);
            if (*hi - *lo <= noiseSpan && std::any_of(first, last, [&](double v) { return v > *lo && v < *hi; }) &&
                (std::adjacent_find(first, last) == last || quantizedHold({first, last}, recorded))) {
                double center = quantile(Vector<double>(first, last), .5);
                if (useRecordedCenter && std::isfinite(recorded) && std::abs(*lo - recorded) <= noiseSpan &&
                    std::abs(*hi - recorded) <= noiseSpan)
                    center = recorded;
                std::fill(first, last, center);
            }
        }
        i = end;
    }
    return resolved;
}
} // namespace

Vector<double> detail::gateReadings(const Sweep& s) {
    const auto vg = s.get(Role::VG), vd = s.get(Role::VD);
    if (!vg) return {};
    return vd ? resolveReadback(*vg, *vd, gateNoiseSpan, parameter(s, "VGS"), true) : *vg;
}

bool heldGateSteps(const Sweep& s) {
    const auto gate = gateReadings(s);
    const auto vd = s.get(Role::VD);
    if (!vd || vd->size() != gate.size() || gate.empty()) return false;
    for (size_t i = 0; i < gate.size();) {
        size_t end = i + 1;
        while (end < gate.size() && gate[end] == gate[i]) ++end;
        if (!std::isfinite(gate[i]) || !std::isfinite((*vd)[i]) ||
            std::none_of(vd->begin() + i, vd->begin() + end,
                         [&](double v) { return std::isfinite(v) && v != (*vd)[i]; }))
            return false;
        i = end;
    }
    return true;
}

double fixedDrain(const Sweep& s, bool measuredOnly) {
    const auto bias = s.get(Role::VD);
    double recorded = noMetric;
    if (!measuredOnly && s.meta.contains("VDS")) {
        recorded = parameter(s, "VDS");
        if (!positive(std::abs(recorded))) return noMetric;
    }
    if (!bias) return recorded;
    const double median = quantile(*bias, .5);
    if (!positive(std::abs(median))) return noMetric;
    const double tolerance = drainTolerance(median);
    for (double v : *bias)
        if (!positive(std::abs(v)) || std::abs(v - median) > tolerance ||
            (std::isfinite(recorded) && std::abs(v - recorded) > drainTolerance(recorded)))
            return noMetric;
    if (!std::isfinite(recorded) && std::ranges::any_of(*bias, [&](double v) { return v != median; })) {
        const auto gate = s.get(Role::VG);
        if (!gate || gate->size() != bias->size()) return noMetric;
        const auto holds = resolveReadback(*bias, *gate, 2 * tolerance, parameter(s, "VDS"), false);
        if (std::ranges::any_of(holds, [&](double v) { return v != holds.front(); })) return noMetric;
    }
    return median;
}
} // namespace px
