#include "studio_fixture.h"
#include "platform/files.h"

namespace px::test {
namespace {
void checkTraceColors() {
    using namespace ui;
    constexpr Color expected[][6]{{0x315ccb, 0x187c91, 0x36765a, 0xa23b52, 0x716bae, 0x8a6415},
                                  {0x8aa4ff, 0x62c4d4, 0x77b99a, 0xe08ba0, 0xb4a9ed, 0xd8b66d}};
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
            const auto active = expected[dark][0];
            const auto inactive = active | 0x5c000000u;
            CHECK(inks.size() == 5 && inks[branch] == active && inks[1 - branch] == inactive);
            CHECK(inks[0] != inks[1] && std::ranges::count(inks, inactive) == 2);
        }
        press(view, w, Act::ivView, 1);
        const auto output = traces();
        CHECK(std::ranges::equal(output, expected[dark]));
        const auto title = std::ranges::find(scene.items, "Output Characteristics", &Item::text);
        CHECK(title != scene.items.end());
        const auto strip = target(view, w, Act::gateStep, 0);
        CHECK(strip.y > title->r.y + title->r.h);
        for (const auto& t : scene.targets)
            if (t.act == Act::gateStep) CHECK(t.r.y == strip.y && t.r.y + t.r.h < scene.plots[0].frame.y);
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

void checkInstrumentStrip() {
    using namespace ui;
    Fixture data;
    auto& w = data.work;
    Studio view;
    view.resize(1280, 800);
    auto& scene = StudioTestAccess::layout(view, w);
    auto check = [&](std::initializer_list<Str> expected, bool flagged = false) {
        for (auto& m : w.results[view.selected].analysis.metrics) {
            m.status = flagged && m.key == "VT" ? "Warn" : flagged && m.key == "SS" ? "Err" : "OK";
            m.manual = true;
            m.r2 = 1;
        }
        view.invalidate();
        scene.build(w);
        const auto stage = view.layout.stage;
        const R strip{stage.x, stage.y, stage.w, 34};
        for (const auto& t : scene.targets) CHECK(separate(strip, t.r));
        Vector<Str> groups;
        Vector<Color> dots;
        float baseline = 0, end = strip.x;
        int rules = 0, values = 0;
        for (const auto& item : scene.items) {
            const auto r = item.r;
            if (item.mark == Mark::line && r.x == strip.x && r.w == strip.x + strip.w && r.y == strip.y + 34.5f &&
                r.h == r.y && item.size == 1 && item.color == scene.colors[edge])
                ++rules;
            // The navigator's full-height border occupies the first DIP of the stage.
            if (!strip.contains(r.x, r.y) || r.x < strip.x + 1) continue;
            if (item.mark == Mark::line) {
                CHECK(r.x == r.w && r.h < strip.y + 34 && item.color == scene.colors[grid]);
                groups.emplace_back("|");
            } else if (item.mark == Mark::dot) {
                CHECK(item.size == 3);
                dots.push_back(item.color);
            } else if (item.mark == Mark::text) {
                CHECK(item.text.find("R²") == Text::npos && item.text != "Auto" && item.text != "Manual");
                CHECK(r.x >= end && r.x + r.w <= strip.x + strip.w && r.y + r.h <= strip.y + strip.h);
                end = r.x + r.w;
                const bool bold = (item.flags & 1) != 0;
                const auto y = r.y + scene.measure.layout(item.text, item.size, bold).baseline;
                if (!baseline) baseline = y;
                CHECK(std::abs(y - baseline) < .01f);
                CHECK(scene.measure.advance(item.text, item.size, bold) <= r.w + .01f);
                if (item.size == 12.5f) {
                    CHECK(bold && item.color == scene.colors[primary]);
                    ++values;
                } else {
                    CHECK(item.size == 10.5f);
                    if (bold) groups.push_back(item.text);
                    const Ink ink = flagged && item.text == metricName("VT") ? warnInk
                                    : flagged && item.text == "SS"           ? errorInk
                                                                             : muted;
                    CHECK(item.color == scene.colors[ink]);
                }
            }
        }
        CHECK(rules == 1 && std::ranges::equal(groups, expected));
        CHECK(values == int(expected.size() - std::ranges::count(groups, "|")));
        if (flagged)
            CHECK(dots.size() == 2 && dots[0] == scene.colors[warnInk] && dots[1] == scene.colors[errorInk]);
        else
            CHECK(dots.empty());
        CHECK(view.cursorAt(w, strip.x + 50, strip.y + 17) == Cursor::arrow);
    };
    const std::initializer_list<Str> transfer{"V_{TH}", "µ_{sat}",        "r_{sat}", "|",
                                              "SS",     "I_{on}/I_{off}", "|",       "ΔV_{TH}"};
    check(transfer);
    check(transfer, true);
    view.dark = true;
    view.resize(1024, 680);
    check(transfer);
    auto& metrics = w.results[view.selected].analysis.metrics;
    for (auto& m : metrics) {
        if (m.key == "mu_sat") m.key = "mu_lin";
        if (m.key == "r_sat") m.key = "r_lin";
    }
    auto& gm = metrics.emplace_back();
    gm.key = "gm_max";
    gm.branch = "Forward";
    check({"V_{TH}", "µ_{lin}", "r_{lin}", "|", "SS", "I_{on}/I_{off}", "|", "ΔV_{TH}"});
    // Stress the compact layout without changing the physics fixtures.
    for (auto& m : metrics) m.value = -1.234e-110;
    scene.items.clear();
    scene.instrumentStrip(w.results[view.selected], {0, 0, 500, 34});
    float end = 0;
    int numbers = 0;
    for (const auto& i : scene.items)
        if (i.mark == Mark::text) {
            CHECK(i.r.x >= end && i.r.x + i.r.w <= 500 && i.r.y >= 0 && i.r.y + i.r.h <= 34);
            CHECK(scene.measure.advance(i.text, i.size, i.flags & 1) <= i.r.w + .01f);
            end = i.r.x + i.r.w;
            if (!i.metric.empty()) ++numbers;
        }
    CHECK(numbers == 6);
    view.invalidate();
    press(view, w, Act::ivView, 1);
    check({"g_{ds}", "r_{o}", "V_{A}", "|", "g_{ohmic}", "R_{on}"});
    view.key(w, '2', false);
    check({"R_{c}·W", "2R_{c}", "|", "R_{sh}", "L_{T}", "|", "µ_{0}"});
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
    const auto stage = view.layout.stage;
    for (int i = 0; i < 6; ++i) {
        const float x = stage.x + (i + .5f) * stage.w / 6;
        CHECK(view.cursorAt(w, x, stage.y + 17) == Cursor::arrow);
        CHECK(click(view, w, x, stage.y + 17) == StudioAction::none);
        scene.build(w);
        CHECK(scene.plots.size() == 1 && view.handle("VT", false).w);
    }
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
    CHECK(scene.plots.size() == 1 && scene.plots.front().kind == Plot::length);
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
    for (const auto& spec : cases)
        for (float width : {217.f, 254.f, 366.f, 640.f}) {
            const bool log = spec.kind == Plot::log, secondary = *spec.rightUnit != '\0';
            Result r;
            r.analysis.curves.push_back({spec.curve, "Forward",
                                         log ? Vector<Point>{{0, 1e-14}, {4, 1e-10}, {8, 1e-6}}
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
                CHECK(unit.r.y == frame.y && unit.r.h == frame.h &&
                      scene.measure.advance(unit.text, unit.size) <= unit.r.h);
                if (spec.kind == Plot::threshold) {
                    const auto& legend = text("|I_{D}|^{1/2}");
                    CHECK(legend.mark == Mark::text && legend.r.y < frame.y);
                    CHECK(scene.measure.advance(legend.text, legend.size) <= legend.r.w);
                }
                if (secondary) {
                    const auto& unit2 = text(spec.rightUnit);
                    CHECK(unit2.mark == Mark::verticalText && unit2.flags == 2 && unit2.r.x == right + 48 &&
                          unit2.r.w == 16);
                    CHECK(unit2.r.y == frame.y && unit2.r.h == frame.h);
                }
                const auto& xUnit = text(spec.xUnit);
                CHECK(xUnit.r.y == bottom + 22 && xUnit.r.h == 18 && xUnit.r.y + xUnit.r.h <= rect.y + rect.h);
                size_t yTicks = 0, xTicks = 0;
                for (const auto& item : scene.items)
                    if (item.mark == Mark::text) {
                        if ((item.flags >> 2) == 2 && item.r.x < frame.x && item.r.y >= frame.y - 8) {
                            ++yTicks;
                            CHECK(item.r.x >= rect.x && item.r.x + item.r.w <= frame.x - 4 &&
                                  separate(unit.r, item.r));
                            CHECK(scene.measure.advance(item.text, item.size) <= item.r.w);
                        } else if (secondary && item.r.x == right + 3) {
                            CHECK(item.r.w == 42 && separate(text(spec.rightUnit).r, item.r));
                            CHECK(scene.measure.advance(item.text, item.size) <= item.r.w);
                        } else if ((item.flags >> 2) == 1 && item.r.y >= bottom && &item != &xUnit) {
                            ++xTicks;
                            CHECK(near(item.r.y + item.r.h / 2, bottom + 4 + 18 / 2));
                            CHECK(item.r.x >= rect.x && item.r.x + item.r.w <= rect.x + rect.w &&
                                  item.r.y + item.r.h <= xUnit.r.y);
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
                CHECK(text("10⁻¹⁴").r.x == rect.x + 20 && text("10⁻⁶").r.x == rect.x + 20);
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
                CHECK(ring->color == 0x1b2332 && ring->size == 4 && ring->r.w == 8 && ring->r.h == 8);
                const float cx = ring->r.x + 4, cy = ring->r.y + 4;
                CHECK(near(cx, von == 0   ? frame.x + 4.75f
                               : von == 8 ? right - 4.75f
                                          : scene.bands.front().screenX(4)));
                CHECK(near(cy, von == 0 ? bottom - 4.75f : von == 8 ? frame.y + 4.75f : frame.y + frame.h / 2));
            }
        }
}
} // namespace

static void checkStudioActions() {
    using namespace ui;
    Fixture data(true);
    auto& w = data.work;
    Studio view;
    auto& scene = StudioTestAccess::layout(view, w);
    const auto caret = [&](float x) {
        scene.build(w);
        CHECK(view.searchFocused() && view.caretVisible);
        CHECK(std::ranges::any_of(scene.items, [&](const Item& i) {
            return i.mark == Mark::caret && i.live && i.color == scene.colors[accent] && i.r.w == 1.5f &&
                   i.r.x == x;
        }));
    };
    const auto blurred = [&] {
        scene.build(w);
        CHECK(!view.searchFocused() && std::ranges::count(scene.items, Mark::caret, &Item::mark) == 0);
    };
    CHECK(view.caretVisible);
    blurred();
    for (float width : {1024.f, 1280.f, 1920.f}) {
        view.resize(width, 800);
        CHECK(target(view, w, Act::toggleRail).x == 12);
        CHECK(std::ranges::count(scene.targets, Act::search, &Target::act) == 1);
        CHECK(std::ranges::count(scene.items, Mark::search, &Item::mark) == 1);
        const auto field = target(view, w, Act::search);
        CHECK(view.layout.rail.contains(field.x, field.y));
        auto last = target(view, w, Act::compare);
        CHECK(last.w == 80 && last.h == 28 && last.y == 8);
        for (Act act : {Act::theme, Act::guide, Act::toggleInspector, Act::exports}) {
            const auto next = target(view, w, act);
            CHECK(next.x == last.x + last.w + 8 && next.y == last.y && next.h == last.h);
            last = next;
        }
        CHECK(last.x + last.w == width - 138 - 12);
    }
    view.resize(1280, 800);
    const auto filter = target(view, w, Act::search);
    const float filterX = filter.x + 26;
    const auto count = scene.tree.size();
    press(view, w, Act::exports);
    view.key(w, 'F', true);
    caret(filterX);
    CHECK(scene.menu == Act::none);
    const auto revision = scene.revision;
    view.toggleCaret();
    CHECK(!view.caretVisible);
    view.toggleCaret();
    caret(filterX);
    CHECK(scene.revision == revision);
    view.toggleCaret();
    CHECK(view.type("A05"));
    caret(filterX + scene.measure.advance("A05", 12));
    view.toggleCaret();
    CHECK(press(view, w, Act::edit, size_t(Field::width)) == StudioAction::edit);
    blurred();
    Text editError;
    CHECK(view.commit(w, view.editValue, editError) && editError.empty());
    press(view, w, Act::search);
    caret(filterX + scene.measure.advance("A05", 12));
    CHECK(scene.field == Field::none && scene.searching && scene.query == "A05");
    view.key(w, 27, false);
    for (unsigned key : {'F', 'K'}) {
        press(view, w, Act::toggleRail);
        press(view, w, Act::exports);
        CHECK(scene.railClosed && scene.menu == Act::exports);
        scene.build(w);
        CHECK(std::ranges::count(scene.targets, Act::search, &Target::act) == 0);
        view.key(w, key, true);
        caret(filterX);
        CHECK(view.layout.rail.w == 244 && scene.searching && scene.menu == Act::none);
        CHECK(view.type("a05α"));
        scene.build(w);
        CHECK(scene.tree.empty());
        view.toggleCaret();
        view.key(w, 8, false);
        caret(filterX + scene.measure.advance("a05", 12));
        CHECK(scene.query == "a05" && scene.tree.size() == 1 &&
              w.results[scene.tree.front().row].device == "TFT A05");
        view.toggleCaret();
        view.key(w, key, true);
        caret(filterX + scene.measure.advance("a05", 12));
        CHECK(scene.searching && scene.query == "a05");
        view.key(w, 27, false);
        blurred();
        CHECK(!scene.searching && !view.type("ignored") && scene.query.empty() && scene.tree.size() == count);
    }
    view.key(w, 'F', true);
    CHECK(view.type("A05"));
    view.key(w, 13, false);
    blurred();
    CHECK(!scene.searching && scene.query == "A05" && w.results[view.selected].device == "TFT A05");
    press(view, w, Act::clearSearch);
    caret(filterX);
    CHECK(scene.searching && scene.query.empty() && scene.tree.size() > 1);
    CHECK(view.type("A01"));
    view.key(w, 13, false);
    CHECK(view.selected == 0);
    click(view, w, filterX, filter.y + filter.h / 2);
    CHECK(scene.searching);
    view.key(w, 27, false);
    view.openGuide();
    view.key(w, 'F', true);
    CHECK(view.guideOpen && !scene.searching);
    view.cancel();
    view.savePrompt = true;
    view.key(w, 'K', true);
    CHECK(!scene.searching);
    view.savePrompt = false;
    view.key(w, 'C', false);
    CHECK(scene.comparing);
    view.key(w, 'C', false);
    CHECK(!scene.comparing);
    press(view, w, Act::filter, 2);
    scene.build(w);
    CHECK(scene.tree.size() == 2);
    press(view, w, Act::filter, 0);
    view.key(w, 0xdb, false);
    view.key(w, 0xdd, false);
    scene.build(w);
    CHECK(view.layout.rail.w == 52 && !view.layout.inspector.w);
    view.key(w, 0xdb, false);
    view.key(w, 0xdd, false);
    press(view, w, Act::compare);
    scene.build(w);
    CHECK(scene.overlay.size() == 3 && scene.plots.size() == 2);
    const auto peer = scene.compared.front();
    for (auto& c : w.results[peer].analysis.curves)
        if (c.key == "sqrtId")
            for (auto& p : c.points) p.y *= 100;
    view.invalidate();
    scene.build(w);
    const auto legend = target(view, w, Act::legend, 1);
    view.hover(legend.x + 4, legend.y + 4);
    scene.build(w);
    CHECK(scene.overlay[1] == &w.results[peer]);
    const auto frame = scene.plots.front().frame;
    CHECK(std::ranges::any_of(
        scene.items, [](const auto& item) { return item.mark == Mark::trace && item.color >> 24 == 0x30; }));
    CHECK(!scene.traces.front().points.empty());
    for (auto p : scene.traces.front().points) CHECK(p.y >= frame.y && p.y <= frame.y + frame.h);
    press(view, w, Act::check, peer);
    scene.build(w);
    CHECK(scene.overlay.size() == 2);
    Text error;
    view.resize(1024, 680);
    for (size_t i = 0; i < w.results.size(); ++i) {
        if (i == view.selected || !canCompare(w.results[view.selected], w.results[i])) continue;
        if (std::ranges::find(scene.compared, i) == scene.compared.end()) press(view, w, Act::check, i);
    }
    scene.build(w);
    CHECK(scene.overlay.size() == 6);
    CHECK(scene.plots.size() == 2 && scene.plots[0].frame.y == scene.plots[1].frame.y);
    for (const auto& plot : scene.plots) {
        size_t names = 0;
        for (const auto& t : scene.targets) {
            if (t.act != Act::legend || t.r.x < plot.frame.x - 68 || t.r.x > plot.frame.x + plot.frame.w) continue;
            CHECK(t.r.y + t.r.h <= plot.frame.y - 8);
            CHECK(std::ranges::any_of(scene.items, [&](const Item& i) {
                return t.r.contains(i.r.x, i.r.y) && i.text == scene.overlay[t.index]->device;
            }));
            ++names;
        }
        CHECK(names >= 2 && names < 6);
        CHECK(std::ranges::any_of(scene.items, [&](const Item& i) {
            return i.r.x >= plot.frame.x - 68 && i.r.x < plot.frame.x + plot.frame.w &&
                   i.r.y + i.r.h < plot.frame.y && i.text == "+" + std::to_string(6 - names);
        }));
    }
    const auto file = pathText(data.dir / "report");
    for (auto action : {StudioAction::tsv, StudioAction::session, StudioAction::png, StudioAction::svg}) {
        error.clear();
        const auto out = action == StudioAction::session ? file + ".paramex" : file + std::to_string(int(action));
        CHECK(view.exportView(w, action, out, error));
        auto bytes = readBytes(out, error);
        CHECK(!bytes.empty() && error.empty());
        if (action == StudioAction::session) CHECK(w.matchesSavedSession(out));
        if (action == StudioAction::tsv) CHECK(bytes == view.resultsTsv(w));
        if (action == StudioAction::png) CHECK(bytes.starts_with("\x89PNG") && bytes.find("pHYs") != Text::npos);
        if (action == StudioAction::svg) CHECK(bytes.starts_with("<svg") && bytes.find("<path") != Text::npos);
        CHECK(!view.exportView(w, action, out, error) && !error.empty());
    }
    const auto subdir = data.dir / "readback";
    CHECK(fs::create_directories(subdir / "ParamEx exports"));
    error.clear();
    const auto folder = pathText(subdir);
    CHECK(writeBytes(folder + "/ParamEx exports/Lot-123.csv", "Device,Metric\nA,VT", error));
    CHECK(writeBytes(folder + "/ParamEx exports/TFT-20261215-080000-2.csv", "Device,Metric\nA,VT", error));
    CHECK(writeBytes(folder + "/ParamEx exports/TFT-20261215-080000.tsv", "Device\tMetric\nA\tVT", error));
    CHECK(writeBytes(folder + "/ParamEx exports/measurement.tsv",
                     "VG\tVD\tID\n0\t0.1\t0\n1\t0.1\t1e-6\n2\t0.1\t2e-6", error));
    Workspace readback;
    CHECK(readback.load({&folder, 1}, error) && readback.results.size() == 1);
    CHECK(readback.results[0].family == "Transfer" && readback.results[0].device == "measurement");
}

void checkPlotCases() {
    checkStudioActions();
    using namespace ui;
    checkTraceColors();
    checkInstrumentStrip();
    checkPlotFocus();
    checkPlotGeometry();
    for (bool snap : {false, true}) {
        Band b{};
        b.lo = 0;
        b.hi = 6;
        if (snap)
            for (int i = 1; i <= 5; ++i) b.samples.push_back(i);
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
        return std::any_of(scene.items.begin(), scene.items.end(),
                           [&](const Item& item) { return item.mark == Mark::text && item.text == text; });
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
                layout.header(w);
                layout.stage(w);
                const auto title = std::ranges::find(layout.items, "Threshold & Mobility", &Item::text);
                CHECK(title != layout.items.end());
                float end = width == 1024 ? title->r.x : title->r.x + title->r.w;
                for (auto name : {"|I_{D}|", "g_{m}", "Fit"}) {
                    const auto entry = std::ranges::find(layout.items, name, &Item::text);
                    CHECK(entry != layout.items.end() &&
                          std::abs(entry->r.y + entry->r.h / 2 - title->r.y - title->r.h / 2) < 24 &&
                          entry->r.x > end);
                    end = entry->r.x + entry->r.w;
                }
                const auto bound = std::ranges::find(layout.items, Mark::boundText, &Item::mark);
                CHECK(bound != layout.items.end() && (bound->r.y > title->r.y + title->r.h || bound->r.x > end));
                const auto forward = std::ranges::find(layout.targets, Act::branch, &Target::act);
                CHECK(forward != layout.targets.end());
                float left = forward->r.x;
                for (Str label : {width == 1024 ? "Fwd" : "Forward", width == 1024 ? "Bwd" : "Backward", "Dual"}) {
                    auto item = std::ranges::find(layout.items, label, &Item::text);
                    CHECK(item != layout.items.end() && item->r.x == left);
                    CHECK(item->r.w >= layout.measure.advance(label, Tokens::body, true) + 12);
                    left += item->r.w;
                }
                CHECK(std::ranges::any_of(layout.items, [&](const Item& item) {
                    return item.mark == Mark::fill && item.r.x == forward->r.x - 3 &&
                           item.r.x + item.r.w == left + 3;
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
    for (double yMin : {-1., 0., 1.})
        for (double x : {vt.lo - 1, vt.lo, vt.value, vt.hi, vt.hi + 1, missing}) {
            scene.bands.front().yLo = yMin;
            scene.preview.value = x;
            const auto live = scene.thresholdIntercept(dot->flags);
            CHECK(live.has_value() == (yMin <= 0 && x >= vt.lo && x <= vt.hi));
            if (live)
                CHECK(live->x == vt.screenX(x) && live->y >= vt.frame.y && live->y <= vt.frame.y + vt.frame.h);
        }
    scene.dragging = -1;
    scene.dragMoved = false;
    scene.items.clear();
    scene.chart(r, rect, Plot::log, "Forward");
    CHECK(hasText("|I_{D}|") && !hasText("|I_{G}|"));
    const auto& ss = scene.bands.back();
    CHECK(ss.yLo >= -12 && ss.yHi <= -3);
    for (auto& curve : r.analysis.curves) curve.branch = "Backward";
    for (auto& metric : r.analysis.metrics)
        if (metric.branch == "Forward") metric.branch = "Backward";
    scene.items.clear();
    scene.chart(r, rect, Plot::log, "Backward");
    const auto trace = std::find_if(scene.items.begin(), scene.items.end(),
                                    [](const auto& item) { return item.mark == Mark::trace; });
    CHECK(trace != scene.items.end() && trace->color == Studio::Impl::themeColors[0][accent]);
    const auto legend = std::find_if(scene.items.begin(), scene.items.end(), [](const auto& item) {
        return item.mark == Mark::text && item.text == "|I_{D}|";
    });
    CHECK(legend != scene.items.end() &&
          std::any_of(scene.items.begin(), scene.items.end(), [&](const auto& item) {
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
    CHECK(std::any_of(scene.targets.begin(), scene.targets.end(),
                      [](const Target& target) { return target.act == Act::gateStep && target.index == 72; }));
    CHECK(std::any_of(scene.items.begin(), scene.items.end(),
                      [](const Item& i) { return i.mark == Mark::clip && i.r.h > 100; }));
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
    CHECK(writeBytes(path, csv, error) && w.load({&path, 1}, error) && w.results.size() == 2);
    auto& g = w.device(0)->geometry;
    g.lengthUm = 10;
    g.widthUm = 100;
    g.ci = 20;
    w.recompute();
    Studio view;
    view.resize(1600, 900);
    const auto nextPair = target(view, w, ui::Act::nextPair);
    view.down(w, nextPair.x + 5, nextPair.y + 5);
    auto& state = StudioTestAccess::layout(view, w);
    CHECK(std::ranges::any_of(state.interactions,
                              [](const auto& i) { return i.act == ui::Act::nextPair && i.press.to; }));
    const auto forward = target(view, w, ui::Act::branch, 2);
    CHECK(view.move(w, forward.x + 5, forward.y + 5));
    state.build(w);
    const auto segment = std::ranges::find_if(
        state.interactions, [](const auto& i) { return i.act == ui::Act::branch && i.index == 2; });
    CHECK(segment != state.interactions.end() && !segment->press.to && !segment->press.value);
    view.up(w, forward.x + 5, forward.y + 5);
    view.key(w, 'B', false);
    CHECK(StudioTestAccess::layout(view, w).bands.front().branch == "Backward 2");
    view.key(w, 'A', false);
    CHECK(StudioTestAccess::layout(view, w).bands.front().branch == "Forward 2");
    const auto& r = w.results[0];
    auto pair = ui::findMetric(r, "DeltaVT", "Pair"), pair2 = ui::findMetric(r, "DeltaVT", "Pair 2");
    CHECK(pair && pair2 && std::abs(pair->value - pair2->value) > .5);
    auto expected = ui::fmt(pair2->value, 3, true);
    int pairedCells = 0;
    bool context = false;
    for (const auto& item : state.items) {
        if (item.mark != ui::Mark::text) continue;
        if (view.layout.drawer.contains(item.r.x, item.r.y) && item.text == expected) ++pairedCells;
        if (item.text == expected && view.layout.stage.contains(item.r.x, item.r.y) && item.r.y < 112)
            context = true;
    }
    CHECK(context && pairedCells == 3); // two records and one device-weighted footer
    for (size_t i = 0; i < 2; ++i) {
        auto* vt = ui::findMetric(w.results[i], "VT", "Forward");
        CHECK(vt && w.review(i, {"VT", "Forward", vt->xMin, i ? vt->xMax : vt->xMin + .01}, error));
    }
    view.invalidate();
    press(view, w, ui::Act::nextPair); // Next pair cycles back to the first.
    for (size_t i = 0; i < 2; ++i) {
        auto row = target(view, w, ui::Act::row, i);
        const auto& items = StudioTestAccess::layout(view, w).items;
        CHECK(std::any_of(items.begin(), items.end(),
                          [&](const auto& m) { return row.contains(m.r.x, m.r.y) && m.text == "Manual"; }));
        CHECK(std::ranges::any_of(
                  items,
                  [&](const auto& item) { return row.contains(item.r.x, item.r.y) && item.text == "Warn"; }) ||
              i == 1);
    }
    view.key(w, 'B', false);
    for (size_t i = 0; i < 2; ++i) {
        auto row = target(view, w, ui::Act::row, i);
        CHECK(std::none_of(state.items.begin(), state.items.end(),
                           [&](const auto& m) { return row.contains(m.r.x, m.r.y) && m.text == "Manual"; }));
    }
    press(view, w, ui::Act::branch, state.branches.size());
    StudioTestAccess::layout(view, w);
    CHECK(std::any_of(state.items.begin(), state.items.end(), [&](const auto& m) {
        return view.layout.drawer.contains(m.r.x, m.r.y) && m.text == "Backward status";
    }));
    CHECK(w.hasReview(0, "VT", "Forward") && w.hasReview(1, "VT", "Forward"));
    w.reset(0, "VT", "Forward");
    CHECK(!w.hasReview(0, "VT", "Forward") && w.hasReview(1, "VT", "Forward"));
    w.reset(1, "VT", "Forward");
    CHECK(w.device(0)->overrides.empty());

    CHECK(w.review(0, {"VT", "Backward", -8, -4}, error));
    CHECK(w.review(0, {"VT", "Backward 2", -7, -4}, error));
    const auto session = pathText(directory / "cycles.paramex");
    CHECK(w.save(session, error));
    Workspace restored;
    CHECK(restored.load({&session, 1}, error) && !restored.dirty());
    for (ui::Str branch : {"Backward", "Backward 2"}) {
        CHECK(restored.hasReview(0, "VT", branch) && !restored.hasReview(1, "VT", branch));
        const auto* vt = ui::findMetric(restored.results[0], "VT", branch);
        CHECK(vt && vt->manual && vt->xMin == (branch == "Backward" ? -8 : -7) && vt->xMax == -4);
        restored.reset(0, "VT", branch);
    }
    CHECK(restored.device(0)->overrides.empty());
}

} // namespace px::test
