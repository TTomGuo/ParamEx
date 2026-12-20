#include "detail.h"

namespace px {
using namespace detail;

namespace {
using Run = std::span<const Point>;
double voltageSpan(Run p) {
    return std::abs(p.back().x - p.front().x);
}

// Physically eligible points must form one contiguous measured interval.
// A failed row or a leakage crossing splits the candidate rather than bridging it.
Vector<Run> intervals(Run points, const Override* w = nullptr) {
    auto finite = [](Point p) { return std::isfinite(p.x) && std::isfinite(p.y); };
    if (w) {
        if (!w->validBounds()) return {};
        auto inside = [w](Point p) { return p.x >= w->xMin && p.x <= w->xMax; };
        while (!points.empty() && !inside(points.front())) points = points.subspan(1);
        while (!points.empty() && !inside(points.back())) points = points.first(points.size() - 1);
        if (points.empty() || !std::ranges::all_of(points, finite)) return {};
        return {points};
    }
    Vector<Run> runs;
    while (!points.empty()) {
        const auto first = std::ranges::find_if(points, finite);
        if (first == points.end()) break;
        const auto end = std::find_if_not(first, points.end(), finite);
        runs.emplace_back(first, end);
        points = Run(end, points.end());
    }
    return runs;
}

Metric threshold(std::span<const Point> amps, const Text& branch, bool linear, double bias, int polarity,
                 double on, const Override* w, const char* outsideWarning, bool drainRecorded) {
    Metric vt = metric("VT", branch, noMetric, "No consistent on-state window in the measured bias regime.");
    if ((linear || drainRecorded) && !positive(bias)) {
        vt.reason = "A finite, fixed, nonzero drain bias is required.";
        failedReview(vt, w);
        return vt;
    }
    Vector<Point> eligible(amps.begin(), amps.end());
    for (auto& p : eligible)
        p.y = positive(p.y) && (w || p.y >= .1 * on) ? (linear ? p.y : std::sqrt(p.y)) : noMetric;
    struct Candidate {
        std::span<const Point> points;
        double span, r2;
    };
    Vector<Candidate> candidates;
    // Keep candidates from the highest passing rung across all contiguous runs.
    double bestRung = .90, minSpan = 0, maxSpan = 0;
    bool sawKink = false, sawSmooth = false;
    const auto thresholdVoltage = [&](const Fit& f) {
        return -f.intercept / f.slope - (linear ? polarity * bias / 2 : 0);
    };
    auto consider = [&](std::span<const Point> pts, const Fit& f, double halfDifference) {
        if (nthDistinctVoltage(pts, 3) == pts.size()) return;
        if (!(f.slope * polarity > 0)) return;
        const double limit = thresholdVoltage(f);
        const double a = polarity * (pts.front().x - limit), b = polarity * (pts.back().x - limit);
        // Both endpoints must satisfy the regime. Linear uses the smallest overdrive
        // for its quarter-overdrive limit, saturation the largest for pinch-off.
        const bool outside =
            positive(bias) && (linear ? bias > .25 * std::min(a, b) : bias < std::max(a, b) * (1 - 1e-8));
        if (!w && (!positive(a) || !positive(b) || (outside && !outsideWarning))) return;
        // A high R² can hide a kink in √|ID|. Compare half-window slopes to 10%
        // of the full slope. Manual review keeps the fit with a warning.
        const bool kink = !linear && pts.size() >= 4 &&
                          (!std::isfinite(halfDifference) || std::abs(halfDifference) > .10 * std::abs(f.slope));
        if (w) {
            if (!std::isfinite(limit)) return;
            vt.value = limit;
            setFit(vt, f, pts, w);
            if (kink) warnFit(vt, "[kink: half-window slopes differ >10%]");
            if (f.r2 < .98) warnFit(vt, "[R2 < 0.98]");
            if (outside) warnFit(vt, linear ? "[outside linear regime]" : "[overdrive > |VDS|]");
            if (!positive(a) || !positive(b)) warnFit(vt, "[nonpositive overdrive]");
            return;
        }
        if (kink) {
            sawKink = true;
            return;
        }
        sawSmooth = true;
        if (!(f.r2 >= bestRung)) return;
        for (double rung : {.99, .98, .97, .95}) {
            if (rung <= bestRung) break;
            if (f.r2 >= rung) {
                bestRung = rung;
                candidates.clear();
                break;
            }
        }
        const double span = voltageSpan(pts);
        minSpan = candidates.empty() ? span : std::min(minSpan, span);
        maxSpan = candidates.empty() ? span : std::max(maxSpan, span);
        // The score increases with both span and R². Keep the full range above
        // for normalization, but omit dominated neighbors. At equal span a
        // rounded score tie must still favor the earlier candidate.
        if (!candidates.empty() && candidates.back().span >= span && candidates.back().r2 >= f.r2) return;
        while (!candidates.empty() && span > candidates.back().span && f.r2 >= candidates.back().r2)
            candidates.pop_back();
        candidates.push_back({pts, span, f.r2});
    };
    for (Run run : intervals(eligible, w)) {
        if (w) {
            const size_t half = run.size() / 2;
            const double difference = linear ? 0 : regress(run.first(half)).slope - regress(run.last(half)).slope;
            consider(run, regress(run), difference);
            break;
        }
        const size_t minPts =
            run.size() < 12 ? (linear ? 3 : 4) : std::clamp<size_t>(run.size() / 5, linear ? 5 : 6, 15);
        const size_t limit = std::min<size_t>(run.size(), 80);
        if (run.size() < minPts) continue;
        // Candidate order breaks score ties. Extend each starting point in that
        // order and share the same half-window slope across both kink checks.
        struct Window {
            RegressionPrefix full, half;
            double slope;
        };
        Vector<Window> windows(run.size());
        for (size_t n = minPts; n <= limit; ++n) {
            const size_t half = n / 2;
            if (!linear && (n == minPts || n % 2 == 0))
                for (size_t i = 0; i + half <= run.size(); ++i)
                    windows[i].slope = windows[i].half.extendSlope(run.subspan(i, half));
            for (size_t i = 0; i + n <= run.size(); ++i) {
                const auto pts = run.subspan(i, n);
                const double difference = linear ? 0 : windows[i].slope - windows[i + n - half].slope;
                consider(pts, windows[i].full.extend(pts), difference);
            }
        }
    }
    if (!candidates.empty()) {
        const auto* best = &candidates.front();
        double bestScore = 0;
        for (auto& c : candidates) {
            const double score = c.r2 + .003 * ((c.span - minSpan) / std::max(maxSpan - minSpan, 1e-12));
            if (score > bestScore || (score == bestScore && c.span > best->span)) {
                best = &c;
                bestScore = score;
            }
        }
        const auto f = regress(best->points);
        vt.value = thresholdVoltage(f);
        setFit(vt, f, best->points, nullptr);
        if (outsideWarning)
            warnFit(vt, outsideWarning);
        else if (bestRung < .98)
            warnFit(vt, "Moderate on-state linearity (R2 < 0.98).");
    }
    if (sawKink && !sawSmooth) vt.reason = "Kink in sqrt(|Id|): half-window slopes differ by over 10%.";
    if (!std::isfinite(vt.value)) failedReview(vt, w);
    return vt;
}

constexpr char leakageLimitedReason[] = "Insufficient leakage-qualified subthreshold points.";

Metric subthreshold(std::span<const Point> amps, std::span<const Point> leakage, size_t off, double on, double vt,
                    int polarity, double factor, const Text& branch, const Override* w) {
    Metric ss = metric("SS", branch, noMetric,
                       "No eligible subthreshold window clears the leakage, span and linearity gates.");
    Vector<Point> eligible(amps.begin(), amps.end());
    for (auto& p : eligible) p.y = std::isfinite(p.x) && positive(p.y) ? std::log10(p.y) : noMetric;
    auto clearsFloor = [&](size_t i) {
        // A recorded gate channel supplies a pointwise leakage floor. Only an absent
        // channel permits the off-current proxy, so a missing gate sample breaks the run.
        return positive(factor) && amps[i].y >= factor * (leakage.empty() ? amps[off].y : leakage[i].y);
    };
    if (w) {
        for (Run pts : intervals(eligible, w)) {
            if (nthDistinctVoltage(pts, 3) == pts.size() || voltageSpan(pts) <= 1e-9) continue;
            const auto fit = regress(pts);
            if (!(fit.slope * polarity > 0)) continue;
            ss.value = 1000 / std::abs(fit.slope);
            setFit(ss, fit, pts, w);
            const size_t first = pts.data() - eligible.data();
            for (size_t i = first; !leakage.empty() && i < first + pts.size(); ++i)
                if (!clearsFloor(i)) {
                    warnFit(ss, "[leakage-limited]");
                    break;
                }
            if (fit.r2 < .98) warnFit(ss, "[R2 < 0.98]");
        }
        if (!std::isfinite(ss.value)) failedReview(ss, w);
        return ss;
    }
    double floor = -std::numeric_limits<double>::infinity();
    if (leakage.empty() && amps.size() >= 16) {
        Vector<double> logs;
        for (auto p : eligible)
            if (std::isfinite(p.y)) logs.push_back(p.y);
        if (!logs.empty()) {
            std::ranges::sort(logs);
            const size_t n = std::max<size_t>(1, logs.size() / 4);
            floor = .5 + std::min((logs[(n - 1) / 2] + logs[n / 2]) / 2, std::log10(.05 * on));
        }
    }
    bool leakageLimited = false, enoughQualified = false;
    for (bool anchorVt : {std::isfinite(vt), false}) {
        Vector<Point> masked(eligible);
        size_t kept = 0, beforeLeakage = 0;
        for (size_t i = 0; i < masked.size(); ++i) {
            auto& p = masked[i];
            const bool candidate = std::isfinite(p.y) && polarity * (p.x - amps[off].x) >= 0 && p.y >= floor &&
                                   (anchorVt ? polarity * (vt - p.x) >= 0 : amps[i].y <= .1 * on);
            if (candidate) ++beforeLeakage;
            if (candidate && clearsFloor(i))
                ++kept;
            else
                p.y = noMetric;
        }
        if (kept < 4) {
            leakageLimited |= !leakage.empty() && beforeLeakage >= 4;
            if (!anchorVt) break;
            continue;
        }
        enoughQualified = true;
        double bestSpan = 0;
        const auto runs = intervals(masked);
        for (auto [decades, r2] : {std::pair{1., .99}, {.5, .98}, {.3, .90}}) {
            auto consider = [&](Run pts, double span, RegressionPrefix& prefix) {
                if (voltageSpan(pts) <= 1e-9) return;
                const auto fit = prefix.extend(pts);
                if (!(fit.slope * polarity > 0 && fit.r2 >= r2)) return;
                const double slope = std::abs(fit.slope), best = std::abs(ss.slope);
                if (std::abs(slope - best) <= 1e-6 * std::max(slope, best)) {
                    if (fit.r2 < ss.r2 || (fit.r2 == ss.r2 && span <= bestSpan)) return;
                } else if (slope < best)
                    return;
                bestSpan = span;
                ss.value = 1000 / slope;
                setFit(ss, fit, pts, nullptr);
            };
            for (Run run : runs) {
                // No subwindow can cover more decades than the entire run.
                // Reject a flat leakage plateau before the per-start scans.
                const auto [lowPoint, highPoint] = std::ranges::minmax_element(run, {}, &Point::y);
                if (highPoint->y - lowPoint->y < decades) continue;
                for (size_t i = 0; i + 3 < run.size(); ++i) {
                    const size_t firstEnd = i + nthDistinctVoltage(run.subspan(i), 4);
                    if (firstEnd == run.size()) break;
                    size_t limit = run.size();
                    double low = run[i].y, high = low;
                    RegressionPrefix prefix;
                    for (size_t k = i + 1; k < limit; ++k) {
                        low = std::min(low, run[k].y);
                        high = std::max(high, run[k].y);
                        if (k < firstEnd || high - low < decades) continue;
                        // Explore through two points beyond the first qualifying
                        // endpoint, with at least eight samples when available.
                        if (std::abs(run[k].y - run[i].y) >= decades)
                            limit = std::min(limit, std::max(i + 8, k + 3));
                        consider(run.subspan(i, k + 1 - i), high - low, prefix);
                    }
                }
            }
            if (std::isfinite(ss.value)) {
                if (r2 < .98) {
                    ss.status = "Warn";
                    ss.reason = "Moderate subthreshold fit (R2 < 0.98).";
                }
                return ss;
            }
        }
        if (!anchorVt) break;
    }
    if (leakageLimited && !enoughQualified) ss.reason = leakageLimitedReason;
    return ss;
}

double currentAtZero(std::span<const Point> amps) {
    for (size_t i = 0; i < amps.size(); ++i) {
        const auto b = amps[i];
        if (b.x == 0 && std::isfinite(b.y)) return b.y;
        if (i == 0) continue;
        const auto a = amps[i - 1];
        if (((a.x < 0 && b.x > 0) || (a.x > 0 && b.x < 0)) && std::isfinite(a.x) && std::isfinite(b.x) &&
            std::isfinite(a.y) && std::isfinite(b.y))
            return std::lerp(a.y, b.y, -a.x / (b.x - a.x));
    }
    return noMetric;
}

struct TurnOn {
    Vector<Point> logId; // Off to on, acquisition samples in their original adjacency.
    double gateAt(double level) const {
        for (size_t i = 1; i < logId.size(); ++i) {
            const auto a = logId[i - 1], b = logId[i];
            if (a.y <= level && level <= b.y && b.y > a.y)
                return a.x + (b.x - a.x) * ((level - a.y) / (b.y - a.y));
        }
        return noMetric;
    }
};

struct CurrentRange {
    double minI = noMetric, maxI = noMetric;
    size_t off = 0, on = 0;
};
CurrentRange currentRange(std::span<const Point> amps) {
    CurrentRange range;
    for (size_t i = 0; i < amps.size(); ++i) {
        auto [x, y] = amps[i];
        if (!std::isfinite(x) || !std::isfinite(y)) continue;
        if (!std::isfinite(range.maxI) || y > range.maxI) {
            range.maxI = y;
            range.on = i;
        }
        if (positive(y) && (!std::isfinite(range.minI) || y < range.minI)) {
            range.minI = y;
            range.off = i;
        }
    }
    return range;
}

double channelGain(const Geometry& g) {
    double gain = resolvedCi(g) * 1e-9 * g.widthUm / g.lengthUm;
    if (!positive(g.widthUm) || !positive(g.lengthUm) || !positive(gain)) gain = noMetric;
    return gain;
}
void addMobility(Analysis& a, const Metric& vt, bool linear, double gain, double bias) {
    const double value = linear ? std::abs(vt.slope) / (gain * bias) : 2 * vt.slope * vt.slope / gain;
    addDerived(a, vt, linear ? "mu_lin" : "mu_sat", value, "Positive W, L and Ci required.");
}
TurnOn branchMetrics(Analysis& a, Vector<Point> amps, Vector<Point> leakage, Text label, const Geometry& g,
                     double bias, bool drainRecorded, std::span<const Override> windows, double factor) {
    TurnOn turn;
    Vector<Point> root(amps);
    for (auto& p : root) p.y = std::sqrt(p.y);
    const auto [minI, maxI, off, on] = currentRange(amps);
    a.metrics.push_back(metric("Ion", label, positive(maxI) ? maxI : noMetric,
                               positive(maxI) ? "" : "No positive drain current."));
    a.metrics.push_back(metric("Ioff", label, minI, positive(minI) ? "" : "No positive drain current."));
    auto onOff = metric("Ion/Ioff", label, maxI / minI, positive(minI) ? "" : "No positive off current.");
    if (std::isinf(onOff.value)) {
        onOff.value = noMetric;
        onOff.reason = "On/off current ratio exceeds numeric range.";
    }
    a.metrics.push_back(std::move(onOff));
    const int polarity = amps[on].x > amps[off].x ? 1 : -1;
    const bool automatic = g.regime == Regime::auto_;
    // The 1 V split chooses which model to try first. Automatic selection can
    // switch when only the other model passes the overdrive tests.
    bool linear = automatic ? bias <= 1 : g.regime == Regime::lin;
    auto fitRegime = [&](bool lin, const Override* w, const char* outsideWarning = nullptr) {
        return threshold(amps, label, lin, bias, polarity, maxI, w, outsideWarning, drainRecorded);
    };
    const auto* review = window(windows, label, "VT");
    Metric vt;
    if (!automatic && review) {
        vt = fitRegime(linear, review);
    } else {
        vt = fitRegime(linear, nullptr);
        if (automatic && !std::isfinite(vt.value) && positive(bias)) {
            auto other = fitRegime(!linear, nullptr);
            if (std::isfinite(other.value)) {
                linear = !linear;
                vt = std::move(other);
            }
        }
        if (!std::isfinite(vt.value)) {
            if (!automatic && positive(bias))
                vt = fitRegime(linear, nullptr, linear ? "[outside linear regime]" : "[overdrive > |VDS|]");
            else if (bias > 1.)
                vt = fitRegime(false, nullptr, "Overdrive exceeds |VDS|; quasi-saturation fit.");
        }
        // The shared VT handle reviews the same physical model as the automatic fit.
        if (review) vt = fitRegime(linear, review);
    }
    a.metrics.push_back(vt);
    const double gain = channelGain(g);
    const double id0 = currentAtZero(amps), vMax = std::abs(amps[on].x), fitSlope = std::abs(vt.slope);
    // Choi reliability compares the zero-to-on secant with the fitted slope.
    // Saturation mobility scales with the square of the √|ID| slope, so square
    // that ratio as well. A sweep missing zero cannot supply the reference current.
    double reliability = noMetric;
    if (std::isfinite(vt.value) && positive(fitSlope) && positive(vMax) && std::isfinite(id0) && positive(maxI) &&
        maxI >= id0) {
        const double rise = linear ? maxI - id0 : std::sqrt(maxI) - std::sqrt(id0);
        const double ratio = (rise / vMax) / fitSlope;
        reliability = 100 * (linear ? ratio : ratio * ratio);
    }
    addDerived(a, vt, linear ? "r_lin" : "r_sat", reliability,
               std::isfinite(id0) ? "Invalid on-state point or fitted slope."
                                  : "Sweep must span VGS = 0 V for reliability factor.");
    if (linear)
        addDerived(a, vt, "gm_max", std::abs(vt.slope), "Invalid transconductance.");
    else
        addDerived(a, vt, "K", vt.slope * vt.slope, "Invalid saturation fit.");
    addMobility(a, vt, linear, gain, bias);
    const auto& ss = a.metrics.emplace_back(
        subthreshold(amps, leakage, off, maxI, vt.value, polarity, factor, label, window(windows, label, "SS")));
    double von = noMetric;
    turn.logId.reserve(amps.size());
    for (size_t i = off;; on > off ? ++i : --i) {
        auto p = amps[i];
        const bool valid = std::isfinite(p.x) && positive(p.y);
        if (valid && !std::isfinite(von) && positive(minI) && positive(factor) && p.y >= factor * minI &&
            (leakage.empty() || p.y >= factor * leakage[i].y))
            von = p.x;
        turn.logId.push_back({p.x, valid ? std::log10(p.y) : noMetric});
        if (i == on) break;
    }
    const char* reason = "No resolved turn-on crossing.";
    if (!std::isfinite(ss.value) && ss.reason == leakageLimitedReason) {
        von = noMetric;
        reason = "Turn-on is masked by gate leakage.";
    } else if (std::isfinite(vt.value) && polarity * (von - vt.value) > 0) {
        von = noMetric;
        reason = "No subthreshold turn-on before VTH.";
    }
    a.metrics.push_back(metric("Von", label, von, std::isfinite(von) ? "" : reason));
    Curve gm{"gm", label, {}}, mobility{"mu", label, {}}, localSS{"S", label, {}};
    gm.points.reserve(amps.size());
    mobility.points.reserve(amps.size());
    localSS.points.reserve(amps.size());
    for (size_t i = 0; i < amps.size(); ++i) {
        const auto left = amps[i ? i - 1 : i], right = amps[(std::min)(amps.size() - 1, i + 1)];
        const double dx = right.x - left.x;
        const bool valid = std::isfinite(amps[i].x) && std::isfinite(amps[i].y) && std::isfinite(left.y) &&
                           std::isfinite(right.y) && std::isfinite(dx) && dx != 0;
        const double slope = valid ? std::abs((right.y - left.y) / dx) : noMetric;
        gm.points.push_back({amps[i].x, slope});
        const double ds = valid ? (std::sqrt(right.y) - std::sqrt(left.y)) / dx : noMetric;
        const double overdrive = polarity * (amps[i].x - vt.value);
        bool inRegime =
            positive(overdrive) && (linear ? bias <= .25 * overdrive : (!drainRecorded || bias >= overdrive));
        mobility.points.push_back(
            {amps[i].x, valid && inRegime ? (linear ? slope / (gain * bias) : 2 * ds * ds / gain) : noMetric});
        const double logSpan = valid && positive(amps[i].y) && positive(left.y) && positive(right.y)
                                   ? std::log10(right.y) - std::log10(left.y)
                                   : noMetric;
        localSS.points.push_back(
            {amps[i].x, std::isfinite(logSpan) && logSpan != 0 ? std::abs(1000 * dx / logSpan) : noMetric});
    }
    a.curves.push_back({"Id", label, std::move(amps)});
    if (!leakage.empty()) a.curves.push_back({"Ig", label, std::move(leakage)});
    a.curves.push_back({"sqrtId", label, std::move(root)});
    a.curves.push_back(std::move(gm));
    a.curves.push_back(std::move(mobility));
    a.curves.push_back(std::move(localSS));
    return turn;
}
} // namespace

Analysis previewTransfer(const Sweep& sweep, const Geometry& g, const Analysis& analysis, const Override& draft) {
    std::span<const Point> amps, leakage;
    for (const auto& c : analysis.curves)
        if (c.branch == draft.branch) {
            if (c.key == "Id") amps = c.points;
            if (c.key == "Ig") leakage = c.points;
        }
    if (amps.empty()) return {};
    const auto range = currentRange(amps);
    const int polarity = amps[range.on].x > amps[range.off].x ? 1 : -1;
    Analysis result;
    if (draft.metric == "SS") {
        result.metrics.push_back(subthreshold(amps, leakage, range.off, range.maxI, missing, polarity,
                                              defaultLeakageFactor, draft.branch, &draft));
        return result;
    }
    const bool linear = std::ranges::any_of(
        analysis.metrics, [&](const Metric& m) { return m.branch == draft.branch && m.key == "gm_max"; });
    const double bias = std::abs(fixedDrain(sweep));
    const auto vt = threshold(amps, draft.branch, linear, bias, polarity, range.maxI, &draft, nullptr,
                              sweep.get(Role::VD) || sweep.meta.contains("VDS"));
    result.metrics.push_back(vt);
    addMobility(result, vt, linear, channelGain(g), bias);
    return result;
}

Analysis transfer(const Sweep& s, const Geometry& g, std::span<const Override> windows, double leakageFactor) {
    Analysis a;
    a.diagnostics = s.diagnostics;
    const auto *vg = s.get(Role::VG), *id = s.get(Role::ID), *ig = s.get(Role::IG);
    if (!vg || !id || vg->empty() || id->empty()) {
        a.diagnostics.push_back("Transfer requires measured VG and ID.");
        a.metrics.push_back(metric("VT", "Forward", noMetric, a.diagnostics.back()));
        return a;
    }
    const size_t rows = (std::max)(vg->size(), id->size());
    const double bias = std::abs(fixedDrain(s));
    Vector<TurnOn> branches;
    size_t start = 0, invalid = 0;
    int direction = 0;
    auto finish = [&](size_t end) {
        Vector<Point> amps, leakage;
        amps.reserve(end - start);
        if (ig) leakage.reserve(end - start);
        for (size_t i = start; i < end; ++i) {
            const double x = cell(vg, i);
            amps.push_back({x, std::abs(cell(id, i))});
            if (ig) leakage.push_back({x, std::abs(cell(ig, i))});
        }
        Text label = branches.size() % 2 == 0 ? "Forward" : "Backward";
        if (branches.size() >= 2) label += " " + std::to_string(1 + branches.size() / 2);
        a.metrics.push_back(metric("direction", label, static_cast<double>(direction)));
        branches.push_back(branchMetrics(a, std::move(amps), std::move(leakage), std::move(label), g, bias,
                                         s.get(Role::VD) || s.meta.contains("VDS"), windows, leakageFactor));
    };
    size_t previous = 0, plateauStart = 0;
    for (size_t i = 0; i < rows; ++i) {
        const double x = cell(vg, i);
        if (!std::isfinite(x) || !std::isfinite(cell(id, i)) || (ig && !std::isfinite(cell(ig, i)))) ++invalid;
        if (!std::isfinite(x)) continue;
        const double dx = x - cell(vg, previous);
        const int sign = (dx > 0) - (dx < 0);
        if (sign && direction && sign != direction) {
            finish(plateauStart + 1);
            // An instrument may explicitly repeat the endpoint to start its return ramp.
            start = plateauStart == previous ? previous : plateauStart + 1;
        }
        if (sign) {
            direction = sign;
            plateauStart = i;
        }
        previous = i;
    }
    finish(rows);
    invalidRows(a, invalid, "transfer");
    for (size_t i = 1; i < branches.size(); i += 2) {
        auto& f = branches[i - 1];
        auto& r = branches[i];
        const double low = (std::max)(f.logId.front().y, r.logId.front().y);
        const double high = (std::min)(f.logId.back().y, r.logId.back().y);
        Vector<double> delta;
        if (high > low)
            for (int j = 1; j <= 31; ++j) {
                const double level = low + (high - low) * j / 32;
                const double d = r.gateAt(level) - f.gateAt(level);
                if (std::isfinite(d)) delta.push_back(d);
            }
        const bool complete = delta.size() == 31;
        a.metrics.push_back(metric("DeltaVT", i == 1 ? "Pair" : "Pair " + std::to_string(1 + i / 2),
                                   complete ? quantile(std::move(delta), .5) : noMetric,
                                   complete ? "" : "Branches lack continuous common log-current coverage."));
    }
    return a;
}
} // namespace px
