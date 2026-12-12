#include "studio_fixture.h"
#include "platform/files.h"

namespace px::test {
namespace {
void checkTraceColors() {
    using namespace ui;
    constexpr Color expected[][6]{{0x003cff, 0x0023a4, 0x144f47, 0xa51e56, 0x5b59b3, 0x654900},
                                  {0x5288ff, 0x9be5d4, 0xf47da9, 0xf8e7b9, 0xb7b9fa, 0xffffff}};
    Fixture data;
    auto& w = data.work;
    for (bool dark : {false, true}) {
        Studio view;
        view.dark = dark;
        auto& scene = StudioTestAccess::layout(view, w);
        auto traces = [&] {
            scene.build(w);
            Vector<Color> inks;
            for (const auto& item : scene.items)
                if (item.mark == Mark::trace) inks.push_back(item.color);
            return inks;
        };
        for (size_t branch : {0u, 1u}) {
            press(view, w, Act::branch, branch);
            press(view, w, Act::branch, 2);
            const auto inks = traces();
            const auto active = scene.colors[branch ? deep : accent];
            const auto inactive = active | (dark ? 0x58000000u : 0x50000000u);
            CHECK(inks.size() == 5 && inks[branch] == active && inks[1 - branch] == inactive);
            CHECK(inks[0] != inks[1] && std::ranges::count(inks, inactive) == 2);
        }
        press(view, w, Act::ivView, 1);
        const auto output = traces();
        CHECK(std::ranges::equal(output, expected[dark]));
        view.key(w, '2', false);
        for (size_t i = 0; i < output.size(); ++i) {
            for (size_t j = 0; j < i; ++j) CHECK(output[i] != output[j]);
            scene.gate = i;
            view.invalidate();
            const auto tlm = traces();
            CHECK(!tlm.empty() && tlm.front() == output[i]);
        }
    }
}

void checkPlotFocus() {
    using namespace ui;
    Fixture data;
    auto& w = data.work;
    Studio view;
    view.resize(1024, 680);
    auto& scene = StudioTestAccess::layout(view, w);
    const auto before = view.resultsTsv(w);
    const auto first = scene.plots.front().frame;
    CHECK(scene.plots.size() == 2);
    CHECK(std::ranges::any_of(scene.items, [](const Item& i) {
        return i.mark == Mark::pin && i.text.starts_with("V_{TH} ") && i.text.ends_with(" V");
    }));
    CHECK(std::ranges::any_of(scene.items, [](const Item& i) {
        return i.mark == Mark::pin && i.text.starts_with("V_{on} ") && i.text.ends_with(" V");
    }));
    view.key(w, 'Z', false);
    scene.build(w);
    CHECK(scene.plots.size() == 1 && scene.plots.front().frame.w > 2 * first.w && view.handle("VT", false).w);
    view.key(w, 27, false);
    scene.build(w);
    CHECK(scene.plots.size() == 2 && scene.plots.front().frame.w == first.w);
    press(view, w, Act::zoom, 1);
    scene.build(w);
    CHECK(scene.plots.size() == 1 && scene.plots.front().kind == Plot::log && !view.handle("VT", false).w);
    press(view, w, Act::zoom, 1);
    scene.build(w);
    CHECK(scene.plots.size() == 2);
    const float home = view.layout.split.y + 5;
    CHECK(view.overSplit(600, home) && !view.overSplit(600, home + 6));
    view.openGuide();
    CHECK(!view.overSplit(600, home));
    view.cancel();
    view.savePrompt = true;
    CHECK(!view.overSplit(600, home));
    view.savePrompt = false;
    view.down(w, 600, home);
    CHECK(view.move(w, 600, -100));
    scene.build(w);
    CHECK(scene.split == .32f && scene.plots.front().frame.h > 50);
    CHECK(view.move(w, 600, 900));
    view.up(w, 600, 900);
    scene.build(w);
    CHECK(scene.split == .74f && scene.tableCapacity >= 2);
    const float grip = view.layout.split.y + 5;
    view.down(w, 600, grip, true);
    view.up(w, 600, grip);
    scene.build(w);
    CHECK(view.layout.split.y + 5 == home && view.resultsTsv(w) == before && !w.dirty());
    view.key(w, '2', false);
    press(view, w, Act::zoom, 1);
    scene.build(w);
    CHECK(scene.plots.size() == 1 && scene.plots.front().kind == Plot::contact);
    view.key(w, 'Z', false);
    scene.build(w);
    CHECK(scene.plots.size() == 2);
}

void checkPlotGeometry() {
    using namespace ui;
    struct Case {
        Plot kind;
        const char *curve, *other, *metric, *unit, *rightUnit, *xUnit;
    };
    constexpr Case cases[]{
        {Plot::threshold, "sqrtId", "", "VT", "|I_{D}|^{1/2} (µA^{1/2})", "", "V_{GS} (V)"},
        {Plot::linear, "Id", "gm", "VT", "|I_{D}| (µA)", "g_{m} (µS)", "V_{GS} (V)"},
        {Plot::log, "Id", "Ig", "SS", "|I_{D}|, |I_{G}| (A)", "", "V_{GS} (V)"},
        {Plot::output, "Output", "", "gds", "|I_{D}| (µA)", "", "V_{DS} (V)"},
        {Plot::length, "RtotW", "", "Rsh", "R_{tot}·W (Ω·cm)", "", "L (µm)"},
        {Plot::contact, "RcW", "mu0", "", "R_{c}·W (Ω·cm)", "µ_{0} (cm²/V·s)", "V_{GS} (V)"},
        {Plot::input, "TlmGateId", "", "", "|I_{D}| (µA)", "", "V_{GS} (V)"},
        {Plot::input, "TlmDrainId", "", "", "|I_{D}| (µA)", "", "V_{DS} (V)"},
    };
    for (const auto& spec : cases) for (float width : {217.f, 254.f, 366.f, 640.f}) {
        const bool log = spec.kind == Plot::log, secondary = *spec.rightUnit != '\0';
        Result r;
        r.analysis.curves.push_back({spec.curve, "Forward", log ? Vector<Point>{{0, 1e-14}, {4, 1e-10}, {8, 1e-6}}
                                                              : Vector<Point>{{0, -1.5e-4}, {8, -1e-4}}});
        if (*spec.other) r.analysis.curves.push_back({spec.other, "Forward", {{0, 1e-14}, {8, 1e-6}}});
        if (*spec.metric) {
            auto& m = r.analysis.metrics.emplace_back();
            m.key = spec.metric;
            m.branch = "Forward";
            m.xMin = 4;
            m.xMax = 8;
            m.value = 0;
            m.slope = 1;
            m.intercept = 0;
            m.r2 = .99999;
            m.manual = true;
        }
        Studio view;
        const R rect{37.25f, 60.75f, width, 262.5f};
        const auto near = [](double a, double b) { return std::abs(a - b) < .02; };
        // Interior Von coincides with the lower SS handle; also exercise both frame corners and no match.
        for (double von : log ? Vector<double>{0, 4, 8, 2, missing} : Vector<double>{missing}) {
            if (log) {
                r.analysis.metrics.resize(2);
                auto& m = r.analysis.metrics.back();
                m.key = "Von";
                m.branch = "Forward";
                m.value = von;
            }
            Studio::Impl scene(view);
            scene.chart(r, rect, spec.kind, "Forward");
            const auto clip = std::ranges::find(scene.items, Mark::clip, &Item::mark);
            CHECK(clip != scene.items.end());
            const auto frame = clip->r;
            const float bottom = frame.y + frame.h, right = frame.x + frame.w;
            CHECK(near(frame.x, rect.x + 68) && near(right, rect.x + rect.w - (secondary ? 64 : 10)));
            CHECK(near(bottom, rect.y + rect.h - 40));
            auto text = [&](Str value) -> const Item& {
                const auto it = std::ranges::find(scene.items, value, &Item::text);
                CHECK(it != scene.items.end());
                return *it;
            };
            const auto& unit = text(spec.unit);
            CHECK(unit.mark == Mark::verticalText && unit.flags == 0 && unit.r.x == rect.x && unit.r.w == 16);
            CHECK(unit.r.y == frame.y && unit.r.h == frame.h && scene.measure.advance(unit.text, unit.size) <= unit.r.h);
            if (spec.kind == Plot::threshold) {
                const auto& legend = text("|I_{D}|^{1/2}");
                CHECK(legend.mark == Mark::text && legend.r.y < frame.y);
                CHECK(scene.measure.advance(legend.text, legend.size) <= legend.r.w);
            }
            if (secondary) {
                const auto& unit2 = text(spec.rightUnit);
                CHECK(unit2.mark == Mark::verticalText && unit2.flags == 2 && unit2.r.x == right + 48 && unit2.r.w == 16);
                CHECK(unit2.r.y == frame.y && unit2.r.h == frame.h);
            }
            const auto& xUnit = text(spec.xUnit);
            CHECK(xUnit.r.y == bottom + 22 && xUnit.r.h == 18 && xUnit.r.y + xUnit.r.h <= rect.y + rect.h);
            size_t yTicks = 0, xTicks = 0;
            for (const auto& item : scene.items) if (item.mark == Mark::text) {
                if ((item.flags >> 2) == 2 && item.r.x < frame.x && item.r.y >= frame.y - 8) {
                    ++yTicks;
                    CHECK(item.r.x >= rect.x && item.r.x + item.r.w <= frame.x - 4 && separate(unit.r, item.r));
                    CHECK(scene.measure.advance(item.text, item.size) <= item.r.w);
                } else if (secondary && item.r.x == right + 3) {
                    CHECK(item.r.w == 42 && separate(text(spec.rightUnit).r, item.r));
                    CHECK(scene.measure.advance(item.text, item.size) <= item.r.w);
                } else if ((item.flags >> 2) == 1 && item.r.y >= bottom && &item != &xUnit) {
                    ++xTicks;
                    CHECK(near(item.r.y + item.r.h / 2, bottom + 4 + 18 / 2));
                    CHECK(item.r.x >= rect.x && item.r.x + item.r.w <= rect.x + rect.w && item.r.y + item.r.h <= xUnit.r.y);
                    CHECK(scene.measure.advance(item.text, item.size) <= item.r.w);
                }
            }
            CHECK(yTicks >= 2 && xTicks >= 2);
            const auto quality = std::ranges::find(scene.items, Mark::fitText, &Item::mark);
            if (width == 217 && (log || spec.kind == Plot::linear || spec.kind == Plot::threshold))
                CHECK(quality != scene.items.end() && quality->r.y > rect.y + 24);
            if (quality != scene.items.end() && quality->r.y > rect.y + 24) {
                const float qRight = quality->r.x + quality->r.w;
                CHECK(qRight <= rect.x + rect.w);
                CHECK(quality->r.y + quality->r.h < frame.y);
            }
            if (!log) continue;
            CHECK(text("10^{−14}").r.x == rect.x + 20 && text("10^{−6}").r.x == rect.x + 20);
            const auto ring = std::ranges::find(scene.items, Mark::highlight, &Item::mark);
            if (!std::isfinite(von) || von == 2) {
                CHECK(ring == scene.items.end());
                continue;
            }
            const auto fit = std::ranges::find(scene.items, Mark::fit, &Item::mark);
            const auto end = std::ranges::find(scene.items, Mark::endClip, &Item::mark);
            CHECK(clip < fit && fit < end && end < ring && ring != scene.items.end());
            const auto& fill = *std::prev(ring);
            CHECK(fill.mark == Mark::fill && fill.color == 0xffffff && fill.size == 4 &&
                  fill.r.x == ring->r.x && fill.r.y == ring->r.y && fill.r.w == 8 && fill.r.h == 8);
            CHECK(ring->color == 0x000f30 && ring->size == 4 && ring->r.w == 8 && ring->r.h == 8);
            const float cx = ring->r.x + 4, cy = ring->r.y + 4;
            CHECK(near(cx, von == 0 ? frame.x + 4.75f : von == 8 ? right - 4.75f : scene.bands.front().screenX(4)));
            CHECK(near(cy, von == 0 ? bottom - 4.75f : von == 8 ? frame.y + 4.75f : frame.y + frame.h / 2));
        }
    }
}
} // namespace

void checkPlotCases() {
    using namespace ui;
    checkTraceColors();
    checkPlotFocus();
    checkPlotGeometry();
    for (bool snap : {false, true}) {
        Band b{};
        b.lo = 0;
        b.hi = 6;
        if (snap) for (int i = 1; i <= 5; ++i) b.samples.push_back(i);
        for (int delta = -8; delta <= 8; ++delta) {
            b.pan(2, 3, delta / 6.);
            const int left = std::clamp(2 + delta, snap ? 1 : 0, snap ? 4 : 5);
            const auto near = [](double v, double target) {
                return std::abs(v - target) <= 1e-12 * std::max(1., std::abs(target));
            };
            CHECK(near(b.left, left) && near(b.right, left + 1));
        }
    }
    for (const auto& samples : {Vector<double>{0, 1, 1, 4}, Vector<double>{0, 1, 4, 4, 10}}) {
        Band b{};
        b.lo = 0;
        b.hi = 10;
        b.samples = samples;
        for (int delta = -10; delta <= 20; ++delta) {
            b.pan(0, 1, delta / 20.);
            CHECK(b.left < b.right && std::ranges::binary_search(samples, b.left) &&
                  std::ranges::binary_search(samples, b.right));
        }
    }
    Studio view;
    Studio::Impl scene(view);
    constexpr StudioRect rect{0, 0, 366, 260};
    auto hasText = [&](Str text) {
        return std::any_of(scene.items.begin(), scene.items.end(), [&](const Item& item) {
            return item.mark == Mark::text && item.text == text;
        });
    };
    Geometry geometry;
    geometry.widthUm = 100;
    geometry.lengthUm = 10;
    geometry.ci = 20;
    Sweep linear;
    linear.meta["VDS"] = "0.1";
    linear.columns = {{Role::VG, "VG", {}}, {Role::ID, "ID", {}}};
    for (int i = 0; i <= 40; ++i) {
        double vg = .25 * i;
        linear.columns[0].values.push_back(vg);
        linear.columns[1].values.push_back(vg >= 2.25 ? 2e-6 * (vg - 2.05) : 1e-10);
    }
    Result r;
    r.analysis = transfer(linear, geometry);
    {
        Workspace w;
        auto& sample = w.results.emplace_back(r);
        sample.family = "Transfer";
        Studio single;
        single.selected = 0;
        Studio::Impl layout(single);
        sample.source = "linear.csv";
        layout.lists(w);
        for (float width : {1024.f, 1280.f}) {
            layout.width = width;
            layout.height = width == 1024 ? 680.f : 800.f;
            layout.geometry(w);
            for (bool manual : {false, true}) {
                for (auto& m : sample.analysis.metrics) m.manual = manual;
                layout.items.clear();
                layout.stage(w);
                const auto title = std::ranges::find(layout.items, "Threshold & Mobility", &Item::text);
                CHECK(title != layout.items.end());
                float end = title->r.x + title->r.w;
                for (auto name : {"|I_{D}|", "g_{m}", "Fit"}) {
                    const auto entry = std::ranges::find(layout.items, name, &Item::text);
                    CHECK(entry != layout.items.end() && std::abs(entry->r.y + entry->r.h / 2 - title->r.y - title->r.h / 2) < .5f && entry->r.x > end);
                    end = entry->r.x + entry->r.w;
                }
                const auto bound = std::ranges::find(layout.items, Mark::boundText, &Item::mark);
                CHECK(bound != layout.items.end() && (bound->r.y > title->r.y + title->r.h || bound->r.x > end));
                const auto forward = std::ranges::find(layout.targets, Act::branch, &Target::act);
                CHECK(forward != layout.targets.end() && std::ranges::any_of(layout.items, [&](const Item& item) {
                    return item.mark == Mark::fill && item.r.x == forward->r.x - 2 && item.r.w == forward->r.w + 4;
                }));
                layout.targets.clear();
                layout.bands.clear();
            }
        }
    }
    scene.chart(r, rect, Plot::threshold, "Forward");
    CHECK(hasText("|I_{D}|") && hasText("g_{m}") && hasText("Fit"));
    const auto& vt = scene.bands.front();
    CHECK(std::abs(vt.value - 2.) < 1e-8 && std::abs(-vt.intercept / vt.slope - vt.value) > .049);
    CHECK(vt.yLo == 0 && vt.yHi > 0);
    const auto dot = std::ranges::find(scene.items, Mark::fitDot, &Item::mark);
    CHECK(dot != scene.items.end() && dot->size == 3.5f && dot->color == scene.colors[red]);
    CHECK(std::ranges::find(scene.items, Mark::endClip, &Item::mark) < dot);
    const auto intercept = scene.thresholdIntercept(dot->flags);
    CHECK(intercept && intercept->x == vt.screenX(vt.value) && intercept->y == vt.frame.y + vt.frame.h);
    scene.dragging = dot->flags;
    scene.dragMoved = true;
    for (double yMin : {-1., 0., 1.}) for (double x : {vt.lo - 1, vt.lo, vt.value, vt.hi, vt.hi + 1, missing}) {
        scene.bands.front().yLo = yMin;
        scene.preview.value = x;
        const auto live = scene.thresholdIntercept(dot->flags);
        CHECK(live.has_value() == (yMin <= 0 && x >= vt.lo && x <= vt.hi));
        if (live) CHECK(live->x == vt.screenX(x) && live->y >= vt.frame.y && live->y <= vt.frame.y + vt.frame.h);
    }
    scene.dragging = -1;
    scene.dragMoved = false;
    scene.items.clear();
    scene.chart(r, rect, Plot::log, "Forward");
    CHECK(hasText("|I_{D}|") && !hasText("|I_{G}|"));
    const auto& ss = scene.bands.back();
    CHECK(ss.yLo >= -12 && ss.yHi <= -3);
    for (auto& curve : r.analysis.curves) curve.branch = "Reverse";
    for (auto& metric : r.analysis.metrics)
        if (metric.branch == "Forward") metric.branch = "Reverse";
    scene.items.clear();
    scene.chart(r, rect, Plot::log, "Reverse");
    const auto trace = std::find_if(scene.items.begin(), scene.items.end(), [](const auto& item) {
        return item.mark == Mark::trace;
    });
    CHECK(trace != scene.items.end() && trace->color == Studio::Impl::themeColors[0][deep]);
    const auto legend = std::find_if(scene.items.begin(), scene.items.end(), [](const auto& item) {
        return item.mark == Mark::text && item.text == "|I_{D}|";
    });
    CHECK(legend != scene.items.end() && std::any_of(scene.items.begin(), scene.items.end(), [&](const auto& item) {
        return item.mark == Mark::line && item.color == trace->color &&
               std::abs(item.r.w - (legend->r.x - 3)) < .01f && item.r.y == legend->r.y + legend->r.h / 2;
    }));

    CHECK(branchName("VGS=-12.5 V (-VD)") == "V_{GS} = −12.5 V (−V_{D})");
    r.analysis = {};
    for (int i = 0; i < 80; ++i)
        r.analysis.curves.push_back({"Output", "VGS=" + std::to_string(i) + " V (-VD)", {{-1, 1e-6}, {0, 0}}});
    for (auto& curve : r.analysis.curves) scene.branches.push_back(curve.branch);
    scene.gate = 72;
    auto& fit = r.analysis.metrics.emplace_back();
    fit.key = "gds";
    fit.branch = scene.branches[scene.gate];
    fit.value = fit.slope = 5e-6;
    fit.intercept = 2e-6;
    scene.targets.clear();
    scene.chart(r, rect, Plot::output, scene.branches[scene.gate]);
    CHECK(scene.bands.back().yHi >= 7 && scene.bands.back().yLo <= 0);
    CHECK(std::any_of(scene.targets.begin(), scene.targets.end(), [](const Target& target) {
        return target.act == Act::gateStep && target.index == 72;
    }));
    CHECK(std::any_of(scene.items.begin(), scene.items.end(), [](const Item& i) {
        return i.mark == Mark::clip && i.r.h > 100;
    }));
}

void checkSweepIdentity(const fs::path& directory) {
    Text csv, error;
    for (auto name : {"First", "Second"}) {
        csv += Text("SetupTitle,") + name + "\nMeasurement.Bias,VDS,-20\nDataName,VG,ID\n";
        for (int b = 0; b < 4; ++b)
            for (int k = 0; k <= 48; ++k) {
                const double vg = 4. - .25 * (b % 2 ? 48 - k : k);
                const double overdrive = -vg - (b == 1 ? .25 : b == 3 ? 1.5 : 0);
                const double id = 1e-7 * (overdrive < 1 ? std::pow(10., overdrive - 1) : overdrive * overdrive);
                csv += "DataValue," + number(vg) + "," + number(-id) + "\n";
            }
    }
    auto path = pathText(directory / "paired.csv");
    Workspace w;
    CHECK(writeBytes(path,csv,error) && w.load({&path,1},error) && w.results.size() == 2);
    auto& g = w.device(0)->geometry;
    g.lengthUm = 10;
    g.widthUm = 100;
    g.ci = 20;
    w.recompute();
    Studio view;
    view.resize(1600,900);
    press(view,w,ui::Act::branch,2);
    auto& state = StudioTestAccess::layout(view,w);
    view.key(w, 'B', false);
    CHECK(StudioTestAccess::layout(view, w).bands.front().branch == "Reverse 2");
    view.key(w, 'F', false);
    CHECK(StudioTestAccess::layout(view, w).bands.front().branch == "Forward 2");
    const auto& r = w.results[0];
    auto pair = ui::findMetric(r,"DeltaVT","Pair"), pair2 = ui::findMetric(r,"DeltaVT","Pair 2");
    CHECK(pair && pair2 && std::abs(pair->value - pair2->value) > .5);
    auto expected = ui::fmt(pair2->value,3,true);
    int pairedCells = 0;
    bool context = false;
    for (const auto& item : state.items) {
        if (item.mark != ui::Mark::text) continue;
        if (view.layout.drawer.contains(item.r.x,item.r.y) && item.text == expected) ++pairedCells;
        if (item.text == expected && view.layout.stage.contains(item.r.x, item.r.y) && item.r.y < 112) context = true;
    }
    CHECK(context && pairedCells == 3); // two records and one device-weighted footer
    for (size_t i = 0; i < 2; ++i) {
        auto* vt = ui::findMetric(w.results[i],"VT","Forward");
        CHECK(vt && w.review(i, {"vt", "Forward", vt->xMin, i ? vt->xMax : vt->xMin + .01,
                                 i ? "B" : "A"}, error));
    }
    view.invalidate();
    press(view,w,ui::Act::branch,0); // Next pair cycles back to the first.
    for (size_t i = 0; i < 2; ++i) {
        auto row = target(view,w,ui::Act::row,i);
        const auto& items = StudioTestAccess::layout(view,w).items;
        CHECK(std::any_of(items.begin(),items.end(),[&](const auto& m) {
            return row.contains(m.r.x,m.r.y) && m.text == "Manual";
        }));
        CHECK(std::ranges::any_of(items, [&](const auto& item) {
            return row.contains(item.r.x, item.r.y) && item.text == "Warn";
        }) || i == 1);
    }
    view.key(w, 'B', false);
    for (size_t i = 0; i < 2; ++i) {
        auto row = target(view,w,ui::Act::row,i);
        CHECK(std::none_of(state.items.begin(),state.items.end(),[&](const auto& m) {
            return row.contains(m.r.x,m.r.y) && m.text == "Manual";
        }));
    }
    press(view,w,ui::Act::branch,state.branches.size());
    StudioTestAccess::layout(view,w);
    CHECK(std::any_of(state.items.begin(),state.items.end(),[&](const auto& m) {
        return view.layout.drawer.contains(m.r.x,m.r.y) && m.text == "Reverse status";
    }));
    CHECK(w.hasReview(0,"mu_sat","Forward") && w.hasReview(1,"gm_max","Forward"));
    w.reset(0,"VT","Forward");
    CHECK(!w.hasReview(0,"vt","Forward") && w.hasReview(1,"VT","Forward"));
    w.reset(1,"K","Forward");
    CHECK(w.device(0)->overrides.empty());
}

} // namespace px::test
