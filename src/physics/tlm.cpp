#include "detail.h"
#include "../io/measurement.h"
#include <map>
#include <numeric>
#include <set>
#include <tuple>

namespace px {
using namespace detail;
void VoltageSpan::include(double v) {
    low = std::min(low, v);
    high = std::max(high, v);
}
bool VoltageSpan::merge(const VoltageSpan& other) {
    include(other.low);
    include(other.high);
    const double scale = std::min(std::abs(low), std::abs(high));
    return high - low <= std::min(drainTolerance(scale), .01 * scale);
}
namespace {
using Gate = std::pair<bool, double>; // false = ungated.
// Use one bounded span, not pairwise chaining. Programmed holds remain distinct even inside the noise envelope.
bool mergeDrain(TlmDrain& a, const TlmDrain& b) {
    if (a.swept != b.swept) return false;
    if (a.swept && (a.start.low > a.end.low) != (b.start.low > b.end.low)) return false;
    auto setpoint = [](VoltageSpan& target, VoltageSpan incoming) {
        if (!std::isfinite(incoming.low)) return true;
        target.include(incoming.low);
        target.include(incoming.high);
        return target.low == target.high;
    };
    return setpoint(a.nominal, b.nominal) && setpoint(a.nominalEnd, b.nominalEnd) && a.start.merge(b.start) &&
           a.end.merge(b.end);
}
struct DeviceResistance {
    double length, width, resistance, ci;
    TlmDrain drain;
    const Sweep* gateScan;
};
using LengthGroups = std::map<Gate, Vector<DeviceResistance>>;
struct Sheet {
    double gate, rsh, rcw, ci;
    TlmDrain drain;
    size_t scope;
};

void collect(const TlmInput& input, LengthGroups& groups, double leakageFactor, Analysis& a) {
    const auto* s = input.sweep;
    const Text& name = input.source;
    if (!s) {
        a.diagnostics.push_back(name + ": no TLM sweep.");
        return;
    }
    for (const auto& d : s->diagnostics) a.diagnostics.push_back(name + ": " + d);
    const auto& g = input.geometry;
    double length = g.lengthUm, width = g.widthUm;
    if (!std::isfinite(length)) length = parameter(*s, "L_um");
    if (!std::isfinite(length) && !s->meta.contains("L_um")) {
        length = channelLengthFromPath(name, true);
        if (!std::isfinite(length)) length = channelLengthFromPath(s->name);
        if (std::isfinite(length)) a.diagnostics.push_back(name + ": L inferred from path");
    }
    if (!std::isfinite(width)) width = parameter(*s, "W_um");
    auto *id = s->get(Role::ID), *is = s->get(Role::IS), *ig = s->get(Role::IG);
    auto *vd = s->get(Role::VD), *vg = s->get(Role::VG);
    if (!positive(length) || !positive(width) || !id || id->empty()) {
        a.diagnostics.push_back(name + ": TLM requires positive L, W and measured ID.");
        return;
    }
    const double fixedVd = parameter(*s, "VDS"), fixedVg = parameter(*s, "VGS");
    const double start = parameter(*s, "primary_start"), stop = parameter(*s, "primary_stop");
    const double primary = parameter(*s, "drain_primary");
    const bool drainPrimary = primary == 1;
    const bool endpoints = std::isfinite(start) && std::isfinite(stop);
    const bool programmed = drainPrimary && endpoints && start != stop;
    // A generic channel-list nominal is not a hold on a measured, potentially swept drain.
    const bool declaredHold = s->meta.contains("VDS") &&
                              (!s->meta.contains("VDS_from_channels") || primary == 0 || (!vd && !drainPrimary));
    const double hold = declaredHold ? fixedVd : drainPrimary && start == stop ? start : noMetric;
    const bool setupConflict =
        (s->meta.contains("drain_primary") && !std::isfinite(primary)) || (drainPrimary && !endpoints) ||
        (declaredHold && (!std::isfinite(hold) || programmed || (drainPrimary && hold != start)));
    struct Samples {
        VoltageSpan applied;
        Vector<Point> usable;
        double first = noMetric, previous = noMetric;
        size_t rises = 0, falls = 0;
        void record(double v) {
            if (!std::isfinite(first)) first = v;
            applied.include(v);
            rises += v > previous;
            falls += v < previous;
            previous = v;
        }
    };
    std::map<Gate, Samples> data;
    const auto gates = gateReadings(*s);
    const bool gated = vg || s->meta.contains("VGS");
    const double heldGate = gated ? fixedVg : 0;
    auto active = data.end();
    size_t dropped = 0;
    for (size_t i = 0; i < id->size(); ++i) {
        const double gate = vg ? cell(&gates, i) : heldGate;
        if (!std::isfinite(gate)) {
            ++dropped;
            continue;
        }
        // A drain sweep normally holds one gate across many consecutive rows.
        if (active == data.end() || active->first.second != gate) {
            active = data.try_emplace(Gate{gated, gate}).first;
            if (!vg) active->second.usable.reserve(id->size());
        }
        auto& samples = active->second;
        const double v = vd ? cell(vd, i) : hold;
        if (std::isfinite(v)) samples.record(v);
        double current = std::abs((*id)[i]);
        if (is) {
            const double source = std::abs(cell(is, i));
            current = std::isfinite(source) && std::isfinite(current) ? (std::min)(source, current) : noMetric;
        }
        if (!std::isfinite(v) || !std::isfinite(current) ||
            (ig && !(positive(leakageFactor) && current >= leakageFactor * std::abs(cell(ig, i))))) {
            ++dropped;
            continue;
        }
        if (v != 0 && positive(current))
            samples.usable.push_back({v, current});
        else if (v != 0 || current != 0)
            ++dropped;
    }
    if (dropped)
        a.diagnostics.push_back(name + ": " + std::to_string(dropped) + " invalid or leakage-limited TLM row(s).");
    // Single readbacks in a fixed-drain scan may need alignment across devices.
    const bool readback = vg && data.size() > 1 && data.size() == vg->size() && !s->meta.contains("VGS") &&
                          std::isfinite(fixedDrain(*s));
    for (auto& [gate, samples] : data) {
        auto& group = groups[gate];
        auto& points = samples.usable;
        if (points.empty()) {
            a.diagnostics.push_back(name + ": no usable drain-bias samples.");
            continue;
        }
        const auto [lo, hi] = samples.applied;
        if (lo < 0 && hi > 0) {
            a.diagnostics.push_back(
                name + ": Mixed drain polarities in one TLM sweep; separate positive and negative VDS.");
            continue;
        }
        // Classify all acquired voltages before filtering the usable fit interval.
        // A channel declaration must agree with the data; ordering is only a
        // substitute for setup evidence, never a reason to override a hold.
        auto heldRange = samples.applied;
        if (setupConflict || (std::isfinite(hold) && !heldRange.merge({hold, hold}))) {
            a.diagnostics.push_back(name + ": Incomplete or conflicting TLM drain setup or hold readback.");
            continue;
        }
        if (programmed) {
            const bool down = start > stop;
            auto agrees = [](double observed, double nominal) {
                return (nominal == 0 || observed == 0 || std::signbit(observed) == std::signbit(nominal)) &&
                       std::abs(observed - nominal) <= drainTolerance(nominal);
            };
            if (!(down ? samples.first > samples.previous : samples.first < samples.previous) ||
                !agrees(down ? hi : lo, start) || !agrees(down ? lo : hi, stop) || !agrees(samples.first, start) ||
                !agrees(samples.previous, stop)) {
                a.diagnostics.push_back(name +
                                        ": TLM drain setup endpoints or direction disagree with readbacks.");
                continue;
            }
        }
        const bool monotone = !samples.rises || !samples.falls;
        const bool motion = samples.rises + samples.falls >= 2 || hi - lo > drainTolerance(std::midpoint(lo, hi));
        const bool swept = programmed || (!std::isfinite(hold) && monotone && motion);
        if (!swept && lo != hi && !std::isfinite(hold)) {
            a.diagnostics.push_back(name +
                                    ": Ambiguous TLM drain motion; supply a hold setpoint or drain sweep setup.");
            continue;
        }
        TlmDrain condition{samples.applied, samples.applied, {}, swept};
        if (programmed) {
            condition.nominal.include(start);
            condition.nominalEnd.include(stop);
        }
        if (std::isfinite(hold)) condition.nominal.include(hold);
        if (swept) std::erase_if(points, [](Point p) { return std::abs(p.x) > .2; });
        if (points.empty()) {
            a.diagnostics.push_back(name + ": no low-bias TLM interval at |VD| <= 0.2 V.");
            continue;
        }
        if (swept) {
            auto [first, last] = std::ranges::minmax_element(points, {}, &Point::x);
            if (first->x == last->x) {
                a.diagnostics.push_back(name + ": TLM sweep needs two distinct usable low-bias voltages.");
                continue;
            }
            if (programmed ? start > stop : !samples.rises) std::swap(first, last);
            condition.start = {first->x, first->x};
            condition.end = {last->x, last->x};
        }
        for (auto& p : points) p.x = std::abs(p.x);
        double conductance;
        if (!swept) {
            Vector<double> readings;
            readings.reserve(points.size());
            for (auto p : points) readings.push_back(p.y / p.x);
            conductance = quantile(std::move(readings), .5);
        } else {
            auto fit = regress(points, true);
            if (!(fit.r2 >= .98)) {
                a.diagnostics.push_back(name + ": weak low-bias TLM conductance fit.");
                continue;
            }
            conductance = fit.slope;
        }
        if (positive(conductance))
            group.push_back({length, width, 1 / conductance, resolvedCi(g), condition, readback ? s : nullptr});
        else
            a.diagnostics.push_back(name + ": unresolved TLM conductance.");
    }
}
Text drainLabel(const TlmDrain& d) {
    auto range = [](VoltageSpan v) {
        return v.low == v.high ? number(v.low) : number(v.low) + ".." + number(v.high);
    };
    if (d.swept) {
        Text label = "Sweep VDS=" + range(d.start) + " to " + range(d.end) + " V";
        if (std::isfinite(d.nominal.low)) {
            if (d.nominal.low == d.start.low && d.nominal.high == d.start.high && d.nominalEnd.low == d.end.low &&
                d.nominalEnd.high == d.end.high)
                label += " (programmed)";
            else
                label += " (program " + range(d.nominal) + " to " + range(d.nominalEnd) + " V)";
        }
        return label;
    }
    if (!std::isfinite(d.nominal.low)) return "Read VDS=" + range(d.start) + " V";
    Text label = "VDS=" + number(d.nominal.low) + " V";
    if (d.start.low < d.nominal.low || d.start.high > d.nominal.high) label += " (read " + range(d.start) + " V)";
    return label;
}

void labelBranch(std::span<TlmGate*> gates) {
    struct Population {
        TlmDrain drain;
        Vector<TlmGate*> members;
    };
    Vector<Population> populations;
    for (auto* gate : gates) {
        if (!std::isfinite(gate->drain.start.low)) continue; // Unknown or explicitly mixed.
        Population* target = nullptr;
        bool ambiguousHold = false;
        for (auto& p : populations) {
            auto combined = p.drain;
            if (!mergeDrain(combined, gate->drain)) continue;
            if (std::isfinite(gate->drain.nominal.low) || !std::isfinite(p.drain.nominal.low)) {
                if (!target) target = &p;
                break;
            }
            // Programmed holds sort before readbacks. Don't attribute a readback
            // to one of two compatible holds just because it sorts first.
            if (target) ambiguousHold = true;
            target = ambiguousHold ? nullptr : &p;
        }
        if (target) {
            mergeDrain(target->drain, gate->drain);
            target->members.push_back(gate);
        } else
            populations.push_back({gate->drain, {gate}});
    }
    for (const auto& [d, members] : populations) {
        const auto label = drainLabel(d);
        for (auto* gate : members) gate->condition = label;
    }
}
} // namespace

void labelTlmPopulations(Vector<TlmGate*>& gates) {
    // Sort by the evidence, not by substrate or file order. Never chain adjacent
    // matches: the combined population must pass the same test as a length fit.
    std::ranges::sort(gates, {}, [](const TlmGate* gate) {
        const auto& d = gate->drain;
        return std::tie(gate->branch, d.swept, d.nominal.low, d.nominal.high, d.nominalEnd.low, d.nominalEnd.high,
                        d.start.low, d.start.high, d.end.low, d.end.high);
    });
    for (size_t i = 0; i < gates.size();) {
        size_t end = i + 1;
        while (end < gates.size() && gates[end]->branch == gates[i]->branch) ++end;
        labelBranch(std::span(gates).subspan(i, end - i));
        i = end;
    }
}

Analysis tlm(std::span<const TlmInput> inputs, std::span<const Override> windows, double leakageFactor) {
    Analysis a;
    LengthGroups groups;
    for (const auto& in : inputs) collect(in, groups, leakageFactor, a);
    // Exact setpoints are keys. Reconcile only isolated, one-to-one readback clusters;
    // two levels from the same scan are evidence against a common gate condition.
    for (auto it = groups.lower_bound({true, -INFINITY}); it != groups.end();) {
        auto end = std::next(it);
        while (end != groups.end() && end->first.second - std::prev(end)->first.second <= gateNoiseSpan) ++end;
        if (end != std::next(it) && std::prev(end)->first.second - it->first.second <= gateNoiseSpan) {
            std::set<const Sweep*> scans;
            Vector<double> readings;
            bool unique = true;
            for (auto k = it; k != end; ++k)
                for (const auto& d : k->second) {
                    if (!d.gateScan || !scans.insert(d.gateScan).second) unique = false;
                    readings.push_back(k->first.second);
                }
            if (unique && !readings.empty()) {
                Vector<DeviceResistance> aligned;
                for (auto k = it; k != end; ++k) aligned.insert(aligned.end(), k->second.begin(), k->second.end());
                groups.erase(it, end);
                groups[{true, quantile(std::move(readings), .5)}] = std::move(aligned);
            }
        }
        it = end;
    }
    if (groups.empty()) a.metrics.push_back(metric("RcW", "TLM", noMetric, "No usable length series."));
    Vector<Sheet> sheets;
    for (auto& [gate, devices] : groups) {
        Text label = gate.first ? gateLabel(gate.second) : "Ohmic";
        const auto* w = window(windows, label, "TLM");
        const auto index = a.tlmGates.size();
        auto& scope = a.tlmGates.emplace_back(TlmGate{label, {}, "Unknown VDS"});
        auto& drain = scope.drain;
        if (!devices.empty()) {
            drain = devices.front().drain;
            if (!std::ranges::all_of(devices,
                                     [&](const DeviceResistance& d) { return mergeDrain(drain, d.drain); })) {
                drain = {};
                scope.condition = "Mixed VDS";
                Text reason =
                    label +
                    ": Mixed TLM drain conditions; separate fixed VDS setpoints, polarities, or I-V sweeps.";
                a.diagnostics.push_back(reason);
                auto rejected = metric("Rsh", label, noMetric, reason);
                rejected.tlmGate = index;
                failedReview(rejected, w);
                if (w && !w->validBounds()) rejected.reason = reason + " " + rejected.reason;
                a.metrics.push_back(std::move(rejected));
                if (gate.first) sheets.push_back({gate.second, noMetric, noMetric, noMetric, drain, index});
                continue;
            }
            scope.condition = drainLabel(drain);
        }
        struct Average {
            double value = 0;
            size_t count = 0;
        };
        std::map<double, Average> byLength;
        double width = noMetric, ci = noMetric;
        bool first = true;
        for (auto& d : devices) {
            auto& rw = byLength[d.length];
            rw.value += (d.resistance * d.width * 1e-4 - rw.value) / ++rw.count;
            if (w && (d.length < w->xMin || d.length > w->xMax)) continue;
            if (first) {
                width = d.width;
                ci = d.ci;
                first = false;
            }
            if (d.width != width) width = noMetric;
            if (d.ci != ci) ci = noMetric;
        }
        Curve curve{"RtotW", label, {}};
        curve.points.reserve(byLength.size());
        for (auto& [length, rw] : byLength) curve.points.push_back({length, rw.value});
        // The length map is ordered, so a review selects one continuous slice.
        std::span<const Point> selected = curve.points;
        if (w) {
            if (!w->validBounds()) selected = {};
            while (!selected.empty() && selected.front().x < w->xMin) selected = selected.subspan(1);
            while (!selected.empty() && selected.back().x > w->xMax)
                selected = selected.first(selected.size() - 1);
        }
        // With fewer than three distinct lengths a line has no residual check.
        // Rtot·W is in Ω·cm but L is in µm, so convert the slope by 10⁴ for Ω/square.
        Metric sheet = metric("Rsh", label, noMetric, "TLM needs at least three distinct channel lengths.");
        sheet.tlmGate = index;
        if (selected.size() >= 3) {
            auto fit = regress(selected);
            if (positive(fit.slope) && fit.r2 >= .98) {
                sheet.value = fit.slope * 1e4;
                setFit(sheet, fit, selected, w);
            } else
                sheet.reason = "Rejected TLM slope or R2 below 0.98.";
        }
        a.curves.push_back(std::move(curve));
        if (!std::isfinite(sheet.value)) failedReview(sheet, w);
        a.metrics.push_back(sheet);
        // The intercept represents two contacts. A negative extrapolation rules out
        // contact quantities even when the sheet slope passes its own screen.
        const bool negative = sheet.intercept < 0;
        const char* widthError = negative ? "Negative contact intercept." : "Common contact width required.";
        double rcw = negative ? noMetric : sheet.intercept / 2, rc = rcw / (width * 1e-4);
        addDerived(a, sheet, "RcW", rcw, "Negative contact intercept.");
        addDerived(a, sheet, "2Rc", 2 * rc, widthError);
        addDerived(a, sheet, "Rc", rc, widthError);
        addDerived(a, sheet, "LT", rcw / sheet.value * 1e4, "Negative contact intercept.");
        if (gate.first) sheets.push_back({gate.second, sheet.value, rcw, ci, drain, index});
    }
    Curve contacts{"RcW", "TLM", {}};
    Curve mobility{"mu0", "TLM", {}};
    for (size_t i = 0; i < sheets.size(); ++i) {
        const auto& here = sheets[i];
        const auto& left = sheets[i == 0 ? 0 : i - 1];
        const auto& right = sheets[(std::min)(i + 1, sheets.size() - 1)];
        double mu = noMetric;
        auto drain = here.drain;
        const bool comparable = positive(here.rsh) && positive(left.rsh) && positive(right.rsh) &&
                                mergeDrain(drain, left.drain) && mergeDrain(drain, right.drain);
        auto& scope = a.tlmGates[here.scope];
        if (comparable && positive(here.ci) && left.ci == here.ci && right.ci == here.ci &&
            right.gate > left.gate) {
            mu = std::abs((1 / right.rsh - 1 / left.rsh) / (right.gate - left.gate)) / (here.ci * 1e-9);
        }
        if (std::isfinite(mu)) {
            // A population reporting mobility must also cover both derivative endpoints.
            // Keep the original sheets unchanged for the next gate's derivative.
            scope.drain = drain;
            scope.condition = drainLabel(drain);
        }
        a.metrics.push_back(metric("mu0", scope.branch, mu,
                                   std::isfinite(mu) ? ""
                                                     : "Adjacent gated sheet-conductance fits at a common drain "
                                                       "condition and shared positive Ci are required."));
        a.metrics.back().tlmGate = here.scope;
        auto adjacent = scope.drain;
        const bool connected = i && mergeDrain(adjacent, a.tlmGates[left.scope].drain);
        auto append = [&](Curve& curve, double value) {
            if (!connected && !curve.points.empty() && std::isfinite(curve.points.back().y) &&
                std::isfinite(value))
                curve.points.push_back({here.gate, noMetric}); // A plot break, not a rejected measurement.
            curve.points.push_back({here.gate, value});
        };
        append(contacts, here.rcw);
        append(mobility, mu);
    }
    if (!contacts.points.empty()) a.curves.push_back(std::move(contacts));
    if (!mobility.points.empty()) a.curves.push_back(std::move(mobility));
    return a;
}
} // namespace px
