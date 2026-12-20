#include "test.h"
#include "../src/physics/analysis.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace {
using namespace px;
bool near(double a, double b, double rel = 1e-8) {
    return std::abs(a - b) <= rel * (std::max)(std::abs(b), 1e-12);
}
const Metric& result(const Analysis& a, std::string_view key, std::string_view branch = {}) {
    for (const auto& m : a.metrics)
        if (m.key == key && (branch.empty() || branch == m.branch)) return m;
    testFailure(("Missing synthetic metric " + px::Text(key)).c_str());
}
bool has(const Analysis& a, std::string_view key) {
    for (const auto& m : a.metrics)
        if (m.key == key && std::isfinite(m.value)) return true;
    return false;
}
Geometry geom() {
    Geometry g;
    g.widthUm = 100;
    g.lengthUm = 10;
    g.ci = 10;
    return g;
}

// Square-law on state, exponential off state, and signed p-channel drain current.
Sweep saturation(bool both) {
    Sweep s;
    s.meta["VDS"] = "-20";
    s.columns = {{Role::VG, "VG", {}}, {Role::ID, "ID", {}}, {Role::IG, "IG", {}}};
    auto row = [&](double v, double shift) {
        double t = -v - shift;
        double current = t < 1 ? 1e-7 * std::pow(10., t - 1) : 1e-7 * t * t;
        s.columns[0].values.push_back(v);
        s.columns[1].values.push_back(-current);
        s.columns[2].values.push_back(1e-12);
    };
    for (int i = -12; i <= 20; ++i) row(-.5 * i, 0);
    if (both)
        for (int i = 20; i >= -12; --i) row(-.5 * i, .5);
    return s;
}

void transferTests() {
    auto s = saturation(true);
    auto a = transfer(s, geom());
    auto checkPreview = [](const Sweep& sweep, const Override& draft) {
        const auto live = previewTransfer(sweep, geom(), transfer(sweep, geom()), draft);
        const auto& preview = result(live, draft.metric, draft.branch);
        auto committed = transfer(sweep, geom(), {&draft, 1});
        const auto& fit = result(committed, draft.metric, draft.branch);
        for (const auto& m : live.metrics) {
            const auto& saved = result(committed, m.key, m.branch);
            CHECK(m.value == saved.value || (!std::isfinite(m.value) && !std::isfinite(saved.value)));
        }
        CHECK(fit.manual && preview.manual && preview.n == fit.n && preview.status == fit.status &&
              preview.reason == fit.reason && preview.xMin == fit.xMin && preview.xMax == fit.xMax);
        if (fit.status == "Err")
            CHECK(!std::isfinite(preview.value));
        else
            CHECK(preview.value == fit.value && preview.r2 == fit.r2 && preview.intercept == fit.intercept);
    };
    checkPreview(s, {"VT", "Backward", -9, -4});
    checkPreview(s, {"SS", "Forward", 0, 2.5});
    checkPreview(s, {"VT", "Forward", 0, .01});
    const auto& vt = result(a, "VT", "Forward");
    CHECK(std::abs(vt.value) < 1e-9 && near(vt.r2, 1));
    CHECK(near(result(a, "K", "Forward").value, 1e-7));
    CHECK(near(result(a, "mu_sat", "Forward").value, 2));
    CHECK(near(result(a, "r_sat", "Forward").value, 100 * std::pow((10 - std::sqrt(.1)) / 10, 2)));
    auto noisyDrain = s;
    auto& vd = noisyDrain.columns.emplace_back(Column{Role::VD, "VD", {}});
    vd.values = Vector<double>(s.columns[0].values.size(), -20);
    vd.values.front() = -20.015;
    vd.values.back() = -19.985;
    CHECK(fixedDrain(noisyDrain) == -20 && has(transfer(noisyDrain, geom()), "mu_sat"));
    vd.values.back() = -19.97;
    CHECK(!has(transfer(noisyDrain, geom()), "VT"));
    vd.values.back() = missing;
    CHECK(!std::isfinite(fixedDrain(noisyDrain)));
    CHECK(!has(a, "mu_lin"));
    CHECK(near(result(a, "SS", "Forward").value, 1000));
    CHECK(result(a, "SS", "Forward").xMax <= 3.5);
    CHECK(near(result(a, "DeltaVT").value, -.5, 1e-5));
    CHECK(result(a, "direction", "Forward").value == -1 && result(a, "direction", "Backward").value == 1);
    auto masked = s;
    std::fill(masked.columns[2].values.begin(), masked.columns[2].values.end(), 1.);
    CHECK(!has(transfer(masked, geom()), "SS"));
    // The leakage gate first clears well inside the on state; that is not turn-on.
    std::ranges::fill(masked.columns[2].values, 1e-6);
    const auto maskedAnalysis = transfer(masked, geom());
    CHECK(!has(maskedAnalysis, "Von") &&
          result(maskedAnalysis, "Von").reason == "Turn-on is masked by gate leakage.");
    CHECK(!has(transfer(s, geom(), {}, 1e15), "SS"));
    s.columns.pop_back();
    CHECK(has(transfer(s, geom()), "SS"));
    const Override review{"SS", "Forward", 0, 2.5};
    a = transfer(s, geom(), {&review, 1});
    auto reviewed = result(a, "SS", "Forward");
    CHECK(reviewed.manual && reviewed.status == "Manual" && reviewed.reason.empty() && reviewed.n == 6);
    // Automatic selection avoids the kink; a reviewed interval uses all its samples.
    auto kink = saturation(false);
    for (size_t i = 0; i < kink.columns[0].values.size(); ++i) {
        double t = -kink.columns[0].values[i];
        if (t > 7) kink.columns[1].values[i] = -1e-7 * std::pow(7 + 2 * (t - 7), 2);
    }
    const Override kinkWindow{"VT", "Forward", -10, -4};
    checkPreview(kink, kinkWindow);
    auto automatic = result(transfer(kink, geom()), "VT");
    CHECK(automatic.status == "Auto" && (automatic.xMin >= -7 || automatic.xMax <= -7));
    auto kinkFit = transfer(kink, geom(), {&kinkWindow, 1});
    auto vtKink = result(kinkFit, "VT");
    CHECK(vtKink.manual && vtKink.status == "Warn" && vtKink.n == 13);
    CHECK(vtKink.reason.find("kink") != Text::npos);
    CHECK(near(vtKink.value, -7 + (7 + 10.5 / 13) / 1.5, 2e-9));
    CHECK(near(result(kinkFit, "mu_sat").value, 2 * 1.5 * 1.5, 2e-9));
    CHECK(result(kinkFit, "mu_sat").reason == vtKink.reason);
    // A small drain bias can still saturate the measured overdrive.
    Sweep smallBias;
    smallBias.meta["VDS"] = "0.8";
    smallBias.columns = {{Role::VG, "VG", {}}, {Role::ID, "ID", {}}};
    for (int i = -25; i <= 75; i += 5) {
        double v = i / 100.;
        smallBias.columns[0].values.push_back(v);
        smallBias.columns[1].values.push_back(v > 0 ? 1e-7 * v * v : 1e-12);
    }
    CHECK(has(transfer(smallBias, geom()), "mu_sat"));
    checkPreview(smallBias, {"VT", "Forward", .25, .75});
    {
        const Override smallWindow{"VT", "Forward", .25, .75};
        auto reviewedSmall = transfer(smallBias, geom(), {&smallWindow, 1});
        auto& mobility = result(reviewedSmall, "mu_sat");
        CHECK(near(mobility.value, 2) && mobility.manual && mobility.status == "Manual" &&
              mobility.reason.empty());
        CHECK(!has(reviewedSmall, "mu_lin"));
    }
    Sweep lin;
    lin.meta["VDS"] = "0.1";
    lin.columns = {{Role::VG, "VG", {}}, {Role::ID, "ID", {}}};
    for (int i = 0; i <= 40; ++i) {
        const double v = .25 * i;
        lin.columns[0].values.push_back(v);
        lin.columns[1].values.push_back(v >= 2.25 ? 2e-6 * (v - 2.05) : 1e-10);
    }
    a = transfer(lin, geom());
    CHECK(near(result(a, "VT").value, 2));
    CHECK(near(result(a, "gm_max").value, 2e-6));
    CHECK(near(result(a, "mu_lin").value, 200));
    CHECK(!has(a, "mu_sat"));
    CHECK(!has(a, "Von") && result(a, "Von").reason == "No subthreshold turn-on before VTH.");
    CHECK(near(result(a, "r_lin").value, 100 * (2e-6 * 7.95 - 1e-10) / (10 * 2e-6)));
    auto forced = geom();
    forced.regime = Regime::lin;
    auto highBias = lin;
    highBias.meta["VDS"] = "20";
    const auto high = transfer(highBias, forced);
    CHECK(has(high, "mu_lin") && !has(high, "mu_sat") &&
          result(high, "r_lin").reason == "[outside linear regime]");
    highBias.meta.clear();
    CHECK(!has(transfer(highBias, forced), "mu_lin"));
    forced.regime = Regime::sat;
    auto lowBias = saturation(false);
    lowBias.meta["VDS"] = "0.1";
    const auto low = transfer(lowBias, forced);
    CHECK(has(low, "mu_sat") && !has(low, "mu_lin") && result(low, "r_sat").reason == "[overdrive > |VDS|]");
    // An invalid zero sample is not a license to interpolate across a missing row.
    lowBias.columns[1].values[12] = missing;
    CHECK(lowBias.columns[0].values[12] == 0 && !has(transfer(lowBias, forced), "r_sat"));
    for (double& v : lowBias.columns[0].values) v -= 7;
    const auto noZero = transfer(lowBias, forced);
    CHECK(has(noZero, "VT") && !has(noZero, "r_sat") &&
          result(noZero, "r_sat").reason.find("span VGS") != Text::npos);
    for (auto invalidBias : {"0", "unknown"}) {
        s.meta["VDS"] = invalidBias;
        a = transfer(s, geom());
        CHECK(!has(a, "VT") && has(a, "SS"));
        noisyDrain.columns.back().values.back() = -20;
        noisyDrain.meta["VDS"] = invalidBias;
        CHECK(!has(transfer(noisyDrain, geom()), "VT"));
    }
    s.meta.clear();
    a = transfer(s, geom());
    CHECK(std::abs(result(a, "VT").value) < 1e-9 && near(result(a, "mu_sat").value, 2, 2e-9));
    CHECK(has(a, "SS") && has(a, "DeltaVT") && has(a, "Von"));
    s.meta["VDS"] = "2";
    a = transfer(s, geom());
    CHECK(result(a, "mu_sat").status == "Warn" && result(a, "VT").reason.find("quasi-saturation") != Text::npos);
    auto manualSS = transfer(masked, geom(), {&review, 1});
    CHECK(result(manualSS, "SS").reason.find("leakage-limited") != Text::npos &&
          near(result(manualSS, "SS").value, 1000));
    lin.columns[1].values[0] = missing;
    CHECK(!transfer(lin, geom()).diagnostics.empty());
}

void transferWindowTests() {
    // The first maximum wins equal-width fits. A repeated endpoint ties
    // with a shorter window, which must retain priority over the longer fit.
    for (int distinct : {60, 90}) {
        Sweep s;
        s.meta["VDS"] = "200";
        s.columns = {{Role::VG, "VG", {0}}, {Role::ID, "ID", {1e-12}}};
        for (int i = 1; i <= 90; ++i) {
            const double v = 100 + std::min(i, distinct);
            s.columns[0].values.push_back(v);
            s.columns[1].values.push_back(v * v);
        }
        const auto fit = result(transfer(s, geom()), "VT");
        CHECK(fit.xMin == 101 && fit.xMax == 100 + std::min(distinct, 80));
        CHECK(fit.n == size_t(std::min(distinct, 80)) && fit.r2 == 1 && fit.value == 0);
    }
    struct Channel {
        double start, stop, vt, vd, step;
    };
    for (auto [start, stop, vt, vd, step] :
         {Channel{-4, 14, 2.5, 15, .2}, Channel{-12, 8, -4.5, 10, .2}, Channel{6, -14, -2, -20, .2},
          Channel{8, -12, 3.5, -15, .2}, Channel{.2, -1.5, -.5, -1, .02}, Channel{4, -10, -1, -15, .01}}) {
        Sweep s;
        s.meta["VDS"] = number(vd);
        s.columns = {{Role::VG, "VG", {}}, {Role::ID, "ID", {}}};
        const double sign = vd > 0 ? 1. : -1.;
        const double knee = step == .02 ? .1 : 1., swing = step == .02 ? .075 : 1.;
        for (int i = 0; i <= std::lround(std::abs(stop - start) / step); ++i) {
            const double x = start + sign * i * step, drive = sign * (x - vt);
            s.columns[0].values.push_back(x);
            s.columns[1].values.push_back(
                sign * std::max(1e-14, 1e-7 * (drive < knee ? knee * knee * std::pow(10., (drive - knee) / swing)
                                                            : drive * drive)));
        }
        auto a = transfer(s, geom());
        CHECK(near(result(a, "VT").value, vt, 2e-9) && near(result(a, "mu_sat").value, 2., 2e-9));
        CHECK(near(result(a, "SS").value, 1000 * swing, 2e-9));
    }
    Sweep coarse;
    coarse.meta["VDS"] = "0.1";
    coarse.columns = {{Role::VG, "VG", {0, 1, 2, 3}}, {Role::ID, "ID", {1e-10, 2e-6, 2.7e-6, 4e-6}}};
    auto a = transfer(coarse, geom());
    CHECK(result(a, "VT").status == "Warn" && result(a, "VT").n == 3);
    CHECK(result(a, "gm_max").reason == "Moderate on-state linearity (R2 < 0.98).");
    coarse.columns = {
        {Role::VG, "VG", {0, .1, .2, .3, .4}}, {Role::ID, "ID", {}}, {Role::IG, "IG", Vector<double>(5, 1e-14)}};
    for (double logId : {-10., -9.9, -9.71, -9.66, -7.}) coarse.columns[1].values.push_back(std::pow(10., logId));
    a = transfer(coarse, geom());
    CHECK(!has(a, "VT") && result(a, "SS").status == "Warn" && result(a, "SS").n == 4);
}

void transferPolarityTests() {
    for (double bias : {.1, 20.})
        for (double vt : {-2., 0., 2.5})
            for (bool reversed : {false, true}) {
                Sweep n;
                n.meta["VDS"] = number(bias);
                n.columns = {
                    {Role::VG, "VG", {}}, {Role::ID, "ID", {}}, {Role::IG, "IG", {}}, {Role::VD, "VD", {}}};
                auto addRow = [&](int i, double shift) {
                    const double drive = .25 * i - shift;
                    const double amps = drive < 1  ? 1e-7 * std::pow(10., drive - 1)
                                        : bias > 1 ? 1e-7 * drive * drive
                                                   : 1e-7 * (drive - bias / 2);
                    n.columns[0].values.push_back(vt + .25 * i);
                    n.columns[1].values.push_back(amps);
                    n.columns[2].values.push_back(1e-12);
                    n.columns[3].values.push_back(bias);
                };
                for (int i = -20; i <= 40; ++i) addRow(i, 0);
                for (int i = 40; i >= -20; --i) addRow(i, .5);
                if (reversed)
                    for (auto& column : n.columns) std::ranges::reverse(column.values);
                auto p = n;
                p.meta["VDS"] = number(-bias);
                for (size_t c : {0u, 1u, 3u})
                    for (double& v : p.columns[c].values) v = -v;
                const auto a = transfer(n, geom()), b = transfer(p, geom());
                for (auto branch : {"Forward", "Backward"}) {
                    for (auto key : {"VT", "Von"}) {
                        const double v = result(a, key, branch).value;
                        CHECK(std::isfinite(v) && result(b, key, branch).value == -v);
                    }
                    for (auto key : {bias > 1 ? "mu_sat" : "mu_lin", "SS", "Ion/Ioff"}) {
                        const double v = result(a, key, branch).value;
                        CHECK(v > 0 && near(result(b, key, branch).value, v, 1e-12));
                    }
                }
                CHECK(!has(a, bias > 1 ? "mu_lin" : "mu_sat") && !has(b, bias > 1 ? "mu_lin" : "mu_sat"));
                const double delta = result(a, "DeltaVT").value;
                CHECK(near(std::abs(delta), .5, 1e-12) && result(b, "DeltaVT").value == -delta);
            }
}

void transferCounterexamples() {
    const double inf = std::numeric_limits<double>::infinity();
    const auto source = saturation(false);
    for (double sign : {-1., 1.}) {
        Sweep s;
        s.meta["VDS"] = number(sign * 20);
        s.columns = {{Role::VG, "VG", {0}}, {Role::ID, "ID", {sign * 1e-300}}};
        for (size_t n : {1u, 16u}) {
            for (size_t i = 1; i < n; ++i) {
                s.columns[0].values.push_back(sign * i);
                s.columns[1].values.push_back(sign * 1e-300);
            }
            const auto flat = transfer(s, geom());
            CHECK(!has(flat, "VT") && !has(flat, "SS") && result(flat, "Ion/Ioff").value == 1);
        }
        s.columns[1].values.back() = sign;
        CHECK(result(transfer(s, geom()), "Ion/Ioff").value == 1. / 1e-300);
        s.columns[1].values.back() = sign * 1e300;
        for (bool reverse : {false, true}) {
            if (reverse)
                for (auto& c : s.columns) std::ranges::reverse(c.values);
            const auto extreme = transfer(s, geom());
            CHECK(result(extreme, "Ion").value == 1e300 && result(extreme, "Ioff").value == 1e-300);
            const auto& ratio = result(extreme, "Ion/Ioff");
            CHECK(std::isnan(ratio.value) && ratio.status == "Err" && ratio.reason.find("range") != Text::npos);
        }
    }
    for (double shift : {0., .000000000001, .125, .499999}) {
        const Override bounds{"VT", "Forward", -8 - shift, -4 + shift};
        const auto a = transfer(source, geom(), {&bounds, 1});
        for (auto key : {"VT", "mu_sat"}) {
            const auto& fit = result(a, key);
            CHECK(fit.manual && fit.status == "Manual" && fit.reason.empty() && fit.n == 9);
            CHECK(fit.xMin == bounds.xMin && fit.xMax == bounds.xMax);
        }
    }
    for (auto [lo, hi] : {std::pair{-8., -7.9}, {-8., -8.}, {-7., -8.}, {-inf, -4.}}) {
        const Override bounds{"VT", "Forward", lo, hi};
        const auto fit = result(transfer(source, geom(), {&bounds, 1}), "VT");
        CHECK(fit.manual && fit.status == "Err" && !fit.reason.empty() && !std::isfinite(fit.value));
        CHECK(fit.xMin == lo && fit.xMax == hi);
    }
    const Override logWindow{"SS", "Forward", 0, 2.5};
    for (bool all : {false, true}) {
        auto s = source;
        for (size_t i = 0; i < s.columns[0].values.size(); ++i)
            if (all || i % 3 == 0) s.columns[2].values[i] = std::abs(s.columns[1].values[i]) / 2;
        const auto automatic = result(transfer(s, geom()), "SS");
        CHECK(automatic.status == "Err" && automatic.reason.find("leakage") != Text::npos);
        const auto reviewed = result(transfer(s, geom(), {&logWindow, 1}), "SS");
        CHECK(reviewed.manual && reviewed.status == "Warn" && reviewed.reason == "[leakage-limited]");
        CHECK(reviewed.n == 6 && near(reviewed.value, 1000, 1e-12));
    }
    for (double bad : {missing, inf, -inf, 0.}) {
        auto s = source;
        s.columns[1].values[10] = bad; // 1 V is interior to the reviewed log interval.
        const auto a = transfer(s, geom(), {&logWindow, 1});
        CHECK(result(a, "SS").status == "Err");
        CHECK(a.diagnostics.empty() == (bad == 0));
        for (const auto& curve : a.curves)
            if (curve.key == "S") CHECK(std::isnan(curve.points.at(10).y));
        const auto automatic = result(transfer(s, geom()), "SS");
        CHECK(automatic.status == "Err" || automatic.xMax < 1 || automatic.xMin > 1);
    }
    for (double bad : {missing, inf, -inf}) {
        auto s = source;
        s.columns[0].values[20] = bad;
        const auto a = transfer(s, geom());
        CHECK(a.diagnostics.back() == "1 invalid transfer row(s).");
        for (const auto& curve : a.curves)
            if (curve.key == "gm" || curve.key == "mu" || curve.key == "S")
                for (size_t i : {19u, 20u, 21u}) CHECK(std::isnan(curve.points.at(i).y));
    }
    for (auto [lo, hi] : {std::pair{2., 1.}, {1., 1.}, {30., 40.}, {.9, 1.1}, {-inf, 2.}}) {
        auto w = logWindow;
        w.xMin = lo;
        w.xMax = hi;
        const auto ss = result(transfer(source, geom(), {&w, 1}), "SS");
        CHECK(ss.status == "Err" && !ss.reason.empty());
    }
    for (int distinct : {2, 3, 4})
        for (int repeats : {1, 3, 6}) {
            Sweep s;
            s.columns = {{Role::VG, "VG", {}}, {Role::ID, "ID", {}}, {Role::IG, "IG", {}}};
            for (int i = 0; i < distinct; ++i)
                for (int j = 0; j < repeats; ++j) {
                    s.columns[0].values.push_back(.5 * i);
                    s.columns[1].values.push_back(std::pow(10., -11 + .5 * i));
                    s.columns[2].values.push_back(1e-13);
                }
            s.columns[0].values.push_back(3);
            s.columns[1].values.push_back(1e-6);
            s.columns[2].values.push_back(1e-13);
            const auto autoSS = result(transfer(s, geom()), "SS");
            const auto manualSS = result(transfer(s, geom(), {&logWindow, 1}), "SS");
            if ((autoSS.status == "Err") != (distinct < 4))
                std::fprintf(stderr, "SS with %d voltages, %d repeats: %g (%s)\n", distinct, repeats, autoSS.value,
                             autoSS.reason.c_str());
            CHECK((autoSS.status == "Err") == (distinct < 4));
            CHECK((manualSS.status == "Err") == (distinct < 3));
            if (distinct >= 3)
                CHECK(manualSS.manual && manualSS.status == "Manual" && near(manualSS.value, 1000, 1e-12));
            if (distinct >= 4) CHECK(near(autoSS.value, 1000, 1e-12));
        }
    for (double bias : {0., -0., .1, 20.})
        for (size_t repeats : {1u, 3u, 6u}) {
            Sweep s;
            s.meta["VDS"] = number(bias);
            s.columns = {{Role::VG, "VG", {}}, {Role::ID, "ID", {}}};
            for (double vg : {2., 3.})
                for (size_t i = 0; i < repeats; ++i) {
                    s.columns[0].values.push_back(vg);
                    s.columns[1].values.push_back(vg == 2. ? 1e-7 : 3e-7);
                }
            const Override vtWindow{"VT", "Forward", 1.5, 3.5};
            const Override ssWindow{"SS", "Forward", 1.5, 3.5};
            const auto a = transfer(s, geom());
            const auto reviewed = transfer(s, geom(), {&vtWindow, 1});
            CHECK(!has(a, "VT") && !has(a, "mu_lin") && !has(a, "mu_sat") && !has(a, "SS"));
            CHECK(result(reviewed, "VT").status == "Err");
            CHECK(result(transfer(s, geom(), {&ssWindow, 1}), "SS").status == "Err");
            if (bias == 0) CHECK(result(a, "VT").reason.find("nonzero drain bias") != Text::npos);
            for (const auto& curve : a.curves)
                if (curve.key == "gm" && repeats >= 3) CHECK(std::isnan(curve.points[1].y));
        }
    for (bool repeatedTurn : {false, true}) {
        auto s = saturation(true);
        if (!repeatedTurn)
            for (auto& c : s.columns) c.values.erase(c.values.begin() + 33);
        const auto a = transfer(s, geom());
        CHECK(result(a, "direction", "Forward").value == -1 && result(a, "direction", "Backward").value == 1);
        CHECK(a.curves[0].points.size() == 33 && a.curves[6].points.size() == 33);
        CHECK(a.curves[0].points.back().x == a.curves[6].points.front().x);
        CHECK((a.curves[0].points.back().y != a.curves[6].points.front().y) == repeatedTurn);
    }
    // A short out-of-order run is split at its reversals in acquisition order.
    Sweep unsorted;
    unsorted.meta["VDS"] = "20";
    unsorted.columns = {{Role::VG, "VG", {0, 2, 1, 3}}, {Role::ID, "ID", {0, 4, 1, 9}}};
    const auto a = transfer(unsorted, geom());
    CHECK(!has(a, "VT") && !has(a, "SS"));
    CHECK(result(a, "direction", "Forward").value == 1);
    CHECK(result(a, "direction", "Backward").value == -1);
    CHECK(result(a, "direction", "Forward 2").value == 1);
    CHECK(a.curves[0].points.back().x == 2 && a.curves[5].points.back().x == 1 &&
          a.curves[10].points.back().x == 3);
}

void calculatorTests() {
    auto g = geom();
    g.ciSource = "Stack";
    CHECK(std::isnan(resolvedCi(g)));
    g.layers = {{3.9, 100}};
    CHECK(near(resolvedCi(g), 34.53133246992));
    for (int n = 2; n <= 4; ++n) {
        g.layers.push_back({20, 20});
        CHECK(near(resolvedCi(g), 885.41878128 / (100 / 3.9 + n - 1)));
    }
    g.layers.emplace_back().label = "Draft";
    CHECK(!g.layers.back().blank());
    CHECK(near(resolvedCi(g), 885.41878128 / (100 / 3.9 + 3)));
    g.layers.back().thicknessNm = 20;
    CHECK(std::isnan(resolvedCi(g)));
    g.layers.back().epsilonR = -1;
    CHECK(std::isnan(resolvedCi(g)));
    g.ciSource = "Manual";
    CHECK(resolvedCi(g) == g.ci);
}

void outputTests() {
    Sweep s;
    s.columns = {{Role::VG, "VG", {}}, {Role::VD, "VD", {}}, {Role::ID, "ID", {}}};
    for (int gate = 1; gate <= 2; ++gate)
        for (int i = 0; i <= 20; ++i) {
            const double d = .05 * i;
            const double jitter = (i % 3 == 1 ? .0002 : i % 3 == 2 ? -.0002 : 0.);
            s.columns[0].values.push_back(-gate + jitter);
            s.columns[1].values.push_back(-d);
            s.columns[2].values.push_back(-gate * (d <= .25 ? d * 1e-3 : 2e-4 + 2e-5 * d));
        }
    Override rev{"gds", "VGS=-1 V", -1, -.75};
    const auto a = output(s, {&rev, 1});
    CHECK(a.curves.size() == 2 && a.curves[0].points.size() == 21);
    const auto& high = result(a, "gds", "VGS=-1 V");
    CHECK(high.manual && high.status == "Manual" && high.reason.empty() && high.xMin == -1);
    CHECK(near(high.value, 2e-5) && near(result(a, "ro", "VGS=-1 V").value, 5e4));
    CHECK(near(result(a, "Ron", "VGS=-2 V").value, 500));
    CHECK(near(result(a, "VA", "VGS=-1 V").value, 10));
    CHECK(near(result(a, "lambda", "VGS=-1 V").value, .1));
    for (double delta : {.0005, .001, .0019, .0021, .01})
        for (bool reverse : {false, true}) {
            Sweep levels;
            levels.columns = {{Role::VG, "VG", {}}, {Role::VD, "VD", {}}, {Role::ID, "ID", {}}};
            // Repeat a complete ramp at each programmed gate, then swap their order.
            for (int k = 0; k < 4; ++k)
                for (int i = 0; i <= 20; ++i) {
                    const bool second = (k % 2 != 0) != reverse;
                    const double d = i * .005;
                    levels.columns[0].values.push_back(second ? delta : 0);
                    levels.columns[1].values.push_back(-d);
                    levels.columns[2].values.push_back(-d * (second ? 2e-4 : 1e-4));
                }
            Override review{"g_ohmic", "VGS=" + number(delta) + " V", -.03, 0};
            auto fit = output(levels, {&review, 1});
            CHECK(fit.curves.size() == 2 && fit.curves[0].points.size() == 42);
            const auto& zero = result(fit, "g_ohmic", "VGS=0 V");
            const auto& other = result(fit, "g_ohmic", review.branch);
            CHECK(zero.status == "Auto" && near(zero.value, 1e-4));
            CHECK(other.manual && other.status == "Manual" && near(other.value, 2e-4));
        }
    auto declaredGate = s;
    declaredGate.columns.erase(declaredGate.columns.begin());
    declaredGate.meta["VGS"] = "0.0001";
    rev.branch = "VGS=0.0001 V";
    const auto mixed = result(output(declaredGate, {&rev, 1}), "gds", rev.branch);
    CHECK(mixed.manual && mixed.status == "Warn" && mixed.reason.find("Weak high-bias") != Text::npos);
    for (size_t i = 0; i < s.columns[1].values.size(); ++i)
        if (s.columns[1].values[i] < -.5) s.columns[2].values[i] = -2e-4;
    const auto flat = output(s);
    CHECK(result(flat, "gds").value == 0 && result(flat, "lambda").value == 0 && !has(flat, "ro"));
    for (size_t i = 0; i < s.columns[1].values.size(); ++i)
        if (s.columns[1].values[i] < -.5) s.columns[2].values[i] -= 1e-5 * s.columns[1].values[i];
    const auto ndc = output(s);
    CHECK(near(result(ndc, "gds").value, -1e-5) && near(result(ndc, "ro").value, 1e5));
}

void tlmTests() {
    // Revisiting a gate must resume its own drain sweep in acquisition order.
    {
        Sweep s[3];
        TlmInput inputs[]{{&s[0], geom(), "a"}, {&s[1], geom(), "b"}, {&s[2], geom(), "c"}};
        for (size_t i = 0; i < 3; ++i) {
            const double length = 10. * (1u << i);
            inputs[i].geometry.lengthUm = length;
            const double r = 1000 + length * 1000;
            s[i].columns = {{Role::VG, "VG", {1, 1, 2, 2, 1, 2}},
                            {Role::VD, "VD", {.05, .10, .05, .10, .15, .15}},
                            {Role::ID, "ID", {.05 / r, .10 / r, .025 / r, .05 / r, .15 / r, .075 / r}}};
        }
        const auto a = tlm(inputs);
        CHECK(a.tlmGates.size() == 2);
        CHECK(near(result(a, "Rsh", "VGS=1 V").value, 1e5));
        CHECK(near(result(a, "Rsh", "VGS=2 V").value, 2e5));
    }
    auto scope = [](double lo, double hi, double nominal, bool swept = false) {
        TlmDrain d{{lo, lo}, {hi, hi}, {}, swept};
        if (std::isfinite(nominal)) d.nominal.include(nominal);
        return TlmGate{"Ohmic", d, {}};
    };
    for (bool reverse : {false, true}) {
        auto a = scope(.05, .05, .05), b = scope(.0504, .0504, .05), c = scope(.0508, .0508, .05);
        auto closeHold = scope(.05, .05, .05001), negative = scope(-.05, -.05, -.05);
        auto sweep = scope(.05, .15, missing, true), shifted = scope(.0502, .1504, missing, true);
        auto narrower = scope(.05, .14, missing, true);
        auto ambiguous = scope(.05, .05, missing), unique = scope(-.05, -.05, missing);
        TlmGate unknown{"Ohmic", {}, "Unknown VDS"};
        auto other = scope(.0501, .0501, .05);
        other.branch = "VGS=2 V";
        Vector<TlmGate*> gates{&other, &a,       &b,        &c,       &closeHold, &negative,
                               &sweep, &shifted, &narrower, &unknown, &ambiguous, &unique};
        if (reverse) std::ranges::reverse(gates);
        labelTlmPopulations(gates);
        CHECK(other.condition != a.condition);
        CHECK(a.condition == b.condition && a.condition != c.condition && b.condition != closeHold.condition);
        CHECK(negative.condition == "VDS=-0.05 V" && sweep.condition == shifted.condition);
        CHECK(sweep.condition.starts_with("Sweep VDS=") && sweep.condition != narrower.condition);
        CHECK(ambiguous.condition == "Read VDS=0.05 V" && unique.condition == negative.condition);
        CHECK(unknown.condition == "Unknown VDS" && unknown.condition != a.condition);
    }
    // Identical readbacks don't erase distinct programmed stops, or attribute
    // an undeclared sweep compatible with both to whichever sorts first.
    {
        auto a = scope(.150, .151, .150, true), b = a, observed = scope(.150, .151, missing, true);
        a.drain.nominalEnd.include(.151);
        b.drain.nominalEnd.include(.1511);
        Vector<TlmGate*> gates{&a, &b, &observed};
        labelTlmPopulations(gates);
        CHECK(a.condition != b.condition && observed.condition != a.condition &&
              observed.condition != b.condition);
    }
    for (double sign : {-1., 1.})
        for (bool reverse : {false, true}) {
            const auto g = geom();
            auto scan = [&](double length, double vd, bool measured, bool swept) {
                Sweep s;
                s.meta["L_um"] = number(length);
                s.meta["VGS"] = "1";
                if (!measured && !swept) s.meta["VDS"] = number(sign * vd);
                const double r = 1000 + length * 1000;
                if (swept) {
                    s.columns = {{Role::VD, "VD", {sign * .05, sign * .10, sign * .15}},
                                 {Role::ID, "ID", {.05 / r, .10 / r, .15 / r}}};
                } else {
                    s.columns = {{Role::ID, "ID", {vd / r}}};
                    if (measured) s.columns.push_back({Role::VD, "VD", {sign * vd}});
                }
                return s;
            };
            // Same estimator alone is insufficient: compare the actual low-bias interval.
            {
                Sweep s[]{scan(10, .05, true, true), scan(20, .05, true, true), scan(40, .05, true, true)};
                TlmInput inputs[]{{&s[0], g, "a"}, {&s[1], g, "b"}, {&s[2], g, "c"}};
                for (size_t i = 0; i < 3; ++i) inputs[i].geometry.lengthUm = 10. * (1u << i);
                if (reverse) std::ranges::reverse(inputs);
                CHECK(near(result(tlm(inputs), "Rsh", "VGS=1 V").value, 1e5));
                for (auto& col : s[1].columns)
                    for (auto& v : col.values) v /= 2;
                CHECK(result(tlm(inputs), "Rsh", "VGS=1 V").reason.find("Mixed TLM") != Text::npos);
                s[1].columns.front().values.front() *= -1;
                const auto contaminated = tlm(inputs);
                CHECK(!has(contaminated, "Rsh") &&
                      std::ranges::any_of(contaminated.diagnostics, [](const Text& diag) {
                          return diag.find("Mixed drain polarities") != Text::npos;
                      }));
            }
            // Two nearby readbacks at a held gate, without a declared protocol,
            // are neither proof of a sweep nor evidence of a fixed drain.
            {
                auto s = scan(10, .15, true, false);
                s.columns.back().values.push_back(sign * .1505);
                s.columns.front().values.push_back(.1505 / 11000);
                TlmInput input{&s, g, "ambiguous"};
                const auto a = tlm({&input, 1});
                CHECK(a.tlmGates.size() == 1 && a.tlmGates.front().condition == "Unknown VDS");
                CHECK(!has(a, "Rsh") && std::ranges::any_of(a.diagnostics, [](const Text& d) {
                    return d.find("Ambiguous TLM drain motion") != Text::npos;
                }));
            }
            for (int mixed : {0, 1, 2, 3, 4, 5, 6}) {
                const bool measured = mixed == 4 || mixed == 5;
                Sweep s[]{scan(10, .05, measured, false), scan(20, measured ? .0501 : .05, measured, false),
                          scan(40,
                               mixed == 1   ? .15
                               : mixed == 3 ? .0501
                               : mixed == 4 ? .0502
                               : mixed == 5 ? .0508
                                            : .05,
                               measured, mixed == 6)};
                if (mixed == 2) s[2].meta["VDS"] = number(-sign * .05);
                TlmInput items[]{{&s[0], g, "a"}, {&s[1], g, "b"}, {&s[2], g, "c"}};
                for (size_t i = 0; i < 3; ++i) items[i].geometry.lengthUm = 10. * (1u << i);
                if (reverse) std::ranges::reverse(items);
                const auto a = tlm(items);
                const auto& rsh = result(a, "Rsh", "VGS=1 V");
                if (mixed == 0 || mixed == 4) {
                    CHECK(near(rsh.value, 1e5) && rsh.status == "Auto");
                } else {
                    CHECK(rsh.status == "Err" && !std::isfinite(rsh.value) && !has(a, "RcW"));
                    CHECK(rsh.reason.find("Mixed TLM drain conditions") != Text::npos);
                    CHECK(!std::ranges::any_of(a.curves, [](const Curve& c) { return c.key == "RtotW"; }));
                }
            }
        }
    px::Vector<Sweep> sweeps(3);
    px::Vector<TlmInput> items;
    auto g = geom();
    g.lengthUm = missing;
    const px::Vector<px::Text> names{"L10.csv", "cohort/20/read.csv", "cohort/L40/read.csv"};
    for (size_t i = 0; i < 3; ++i) {
        const double length = 10. * (1u << i);
        auto& s = sweeps[i];
        s.meta["VDS"] = "-0.1";
        s.columns = {{Role::VG, "VG", {}}, {Role::ID, "ID", {}}, {Role::IS, "IS", {}}};
        for (int gate = 1; gate <= 3; ++gate) {
            const double rsh = 1e5 / gate;
            const double resistance = 2000 + length / 100 * rsh;
            const double jitter = i == 1 ? .0002 : i == 2 ? -.0002 : 0.;
            s.columns[0].values.push_back(gate + jitter);
            s.columns[1].values.push_back(-.15 / resistance);
            s.columns[2].values.push_back(.1 / resistance);
        }
        items.push_back({&s, g, names[i]});
    }
    auto a = tlm(items);
    CHECK(near(result(a, "Rc", "VGS=1 V").value, 1000));
    CHECK(near(result(a, "2Rc", "VGS=2 V").value, 2000));
    CHECK(near(result(a, "Rsh", "VGS=2 V").value, 50000));
    CHECK(near(result(a, "RcW", "VGS=2 V").value, 10));
    CHECK(near(result(a, "LT", "VGS=2 V").value, 2));
    CHECK(near(result(a, "mu0", "VGS=2 V").value, 1000));
    {
        auto series = sweeps;
        auto scans = items;
        for (size_t i = 0; i < series.size(); ++i) {
            auto& s = series[i];
            s.meta.erase("VDS");
            s.columns[0].values = {1, 2, 3};
            s.columns.push_back({Role::VD, "VD", {-.1, -.1, -.15}});
            scans[i].sweep = &s;
        }
        const auto fits = tlm(scans);
        CHECK(near(result(fits, "mu0", "VGS=1 V").value, 1000));
        CHECK(!std::isfinite(result(fits, "mu0", "VGS=2 V").value));
        CHECK(!std::isfinite(result(fits, "mu0", "VGS=3 V").value));
        CHECK(std::isfinite(result(fits, "Rsh", "VGS=3 V").value));
        CHECK(fits.tlmGates[0].condition == "Read VDS=-0.1 V" && fits.tlmGates[2].condition == "Read VDS=-0.15 V");
        const auto contact = std::ranges::find(fits.curves, "RcW", &Curve::key);
        CHECK(contact != fits.curves.end() && contact->points.size() == 4);
        CHECK(contact->points[0].x == 1 && contact->points[1].x == 2);
        CHECK(!std::isfinite(contact->points[2].y) && contact->points[3].x == 3);
        CHECK(near(contact->points[3].y, result(fits, "RcW", "VGS=3 V").value));
        auto extra = series.front();
        extra.columns.back().values[0] = -.15;
        scans.push_back({&extra, g, "L80.csv"});
        const Override window{"TLM", "VGS=1 V", 10, 40};
        const auto mixed = tlm(scans, {&window, 1});
        CHECK(mixed.tlmGates[0].condition == "Mixed VDS" && mixed.tlmGates[1].condition == "Read VDS=-0.1 V");
        auto rejected = result(mixed, "Rsh", "VGS=1 V");
        CHECK(rejected.status == "Err" && rejected.reason.find("Mixed TLM") != Text::npos);
    }
    // A rejected gate breaks the contact trace; neither adjacent segment is interpolated away.
    for (int gaps : {0, 1, 2}) {
        auto series = sweeps;
        auto scans = items;
        for (size_t i = 0; i < series.size(); ++i) {
            auto& s = series[i];
            s.meta.erase("VDS");
            s.columns = {{Role::VG, "VG", {}}, {Role::VD, "VD", {}}, {Role::ID, "ID", {}}};
            for (int gate = 1; gate <= 6; ++gate) {
                double vd = i == 1 && gate >= 3 && gate < 3 + gaps ? .15 : .05;
                double length = 10. * (1u << i);
                s.columns[0].values.push_back(gate);
                s.columns[1].values.push_back(vd);
                s.columns[2].values.push_back(vd / (1000. + 100. * length / gate));
            }
            scans[i].sweep = &s;
        }
        const auto fits = tlm(scans);
        const auto contact = std::ranges::find(fits.curves, "RcW", &Curve::key);
        CHECK(contact != fits.curves.end() && contact->points.size() == 6);
        for (int gate = 1; gate <= 6; ++gate) {
            const auto p = contact->points[gate - 1];
            const auto& sheet = result(fits, "Rsh", "VGS=" + number(gate) + " V");
            CHECK(p.x == gate);
            if (gate >= 3 && gate < 3 + gaps)
                CHECK(!std::isfinite(p.y) && sheet.status == "Err");
            else
                CHECK(near(p.y, 5.) && near(sheet.value, 1e4 / gate));
        }
    }
    CHECK(a.diagnostics.size() == 3 && a.diagnostics[1] == "cohort/20/read.csv: L inferred from path");
    std::ranges::reverse(items);
    CHECK(near(result(tlm(items), "Rc", "VGS=1 V").value, 1000));
    std::ranges::reverse(items);
    for (double step : {.0005, .001, .0019, .01}) {
        // A fixed-drain scan, with just one reading per gate on each device:
        // being close is not evidence for pooling distinct gates of the same scan.
        auto series = sweeps;
        auto scans = items;
        for (size_t i = 0; i < series.size(); ++i) {
            series[i].columns[0].values = {0, step, 2 * step};
            scans[i].sweep = &series[i];
        }
        auto fits = tlm(scans);
        CHECK(near(result(fits, "Rsh", "VGS=0 V").value, 1e5));
        CHECK(near(result(fits, "Rsh", "VGS=" + number(step) + " V").value, 5e4));
    }
    CHECK(!has(tlm(std::span<const TlmInput>(items).first(2)), "Rsh"));
    for (auto& s : sweeps) {
        auto leakage = s.columns.back();
        leakage.role = Role::IG;
        for (auto& value : leakage.values) value /= 4;
        s.columns.push_back(std::move(leakage));
    }
    CHECK(has(tlm(items), "Rsh") && !has(tlm(items, {}, 5), "Rsh"));
    for (auto& s : sweeps) s.columns.pop_back();
    for (auto& s : sweeps) {
        s.columns.erase(s.columns.begin());
        for (auto& c : s.columns) c.values.resize(1);
    }
    CHECK(near(result(tlm(items), "Rc", "Ohmic").value, 1000));
    for (auto& s : sweeps) s.meta["VGS"] = Sweep::conflictingBias;
    CHECK(!has(tlm(items), "Rsh")); // A contradictory gate is not an ungated length series.
    for (auto& s : sweeps) {
        s.meta.erase("VGS");
        for (auto& c : s.columns) {
            const double fixed = c.values[0];
            c.values = {fixed * 1.998, fixed * 2.002};
        }
        s.meta["VDS"] = "-0.2";
        s.columns.push_back({Role::VD, "VD", {-.1998, -.2002}});
    }
    CHECK(near(result(tlm(items), "Rc", "Ohmic").value, 1000));
    for (auto& s : sweeps) {
        s.columns.pop_back();
        s.meta["VDS"] = "-0.1";
        for (auto& c : s.columns) c.values.resize(1);
    }
    for (size_t i = 0; i < sweeps.size(); ++i) {
        const double resistance = 10000. * (1u << i) - .1;
        sweeps[i].columns[0].values[0] = -.1 / resistance;
        sweeps[i].columns[1].values[0] = .1 / resistance;
    }
    const auto negative = tlm(items);
    CHECK(near(result(negative, "Rsh").value, 1e5));
    for (auto key : {"RcW", "2Rc", "Rc", "LT"})
        CHECK(!has(negative, key) && result(negative, key).reason == "Negative contact intercept.");
    const Override review{"TLM", "Ohmic", 10, 40};
    const auto reviewed = tlm(items, {&review, 1});
    CHECK(result(reviewed, "Rsh").manual && result(reviewed, "Rsh").status == "Manual" &&
          result(reviewed, "Rsh").reason.empty());
    CHECK(result(reviewed, "2Rc").status == "Err" &&
          result(reviewed, "2Rc").reason == "Negative contact intercept.");
    for (auto [lo, hi] : {std::pair{40., 10.}, {20., 20.}, {50., 60.}, {9., 11.}}) {
        auto w = review;
        w.xMin = lo;
        w.xMax = hi;
        const auto rejected = result(tlm(items, {&w, 1}), "Rsh");
        CHECK(rejected.status == "Err" && !rejected.reason.empty());
    }
    for (size_t i = 0; i < sweeps.size(); ++i) {
        const double resistance = 50000. - 10000. * (1u << i);
        sweeps[i].columns[0].values[0] = -.1 / resistance;
        sweeps[i].columns[1].values[0] = .1 / resistance;
    }
    const auto downhill = result(tlm(items, {&review, 1}), "Rsh");
    CHECK(downhill.status == "Err" && downhill.reason.find("TLM slope") != Text::npos);
    sweeps[0].columns[0].values[0] = missing;
    CHECK(!has(tlm(items), "Rsh"));
}

void statisticsTests() {
    const double v[] = {1, 3, missing};
    auto s = summarize("Ion", v);
    CHECK(s.n == 2 && s.rejected == 1 && near(s.mean, 2) && near(s.sd, std::sqrt(2.0)));
    CHECK(near(s.cov, 50 * std::sqrt(2.0)) && !std::isfinite(s.gsd));
    s = summarize("Ioff", v);
    CHECK(near(s.gsd, std::exp(std::log(3.) / std::sqrt(2.))) && !std::isfinite(s.cov));
    const double zero[] = {0, 2};
    s = summarize("Ioff", zero);
    CHECK(s.n == 2 && s.mean == 1 && !std::isfinite(s.gsd));
    s = summarize("DeltaVT", v);
    CHECK(s.n == 2 && !std::isfinite(s.cov) && !std::isfinite(s.gsd));
    s = summarize("SS", std::span<const double>(v, 1));
    CHECK(s.n == 1 && !std::isfinite(s.sd) && !std::isfinite(s.cov));
}
} // namespace

void test_physics() {
    transferTests();
    transferWindowTests();
    transferPolarityTests();
    transferCounterexamples();
    calculatorTests();
    outputTests();
    tlmTests();
    statisticsTests();
}
