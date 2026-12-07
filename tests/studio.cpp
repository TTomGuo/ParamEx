#include "studio_fixture.h"
#include "platform/files.h"

void checkApplicationIcon();

void test_studio() {
    using namespace px;
    using namespace px::test;
    checkApplicationIcon();
    Fixture data;
    auto& w = data.work;
    CHECK(w.results.size() >= 13 && w.results.front().family == "Transfer");
    {
        Studio scene;
        scene.resize(1024,680);
        const auto& layout = StudioTestAccess::layout(scene, w);
        auto checkDot = [&](const StudioRect& r, unsigned ink) {
            CHECK(std::ranges::any_of(layout.items, [&](const auto& mark) {
                return mark.mark == ui::Mark::dot && r.contains(mark.r.x, mark.r.y) && mark.color == ink;
            }));
        };
        for (auto [name, ink] : {std::pair{"TFT A01", 0x3c7c71u}, {"TFT A03", 0xf6c663u}, {"TFT A04", 0xa51e56u}}) {
            auto row = std::ranges::find(w.results, name, &Result::device);
            CHECK(row != w.results.end());
            checkDot(target(scene, w, ui::Act::device, size_t(row - w.results.begin())), ink);
        }
        Workspace states = w;
        states.cohort(0)->geometry.widthUm = missing;
        states.recompute();
        scene.invalidate();
        CHECK(ui::status(states.results.front()) == ui::State::geometry);
        checkDot(target(scene, states, ui::Act::device, 0), 0xf6c663u);
        scene.key(w, '3', false);
        for (bool rejected : {false,true}) {
            if (rejected) {
                Text error;
                states = w;
                CHECK(states.setFallbackVds(.2, error));
                scene.invalidate();
            }
            const auto group = target(scene, rejected ? states : w, ui::Act::group);
            checkDot(group, rejected ? 0xa51e56u : 0xf6c663u);
            CHECK(std::ranges::any_of(layout.items, [&](const auto& mark) {
                return group.contains(mark.r.x, mark.r.y) && mark.text == (rejected ? "Rejected" : "Warn");
            }));
        }
    }
    {
        Text error;
        const Text csv = pathText(data.dir / "A01-transfer.csv");
        const Text opened = pathText(data.dir / "one-source.paramex");
        Workspace doc;
        CHECK(doc.load({&csv, 1}, error) && doc.results.size() == 1 && doc.save(opened, error));
        CHECK(doc.load({&opened, 1}, error) && !doc.dirty());
        Studio scene;
        scene.resize(1024,680);
        const auto row = target(scene,doc,ui::Act::device);
        scene.hover(row.x + row.w - 15, row.y + 13);
        CHECK(press(scene,doc,ui::Act::remove) == StudioAction::confirmRemove);
        scene.finishRemoval(doc, true);
        for (int pass = 0; pass < 2; ++pass) {
            CHECK(doc.results.empty() && doc.hasDocument());
            CHECK(scene.key(doc, 'S', true) == StudioAction::save);
            CHECK(scene.key(doc, 'S', true, true) == StudioAction::saveAs);
            CHECK(scene.key(doc, 'E', true) == StudioAction::none);
            CHECK(press(scene, doc, ui::Act::save) == StudioAction::save);
            CHECK(press(scene, doc, ui::Act::files) == StudioAction::loadFiles);
            CHECK(doc.dirty() == (pass == 0));
            CHECK(doc.save(opened, error) && doc.load({&opened, 1}, error));
            scene.resetWorkspace(doc);
        }
        CHECK(doc.load({&csv, 1}, error) && doc.results.size() == 1 && doc.dirty());
    }
    {
        Text error, csv;
        constexpr int widths[]{100, 400, 200};
        for (int i = 0; i < 3; ++i) {
            csv += "SetupTitle,Sweep " + std::to_string(i) + "\nMeasurement.Bias,VDS,-20\n";
            if (i < 2) csv += "MetaData,Width," + std::to_string(widths[i]) + " um\n";
            csv += "DataName,VG [V],ID [A],IG [A]\n";
            for (int j = -12; j <= 20; ++j) {
                const double v = j / 2.;
                csv += "DataValue," + number(-v) + "," + number(-1e-7 * (v < 1 ? std::pow(10., v - 1) : v*v)) + ",1e-12\n";
            }
        }
        const Text single = pathText(data.dir / "single-width.csv");
        CHECK(writeBytes(single, csv.substr(0, csv.find("SetupTitle,Sweep 1")), error));
        Workspace singleSweep;
        CHECK(singleSweep.load({&single, 1}, error) && singleSweep.results.size() == 1);
        CHECK(singleSweep.results.front().fitGeometry->widthUm == 100);
        CHECK(!std::isfinite(singleSweep.device(0)->geometry.widthUm)); // Never persist metadata as an override.
        const Text input = pathText(data.dir / "mixed-widths.csv");
        const Text opened = pathText(data.dir / "mixed-widths.paramex");
        CHECK(writeBytes(input, csv, error));
        CHECK(writeBytes(opened, R"({"version":2,"cohorts":[{"name":"Audit","geometry":{"widthUm":200,"lengthUm":20,"ci":20},"substrates":[{"name":"S","devices":[{"name":"D","files":[{"path":"mixed-widths.csv","family":"Transfer"}]}]}]}]})", error));
        Workspace doc;
        CHECK(doc.load({&opened, 1}, error) && doc.results.size() == 3);
        CHECK(doc.load({&single, 1}, error) && doc.save(opened, error) && doc.load({&opened, 1}, error));
        CHECK(!std::isfinite(doc.device(0)->geometry.widthUm) && !doc.dirty() && doc.results.size() == 4);
        Studio scene;
        scene.resize(1024,680);
        for (size_t i : {0, 1, 2}) {
            press(scene, doc, ui::Act::row, i);
            const double width = widths[i];
            CHECK(scene.selected == i && doc.results[i].fitGeometry->widthUm == width);
            const auto& layout = StudioTestAccess::layout(scene,doc);
            CHECK(std::ranges::any_of(layout.items, [&](const auto& item) {
                return scene.layout.inspector.contains(item.r.x, item.r.y) && item.text == number(width) + " µm";
            }));
            const auto* mu = ui::findMetric(doc.results[i], "mu_sat", "Forward");
            CHECK(mu && std::abs(mu->value - 200 / width) < 1e-9);
            CHECK(press(scene, doc, ui::Act::edit, size_t(ui::Field::width)) == StudioAction::edit);
            CHECK(scene.editValue == number(width) && scene.commit(doc, scene.editValue, error) && !doc.dirty());
        }
        press(scene, doc, ui::Act::row, 0);
        CHECK(press(scene, doc, ui::Act::edit, size_t(ui::Field::width)) == StudioAction::edit);
        CHECK(scene.commit(doc, "250", error));
        CHECK(doc.results.back().fitGeometry->widthUm == 100);
        for (const auto& r : std::span(doc.results).first(3)) {
            const auto* mu = ui::findMetric(r, "mu_sat", "Forward");
            CHECK(r.fitGeometry->widthUm == 250 && mu && std::abs(mu->value - .8) < 1e-9);
        }
    }
    for (const auto& r : w.results) {
        if (r.family != "Transfer") continue;
        if (r.device == "TFT A01" || r.device == "TFT A02") {
            CHECK(!r.analysis.metrics.empty() && r.analysis.diagnostics.empty());
            CHECK(std::all_of(r.analysis.metrics.begin(), r.analysis.metrics.end(),
                              [](const Metric& m) { return m.status == "Auto" && std::isfinite(m.value); }));
            CHECK(w.device(size_t(&r - w.results.data()))->reviewed == (r.device == "TFT A02"));
        } else if (r.device == "TFT A03") {
            CHECK(std::any_of(r.analysis.metrics.begin(), r.analysis.metrics.end(), [](const Metric& m) {
                return m.key == "SS" && m.status == "Err" && !std::isfinite(m.value) &&
                           m.reason.starts_with("Insufficient leakage-qualified");
            }));
        } else if (r.device == "TFT A04") {
            CHECK(r.analysis.metrics.empty() && !r.analysis.diagnostics.empty());
        }
    }
    CHECK(ui::diagnosticText("Turn-on bound unavailable because VT was rejected. (review: VT outlier)") ==
          "Turn-on bound unavailable because the threshold fit was rejected. (review: VT outlier)");
    {
        Workspace imported;
        Text error, outcome;
        const Text files[]{pathText(data.dir / "A01-transfer.csv"), pathText(data.dir / "A04-transfer.xlsx")};
        CHECK(imported.load(files,error,{},&outcome));
        CHECK(outcome.starts_with("Files: 1 loaded, 1 rejected.") && outcome.find("Select") != Text::npos);
        Studio counts;
        counts.message = outcome;
        for (float width : {1024.f, 1280.f, 1600.f}) {
            counts.resize(width, 680);
            const auto& layout = StudioTestAccess::layout(counts, imported);
            CHECK(std::ranges::any_of(layout.items, [](const auto& item) {
                return item.text == "Devices · 2 listed";
            }));
            CHECK(std::ranges::none_of(layout.items, [](const auto& item) {
                return item.text.starts_with("Devices") && item.text.ends_with("loaded");
            }));
        }
        auto partial = pathText(data.dir / "mixed.xlsx");
        auto bytes = writeWorkbook({{"C-V",{{"VG","C [pF]"},{0.,5.},{1.,5.},{2.,5.}}},
                                    {"TLM",{{"VG","GateV","ID"},{1.,2.,3.}}}},error);
        CHECK(writeBytes(partial,bytes,error) && imported.load({&partial,1},error,{},&outcome));
        CHECK(outcome.starts_with("Files: 0 loaded, 0 rejected, 1 partial."));
        CHECK(std::ranges::any_of(imported.results, [](const Result& r) {
            return r.sweep == "TLM" && r.analysis.metrics.empty() && !r.analysis.diagnostics.empty() &&
                   r.analysis.diagnostics.front().starts_with("Ambiguous");
        }));
        auto additional = pathText(data.dir / "A01-Cf.csv");
        CHECK(imported.load({&additional,1},error,{},&outcome) && outcome == "Files: 1 loaded, 0 rejected");
    }
    checkWorkbench(w);
    checkTextLayout(w);
    checkControls(w);
    checkCapacitance(w);
    checkSweepIdentity(data.dir);
    checkPlotCases();
    {
        Workspace plain;
        Text error, csv = "Vg,Id\n";
        for (int i = -10; i <= 30; ++i) {
            const double v = i / 4.;
            csv += number(v) + "," + number(1e-7 * (v < 1 ? std::pow(10.,v-1) : v*v)) + "\n";
        }
        const auto path = pathText(data.dir / "plain.csv");
        CHECK(writeBytes(path,csv,error) && plain.load({&path,1},error));
        auto& g = plain.device(0)->geometry;
        g.ci = 10; g.widthUm = 100; g.lengthUm = 10;
        plain.recompute();
        Studio inspector;
        inspector.resize(1280,800);
        const auto cell = inspector.layout.inspector;
        for (auto bias : {"0.1", ""}) {
            const bool set = bias[0] != 0;
            CHECK(plain.results.front().condition.empty() == set);
            CHECK(click(inspector,plain,cell.x + 50,cell.y + 116) == StudioAction::edit);
            CHECK(inspector.commit(plain,bias,error));
            CHECK(set ? plain.results.front().condition.starts_with("Fallback VDS=") : plain.results.front().condition.empty());
            const auto* m = ui::findMetric(plain.results.front(),set ? "mu_lin" : "mu_sat","Forward");
            CHECK(m && std::isfinite(m->value));
        }
    }
    {
        auto outputFirst = w;
        CHECK(outputFirst.results[1].family == "Output");
        std::swap(outputFirst.results[0], outputFirst.results[1]);
        Studio sourceOrder;
        sourceOrder.resize(1024, 680);
        Studio::Impl dataList(sourceOrder);
        dataList.lists(outputFirst);
        CHECK(dataList.tree[0].act == ui::Act::device && dataList.tree[0].row == 1);
        CHECK(dataList.tree.size() == 7);
        click(sourceOrder, outputFirst, 60, 102);
        CHECK(sourceOrder.selected == 1 && outputFirst.results[sourceOrder.selected].family == "Transfer");
        sourceOrder.key(outputFirst, '2', false);
        CHECK(sourceOrder.selected == 0 && sourceOrder.mode == 1 && outputFirst.results[0].family == "Output");
    }
    {
        Studio modeSwitch;
        modeSwitch.resize(1280, 800);
        click(modeSwitch, w, 60, 139);
        CHECK(w.results[modeSwitch.selected].device == "TFT A02");
        CHECK(click(modeSwitch, w, 640, 24) == StudioAction::none);
        CHECK(modeSwitch.mode == 1 && w.results[modeSwitch.selected].family == "Output");
        modeSwitch.key(w, '1', false);
        CHECK(w.results[modeSwitch.selected].family == "Transfer");
    }
    Studio view;
    view.resize(1280, 800);
    // Companion data can be inspected without moving it to a separate device.
    press(view, w, ui::Act::member, 2);
    CHECK(w.results[view.selected].family == "CV" && w.results[view.selected].device == "TFT A01");
    CHECK(click(view, w, view.layout.inspector.x + 90, view.layout.inspector.y + 116) == StudioAction::edit);
    view.cancel();
    click(view, w, 54, 105);
    CHECK(w.results[view.selected].family == "Transfer");
    CHECK(view.key(w, 'O', true) == StudioAction::loadFiles && view.key(w, 'S', true) == StudioAction::save);
    CHECK(view.key(w, 'E', true) == StudioAction::bundle);
    CHECK(view.key(w, 'S', true, true) == StudioAction::saveAs);
    view.key(w, '2', false);
    CHECK(view.mode == 1);
    view.key(w, '3', false);
    CHECK(view.mode == 2 && view.tlm);
    const auto& tlmLayout = StudioTestAccess::layout(view, w);
    CHECK(std::ranges::any_of(tlmLayout.items, [&](const auto& item) {
        return item.text == "Groups · " + std::to_string(tlmLayout.devices.size()) + " listed";
    }));
    view.key(w, '4', false);
    CHECK(view.mode == 2);
    view.key(w, '1', false);
    CHECK(view.mode == 0 && !view.tlm);
    // Header actions track the right edge; the six-DIP gutter is not clickable.
    for (float width : {1024.f, 1280.f}) {
        view.resize(width, 800);
        auto open = target(view, w, ui::Act::open), save = target(view, w, ui::Act::save);
        auto exp = target(view, w, ui::Act::exports), help = target(view, w, ui::Act::guide);
        CHECK(open.x > target(view, w, ui::Act::workspace, 2).x + 84);
        CHECK(save.x - open.x - open.w == 6 && exp.x - save.x - save.w == 6 && help.x - exp.x - exp.w == 6);
        CHECK(click(view, w, open.x + open.w + 3, 24) == StudioAction::none);
        press(view, w, ui::Act::open);
        CHECK(press(view, w, ui::Act::choice, 0) == StudioAction::loadFiles);
        press(view, w, ui::Act::open);
        CHECK(press(view, w, ui::Act::choice, 2) == StudioAction::saveAs);
        CHECK(press(view, w, ui::Act::save) == StudioAction::save);
    }
    click(view, w, 1256, 27);
    CHECK(view.guideOpen && view.key(w, 'O', true) == StudioAction::none);
    click(view, w, 640, 400);
    CHECK(view.guideOpen);
    view.key(w, 27, false);
    CHECK(!view.guideOpen);
    click(view, w, 1256, 27);
    click(view, w, 1256, 100);
    CHECK(!view.guideOpen);
    click(view, w, 1256, 27);
    auto close = StudioTestAccess::layout(view,w).guideClose();
    view.hover(close.x - 5, close.y + 5);
    CHECK(view.hover(close.x + 5, close.y + 5));
    click(view, w, close.x + 5, close.y + 5);
    CHECK(!view.guideOpen);
    view.key(w, 'J', false);
    CHECK(view.selected > 0);
    view.key(w, 'K', false);
    CHECK(view.selected == 0);
    auto* d = w.device(view.selected);
    bool reviewed = d->reviewed;
    view.key(w, 'R', false);
    CHECK(d->reviewed == reviewed);
    view.key(w, 'B', false);
    view.key(w, 0, false);
    auto h = view.handle("VT", true);
    CHECK(h.w > 0 && h.h > 0);
    const float x = h.x + h.w * .5f, y = h.y + h.h * .5f;
    for (bool escape : {false, true}) {
        view.down(w, x, y);
        view.move(w, x - 12, y);
        if (escape) view.key(w, 27, false);
        CHECK(view.up(w, escape ? x - 12 : x, y) == StudioAction::none);
        CHECK(d->overrides.empty() && !w.dirty());
        StudioTestAccess::layout(view, w);
        CHECK(view.handle("VT", true).x == h.x);
    }
    view.down(w, x, y);
    view.move(w, x - 12, y);
    CHECK(view.handle("VT", true).x < h.x && d->overrides.empty());
    CHECK(view.up(w, x - 12, y) == StudioAction::none);
    px::Text error;
    CHECK(w.dirty() && d->overrides.size() == 1 && d->overrides.front().branch == "Reverse");
    CHECK(d->overrides.front().reason.empty());
    CHECK(!ui::findMetric(w.results.front(), "VT", "Forward")->manual);
    const auto* moved = ui::findMetric(w.results.front(), "VT", "Reverse");
    CHECK(moved && moved->manual && std::isfinite(moved->value));
    CHECK(moved->xMin == d->overrides.front().xMin && moved->xMax == d->overrides.front().xMax);
    const auto& changed = StudioTestAccess::layout(view, w);
    CHECK(std::ranges::any_of(changed.items, [](const auto& item) { return item.text == "Manual"; }));
    CHECK(std::ranges::count_if(changed.targets, [](const auto& t) { return t.act == ui::Act::reset; }) == 1);
    const auto reviewedPath = pathText(data.dir / "reviewed.paramex");
    CHECK(w.save(reviewedPath, error));
    Workspace reopened;
    CHECK(reopened.load({&reviewedPath, 1}, error));
    CHECK(reopened.device(0)->overrides.front().reason == d->overrides.front().reason);
    CHECK(reopened.device(0)->overrides.front().xMax == d->overrides.front().xMax);
    auto reverseVt = [](const Workspace& state) -> const Metric& {
        const auto& values = state.results.front().analysis.metrics;
        auto match = std::find_if(values.begin(), values.end(),
                                  [](auto& m) { return m.key == "VT" && m.branch == "Reverse"; });
        CHECK(match != values.end());
        return *match;
    };
    CHECK(reverseVt(reopened).manual && reverseVt(reopened).xMax == moved->xMax);
    Studio restoredView;
    restoredView.resize(1280, 800);
    restoredView.key(reopened, 'B', false);
    press(restoredView, reopened, ui::Act::reset);
    CHECK(reopened.device(0)->overrides.empty());
    CHECK(reverseVt(reopened).status == "Auto" && std::isfinite(reverseVt(reopened).value));
    view.key(w, 'F', false);
    view.key(w, 0, false);

    // Widen the SS window and keep the review visible.
    Studio::Impl rendered(view);
    rendered.build(w);
    auto upper = std::find_if(rendered.targets.begin(), rendered.targets.end(),
                              [](auto& t) { return t.act == ui::Act::bound && t.index == 1; });
    CHECK(upper != rendered.targets.end() && upper->r.y < view.handle("VT", true).y);
    CHECK(click(view, w, upper->r.x + 5, upper->r.y + 8) == StudioAction::edit);
    CHECK(!view.commit(w, "99", error));
    const Override legacy{"vt", "Forward", -10, -4.5, "Exclude the shoulder"};
    CHECK(w.review(view.selected, legacy, error));
    CHECK(view.commit(w, "−4.25123456789", error));
    const auto* typed = ui::findMetric(w.results.front(), "VT", "Forward");
    CHECK(typed && typed->manual && typed->xMax == -4.25123456789);
    CHECK(d->overrides.front().reason == legacy.reason);
    const auto& ss = rendered.bands.back();
    CHECK(ss.metric == "SS");
    const float ssY = ss.frame.y + ss.frame.h / 2;
    const float ssX = ss.frame.x + float((ss.right - ss.lo) / (ss.hi - ss.lo)) * ss.frame.w;
    const float farther = ssX + float(.5 / (ss.hi - ss.lo)) * ss.frame.w;
    CHECK(view.down(w, ssX, ssY) == StudioAction::none);
    view.move(w, farther, ssY);
    CHECK(view.up(w, farther, ssY) == StudioAction::none);
    const auto* ssFit = ui::findMetric(w.results.front(), "SS", "Forward");
    CHECK(ssFit && ssFit->manual && std::abs(ssFit->xMax - ss.right - .5) < 1e-9);
    for (float width : {1024.f, 1280.f, 1920.f}) {
        view.resize(width, 800);
        const auto vtReset = target(view, w, ui::Act::reset, 0), ssReset = target(view, w, ui::Act::reset, 1);
        CHECK(separate(vtReset, ssReset) && ssReset.x + ssReset.w < width);
    }
    view.resize(1280, 800);
    press(view, w, ui::Act::reset, 1);
    CHECK(ui::findMetric(w.results.front(), "SS", "Forward")->status == "Auto");
    CHECK(w.hasReview(0, "VT", "Forward") && w.hasReview(0, "VT", "Reverse"));
    press(view, w, ui::Act::reset, 0);
    CHECK(!w.hasReview(0, "VT", "Forward") && w.hasReview(0, "VT", "Reverse"));

    // The first gate step stops at -9 V. Handles on the next gate step
    // must still reach its measured saturation interval out to -18 V.
    auto output = std::find_if(w.results.begin(), w.results.end(), [](auto& r) { return r.family == "Output"; });
    CHECK(output != w.results.end());
    view.key(w, '2', false);
    CHECK(view.mode == 1 && view.selected == size_t(output - w.results.begin()));
    {
        Studio::Impl firstGate(view);
        firstGate.build(w);
        const auto low = std::find_if(firstGate.targets.begin(), firstGate.targets.end(),
                                      [](auto& t) { return t.act == ui::Act::bound && t.index == 0; });
        CHECK(low != firstGate.targets.end());
        CHECK(click(view, w, low->r.x + 5, low->r.y + 8) == StudioAction::edit);
        CHECK(!view.commit(w, "-12", error) && !error.empty());
        view.cancel();
    }
    press(view, w, ui::Act::gateStep, 1);
    view.key(w, 0, false);
    h = view.handle("gds", false);
    CHECK(h.w > 0 && h.h > 0);
    const float ox = h.x + h.w / 2, oy = h.y + h.h / 2;
    view.down(w, ox, oy);
    view.move(w, ox + 18, oy);
    CHECK(view.up(w, ox + 18, oy) == StudioAction::none);
    const auto& overrides = w.device(view.selected)->overrides;
    auto window = std::find_if(overrides.begin(), overrides.end(), [](auto& o) { return o.metric == "gds"; });
    CHECK(window != overrides.end() && window->branch == "VGS=-8 V" && window->xMin > -18 && window->xMin < -16);
    CHECK(window->reason.empty() && ui::findMetric(w.results[view.selected], "gds", window->branch)->manual);
    view.key(w, '3', false);
    CHECK(view.tlm && view.mode == 2);
    CHECK(view.selected < w.results.size() && w.results[view.selected].source.empty() &&
          w.results[view.selected].family == "TLM");
    auto lengthPoint = [&](double length) {
        for (const auto& c : w.results[view.selected].analysis.curves)
            if (c.key == "RtotW")
                for (auto p : c.points)
                    if (p.x == length) return p.y;
        return missing;
    };
    const double fallbackPoint = lengthPoint(80), measuredPoint = lengthPoint(20);
    CHECK(fallbackPoint > 0 && measuredPoint > 0);
    const auto parameters = view.layout.inspector;
    CHECK(click(view, w, parameters.x + parameters.w - 40, parameters.y + 80) == StudioAction::edit);
    CHECK(!view.commit(w, "0", error));
    CHECK(view.commit(w, "0.2", error) && w.fallbackVds == .2);
    // The 80 µm device now uses 200 mV; it must not be pooled with the measured 100 mV devices.
    CHECK(!std::isfinite(lengthPoint(80)) && !std::isfinite(lengthPoint(20)));
    CHECK(std::ranges::any_of(w.results[view.selected].analysis.diagnostics, [](const Text& message) {
        return message.find("Mixed TLM drain conditions") != Text::npos;
    }));
    CHECK(w.setFallbackVds(.1, error) && lengthPoint(80) == fallbackPoint && lengthPoint(20) == measuredPoint);

    click(view, w, 564, 24);
    CHECK(!view.tlm && view.mode == 0);
    CHECK(ui::fmt(7.77e8, 3) == "7.77 × 10⁸" && ui::fmt(-2.49e-7, 3) == "−2.49 × 10⁻⁷");
    CHECK(ui::quality(1) == "R² 1.0000" && ui::quality(.99983) == "R² 0.9998" && ui::fmt(1000, 3) == "1000");
    CHECK(ui::fmt(.001, 3) == "0.001" && ui::fmt(100000, 3) == "1 × 10⁵");
    CHECK(ui::fmt(.6, 3, true) == "0.600" && ui::fmt(1.7e8, 3, true) == "1.70 × 10⁸" &&
          ui::fmt(100, 3, true) == "100" && ui::fmt(1000, 3, true) == "1000" && ui::fmt(4, 3, true) == "4.00");
    constexpr StudioAction actions[]{StudioAction::bundle, StudioAction::xlsx, StudioAction::csv};
    for (size_t i = 0; i < std::size(actions); ++i) {
        click(view, w, 1193, 24);
        CHECK(click(view, w, 1100, 55.f + i * 26) == actions[i]);
    }
    click(view, w, 1193, 24);
    CHECK(click(view, w, 1100, 55.f + 3 * 26) == StudioAction::none);
    auto inspector = view.layout.inspector;
    auto edit = [&](float x, float y, const char* value) {
        CHECK(click(view, w, inspector.x + x, inspector.y + y) == StudioAction::edit);
        CHECK(view.commit(w, value, error));
    };
    edit(90, 58, "320");
    edit(228, 58, "32");
    edit(100, 85, "40.25");
    const auto& manual = w.device(view.selected)->geometry;
    CHECK(manual.ciSource == "Manual" && resolvedCi(manual) == 40.25);
    CHECK(!w.globalWL(*w.device(view.selected)));
    CHECK(w.device(view.selected)->geometry.widthUm == 320 && w.device(view.selected)->geometry.lengthUm == 32);
    CHECK(!std::isfinite(w.device(3)->geometry.widthUm));
    w.session.cohorts.push_back({});
    w.session.cohorts.back().name = "Other lot";
    w.session.cohorts.back().geometry.widthUm = 420;
    auto& lot = *w.cohort(view.selected);
    auto& inherited = lot.substrates.front().devices[1];
    auto& specific = lot.substrates.front().devices[2];
    inherited.geometry.widthUm = 250;
    inherited.geometry.lengthUm = 25;
    w.markGlobalWL(inherited, true); // Older sessions copied the old default to each device.
    specific.geometry.widthUm = 123;
    specific.geometry.lengthUm = 17;
    specific.files.front().lengthUm = 13;
    CHECK(press(view, w, ui::Act::apply) == StudioAction::none);
    CHECK(lot.geometry.widthUm == 320 && lot.geometry.lengthUm == 32);
    CHECK(!std::isfinite(inherited.geometry.widthUm) && !std::isfinite(inherited.geometry.lengthUm));
    CHECK(!w.globalWL(inherited) && inheritGeometry(lot.geometry, inherited.geometry).widthUm == 320);
    CHECK(specific.geometry.widthUm == 123 && specific.geometry.lengthUm == 17);
    CHECK(specific.files.front().lengthUm == 13 && w.session.cohorts.back().geometry.widthUm == 420);
    CHECK(w.device(view.selected)->geometry.widthUm == 320 && w.device(view.selected)->geometry.lengthUm == 32);
    click(view, w, inspector.x + 185, inspector.y + 116);
    view.key(w, 0, false);
    CHECK(view.layout.inspector.h > inspector.h);
    inspector = view.layout.inspector;
    edit(90, 147, "3.9");
    edit(229, 147, "100");
    click(view, w, inspector.x + 126, inspector.y + 178);
    const auto& stack = w.device(view.selected)->geometry;
    CHECK(stack.ciSource == "Stack" && std::abs(resolvedCi(stack) - 34.53133246992) < 1e-8);
    click(view, w, inspector.x + 185, inspector.y + 116);
    view.key(w, 0, false);
    CHECK(view.layout.inspector.h == 148);
    view.key(w, '3', false);
    view.key(w, 0, false);
    view.hover(230, 105);
    CHECK(click(view, w, 231, 105) == StudioAction::confirmRemove);
    CHECK(view.removalPrompt.find("5 sources") != Text::npos);
    view.finishRemoval(w, true);
    CHECK(std::none_of(w.results.begin(), w.results.end(), [](auto& a) { return a.family == "TLM"; }));
    CHECK(w.results.front().family == "Transfer");
}
