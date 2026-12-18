#include "studio_fixture.h"

namespace px::test {
using namespace ui;
namespace {
bool has(const Studio::Impl& u, Act act) {
    return std::ranges::find(u.targets, act, &Target::act) != u.targets.end();
}
void caption(Workspace w) {
    Studio view;
    std::erase_if(w.results.front().analysis.curves, [](auto& c) { return c.branch != "Forward"; });
    auto forward = target(view, w, Act::branch, 0);
    for (float x : {forward.x - 2, forward.x + forward.w + 4, forward.x + 180})
        CHECK(!view.isCaptionDrag(w, x, 22));
    CHECK(view.isCaptionDrag(w, 80, 22));
    view.down(w, forward.x + 180, 22);
    CHECK(!view.hasPress());
}
void picker(Workspace w) {
    struct Slot {
        float width, left, span;
    };
    constexpr Slot slots[]{{416, 130, 136}, {720, 264, 136}, {1024, 384, 136}, {1280, 578, 164}};
    for (auto dpi : {96, 120, 144, 192})
        for (auto [width, left, span] : slots)
            for (auto n : {0, 1, 3, 101}) {
                const float scale = dpi / 96.f;
                for (bool tlm : {false, true}) {
                    Studio view;
                    view.resize(width, 800);
                    view.tlm = tlm;
                    view.selected = tlm ? w.results.size() - 1 : 1;
                    auto& a = w.results[view.selected].analysis;
                    a = {};
                    for (int i = 0; i < n; ++i) {
                        Text label = "VGS=" + std::to_string((tlm ? i : i / 2) - 10) + " V";
                        if (tlm)
                            a.tlmGates.push_back({i == n - 1 ? "Ohmic" : label, {}, {}});
                        else
                            a.curves.push_back(
                                {"Output", label + (i % 2 ? " (+VD)" : " (-VD)"), {{0, 0}, {1, 1}}});
                    }
                    auto& u = StudioTestAccess::layout(view, w);
                    CHECK(u.picker.w == (n ? span : 0));
                    CHECK(u.branches.size() == size_t(n));
                    CHECK(has(u, Act::gate) == (n > 1));
                    for (int px = int(std::ceil(left * scale)); px < (left + span) * scale; ++px) {
                        const auto x = px / scale;
                        for (const float y : {8.f, 22.f, 36 - 1 / scale}) {
                            CHECK(view.isCaptionDrag(w, x, y) == (n == 0));
                            CHECK(view.cursorAt(w, x, y) == Cursor::arrow);
                            if (n == 1) CHECK(!u.targetAt(x, y));
                        }
                    }
                    view.down(w, left + 8, 22);
                    CHECK(!view.hasPress() && u.menu == Act::none);
                    if (n <= 1) {
                        CHECK(std::ranges::none_of(u.items, [&](const Item& i) {
                            return u.picker.contains(i.r.x, i.r.y) &&
                                   (i.mark == Mark::leftChevron || i.mark == Mark::downChevron ||
                                    i.mark == Mark::rightChevron);
                        }));
                        continue;
                    }
                    auto center = target(view, w, Act::gate);
                    CHECK(center.x == left + 28 && center.w == span - 56 && center.y == 8 && center.h == 28);
                    CHECK(!u.targetAt(left + 8, 22));
                    view.hover(left + span - 8, 22);
                    u.build(w);
                    CHECK(std::ranges::any_of(
                        u.interactions, [](auto& i) { return i.act == Act::gateNext && i.hover.value > 0; }));
                    CHECK(std::ranges::none_of(u.interactions, [](auto& i) {
                        return (i.act == Act::gatePrevious || i.act == Act::gate) && i.hover.value > 0;
                    }));
                    for (int i = 1; i < n; ++i) {
                        click(view, w, left + span - 10, 22);
                        CHECK(u.gate == size_t(i));
                    }
                    u.build(w);
                    CHECK(!u.targetAt(left + span - 10, 22));
                    click(view, w, left + span - 10, 22);
                    CHECK(u.gate == size_t(n - 1));
                    click(view, w, left + 8, 22);
                    CHECK(u.gate == size_t(n - 2));
                    view.wheel(w, left + 8, 22, -60);
                    CHECK(u.gate == size_t(n - 2));
                    view.wheel(w, left + 8, 22, -60);
                    CHECK(u.gate == size_t(n - 1));
                    for (size_t i = 0;
                         i < u.targets.size() && (!u.keyboardFocus || u.focusTarget.act != Act::gate); ++i)
                        view.key(w, 9, false);
                    CHECK(u.keyboardFocus && u.focusTarget.act == Act::gate);
                    auto key = [&](unsigned vk) {
                        view.key(w, vk, false);
                        u.build(w);
                    };
                    key(36);
                    key(37);
                    CHECK(u.gate == 0);
                    key(39);
                    CHECK(u.gate == 1);
                    view.wheel(w, 0, 100, 120);
                    CHECK(u.gate == 0);
                    for (unsigned open : {13u, 32u, 40u}) {
                        key(open);
                        CHECK(u.menu == Act::gate);
                        key(35);
                        key(27);
                        CHECK(u.menu == Act::none && u.gate == 0 && u.keyboardFocus);
                    }
                    key(13);
                    view.wheel(w, left + 40, 84, -60);
                    key(27);
                    view.wheel(w, left + 8, 22, -60);
                    CHECK(u.gate == 0);
                    key(13);
                    key(35);
                    key(13);
                    CHECK(u.menu == Act::none && u.gate == size_t(n - 1));
                    key(9);
                    CHECK(u.keyboardFocus && u.focusTarget.act != Act::gate);
                    press(view, w, Act::gate);
                    u.build(w);
                    CHECK(u.menu == Act::gate);
                    CHECK(std::ranges::any_of(u.items, [&](const Item& item) {
                        return item.r.y >= 44 && item.text == branchName(u.branches.back());
                    }));
                    CHECK(u.gateList.page == std::min<size_t>(n, 12));
                    const auto active = target(view, w, Act::choice, u.gate);
                    click(view, w, active.x - 1, active.y + 12);
                    CHECK(u.menu == Act::gate);
                    if (n > 12) {
                        key(33);
                        CHECK(u.gateList.highlight == size_t(n - 13));
                        key(34);
                        CHECK(u.gateList.highlight == u.gate);
                    }
                    view.wheel(w, left + 50, 84, 120 * 101);
                    press(view, w, Act::choice, 1);
                    CHECK(u.menu == Act::none && u.gate == 1);
                    press(view, w, Act::gate);
                    key(35);
                    key(13);
                    CHECK(u.gate == size_t(n - 1));
                    press(view, w, Act::gate);
                    click(view, w, 10, 60);
                    CHECK(u.menu == Act::none && u.gate == size_t(n - 1));
                }
            }
}
void selection(Workspace w) {
    Studio view;
    view.resize(1024, 680);
    press(view, w, Act::ivView, 1);
    auto& u = StudioTestAccess::layout(view, w);
    CHECK(std::ranges::any_of(
        u.items, [&](const Item& i) { return i.text == "V_{GS} = −10 V" && u.picker.contains(i.r.x, i.r.y); }));
    press(view, w, Act::gate);
    view.key(w, 'F', true);
    CHECK(u.menu == Act::none && u.searching);
    view.key(w, 27, false);
    press(view, w, Act::gate);
    view.key(w, 0x70, false);
    CHECK(u.menu == Act::none && view.guideOpen);
    view.cancel();
    press(view, w, Act::gateStep, 1);
    CHECK(u.gate == 1);
    view.resize(1280, 800);
    press(view, w, Act::row, 1, 2);
    CHECK(u.gate == 2);
    view.key(w, '2', false);
    u.build(w);
    CHECK(std::ranges::any_of(u.items, [&](const Item& i) {
        return i.text == "V_{DS} = 0.1 V" && view.layout.drawer.contains(i.r.x, i.r.y);
    }));
    CHECK(press(view, w, Act::edit, size_t(Field::gateValue)) == StudioAction::edit);
    Text error;
    CHECK(view.commit(w, "4.5", error) && u.gate == 3);
    press(view, w, Act::gateNext);
    CHECK(press(view, w, Act::edit, size_t(Field::gateValue)) == StudioAction::edit);
    CHECK(view.editValue == "5");
    view.cancel();
}
void drainLabels() {
    CHECK(branchName("VDS=-0.1000100 V") == "V_{DS} = −0.1000100 V");
    Workspace w;
    constexpr Str voltages[]{"0.1", "0.10001", "0.10002"};
    for (auto v : voltages) {
        auto& group = w.results.emplace_back();
        group.family = "TLM";
        group.substrate = "Array " + std::to_string(w.results.size());
        group.analysis.tlmGates.push_back({"VGS=1 V", {}, "VDS=" + Text(v) + " V"});
    }
    Studio view;
    view.resize(1280, 900);
    for (size_t i = 0; i < std::size(voltages); ++i) {
        const auto row = target(view, w, Act::row, i);
        press(view, w, Act::row, i);
        const auto& items = StudioTestAccess::layout(view, w).items;
        const auto expected = "V_{DS} = " + Text(voltages[i]) + " V";
        for (auto area : {row, view.layout.bar})
            CHECK(std::ranges::any_of(items, [&](const Item& item) {
                return area.contains(item.r.x, item.r.y) && item.text == expected;
            }));
    }
}
void failedTlmMember(Workspace w) {
    auto it = std::ranges::find_if(w.results, [](const Result& r) { return r.source.ends_with("B05.csv"); });
    CHECK(it != w.results.end() && it->analysis.metrics.empty() && !it->analysis.diagnostics.empty());
    it->family = "Transfer";
    const size_t member = size_t(it - w.results.begin());
    Studio view;
    view.key(w, '2', false);
    press(view, w, Act::member, member);
    auto& u = StudioTestAccess::layout(view, w);
    CHECK(view.tlm && view.selected == member);
    CHECK(view.isCaptionDrag(w, 870, 22) && view.isCaptionDrag(w, 460, 22));
    CHECK(std::ranges::none_of(u.items, [&](const Item& item) {
        return view.layout.bar.contains(item.r.x, item.r.y) && (item.text == "Compare" || item.text == "Forward");
    }));
    // A rejected analysis may still have measured samples.
    it->analysis.curves = w.results.front().analysis.curves;
    CHECK(canCompare(*it, w.results.front()));
    view.invalidate();
    view.key(w, 'C', false);
    view.key(w, 'B', false);
    u.build(w);
    CHECK(!u.compareEnabled && !u.comparing && !has(u, Act::compare) && !has(u, Act::branch));
    CHECK(!u.branchIndex && !has(u, Act::regime));
}
void gateMidpoints() {
    Workspace w;
    auto& group = w.results.emplace_back();
    group.family = "TLM";
    group.analysis.tlmGates = {{"VGS=0.1 V", {}, {}}, {"VGS=0.3 V", {}, {}}, {"VGS=0.5 V", {}, {}}};
    Studio view;
    auto& u = StudioTestAccess::layout(view, w);
    auto enter = [&](Str input, size_t expected) {
        CHECK(press(view, w, Act::edit, size_t(Field::gateValue)) == StudioAction::edit);
        Text error;
        CHECK(view.commit(w, input, error) && u.gate == expected);
    };
    enter("0.3", 1);
    enter("0.2", 0);
    enter("0.2001", 1);
    enter("0.1999", 0);
    enter(number(std::nextafter(.2, .3)), 1);
    enter(number(std::nextafter(.2, .1)), 0);
    enter("0.5", 2);
    enter("0.4", 1);
    enter("0.1", 0);
    enter("1", 2);
    enter("-1", 0);
    group.analysis.tlmGates = {{"VGS=-0.4 V", {}, {}}, {"VGS=-0.2 V", {}, {}}};
    view.invalidate();
    enter("-0.3", 0);
    enter(number(std::nextafter(-.3, 0.)), 1);
    enter(number(std::nextafter(-.3, -1.)), 0);
}
void compare(Workspace w) {
    Studio view;
    auto& u = StudioTestAccess::layout(view, w);
    press(view, w, Act::compare);
    press(view, w, Act::ivView, 1);
    u.build(w);
    CHECK(!u.comparing && u.compared.empty() && !has(u, Act::compare));
    view.key(w, 'C', false);
    u.build(w);
    CHECK(!u.comparing && u.overlay.size() == 1 && has(u, Act::gateStep));
    press(view, w, Act::ivView, 0);
    CHECK(view.selected == 0 && !u.comparing);
    press(view, w, Act::compare);
    view.key(w, '2', false);
    view.key(w, 'C', false);
    u.build(w);
    CHECK(!has(u, Act::compare) && !u.comparing && u.compared.empty());
    view.key(w, '1', false);
    auto button = target(view, w, Act::compare);
    CHECK(view.selected == 0 && !u.comparing && u.overlay.size() == 1);
    auto secondSweep = w.results.at(2);
    secondSweep.sweep = "Another sweep";
    w.results.insert(w.results.begin() + 3, secondSweep);
    view.invalidate();
    press(view, w, Act::compare);
    u.build(w);
    CHECK(u.overlay.size() == 3 && !sameDevice(*u.overlay[1], *u.overlay[2]));
    press(view, w, Act::check, 3);
    u.build(w);
    CHECK(u.overlay.size() == 3 && u.overlay[1] == &w.results[3]);
    w.results.resize(3);
    w.results.back().excluded = true;
    w.results.push_back(w.results.front());
    auto& empty = w.results.emplace_back();
    empty.family = "Transfer";
    empty.device = "No finite points";
    empty.analysis.curves.push_back({"Id", "Forward", {{0, missing}, {missing, 1}}});
    view.invalidate();
    view.key(w, 'C', false);
    u.build(w);
    CHECK(!u.comparing && !has(u, Act::compare));
    CHECK(!view.isCaptionDrag(w, button.x + 4, 22));
    view.down(w, button.x + 4, 22);
    CHECK(!view.hasPress());
    CHECK(std::ranges::any_of(u.items,
                              [&](const Item& i) { return i.text == "Compare" && i.color == u.colors[muted]; }));
}
void occlusion(Workspace w) {
    Studio view;
    auto cell = target(view, w, Act::edit, size_t(Field::width));
    auto& u = StudioTestAccess::layout(view, w);
    const auto row = target(view, w, Act::row, 2);
    view.openGuide();
    u.build(w);
    view.animationsEnabled = true;
    view.cancel();
    u.build(w);
    CHECK(u.guideBox.contains(cell.x, cell.y));
    CHECK(click(view, w, cell.x + 4, cell.y + 4) == StudioAction::none);
    CHECK(u.field == Field::none);
    for (double t : {0., 16., 40., 80., 160., 180.}) {
        view.advanceAnimations(t);
        u.build(w);
        if (t < 180) {
            const float x = std::max(960.f, u.guideBox.x);
            CHECK(!view.contextAt(w, x, row.y + 1));
            CHECK(view.cursorAt(w, x, cell.y + 4) == Cursor::arrow);
            CHECK(!u.targetAt(x, cell.y + 4));
            view.wheel(w, x, row.y + 1, -120);
            CHECK(!u.tableScroll);
        }
    }
    CHECK(view.cursorAt(w, cell.x + 4, cell.y + 4) == Cursor::ibeam);
    view.openGuide();
    auto theme = target(view, w, Act::theme);
    click(view, w, theme.x + 3, theme.y + 3);
    CHECK(!view.guideOpen && !view.dark);
    press(view, w, Act::ivView, 1);
    view.openGuide();
    u.build(w);
    click(view, w, u.picker.x + u.picker.w - 10, 22);
    CHECK(!view.guideOpen && !u.gate && u.menu == Act::none);
}
void immovable(Workspace w) {
    Studio view;
    view.selected = 1;
    auto& u = StudioTestAccess::layout(view, w);
    const auto b = u.bands.front();
    for (bool failed : {true, false}) {
        for (auto& m : w.results[1].analysis.metrics)
            if (m.key == b.metric && m.branch == b.branch) {
                m.xMin = failed ? missing : b.samples.front();
                m.xMax = failed ? missing : b.samples.back();
            }
        view.invalidate();
        u.build(w);
        const auto& band = u.bands.front();
        const float y = band.frame.y + 10, x = band.screenX((band.left + band.right) / 2);
        CHECK(view.cursorAt(w, x, y) == Cursor::cross);
        view.down(w, x, y);
        CHECK(!u.manipulating());
        view.up(w, x, y);
        CHECK(view.cursorAt(w, band.screenX(band.left), y) == Cursor::sizeWE);
    }
}
void numbers(Workspace w) {
    Studio view;
    auto bound = target(view, w, Act::bound, 0);
    auto& u = StudioTestAccess::layout(view, w);
    CHECK(view.cursorAt(w, bound.x + 4, bound.y + 4) == Cursor::ibeam);
    view.hover(bound.x + 4, bound.y + 4);
    u.build(w);
    CHECK(std::ranges::any_of(u.items, [&](const Item& i) {
        return i.mark == Mark::elevation && i.r.x == bound.x && i.r.w == bound.w;
    }));
    auto chip = u.bands.front().chip;
    view.hover(chip.x + chip.w - 5, chip.y + 5);
    u.build(w);
    CHECK(std::ranges::none_of(
        u.items, [&](const Item& i) { return i.mark == Mark::elevation && chip.contains(i.r.x, i.r.y); }));
}
void gutter(Workspace w) {
    Studio view;
    auto& u = StudioTestAccess::layout(view, w);
    auto& b = u.bands.front();
    for (auto& m : w.results[0].analysis.metrics)
        if (m.key == b.metric && m.branch == b.branch) m.xMin = b.lo;
    view.invalidate();
    u.build(w);
    const auto x = b.frame.x, y = b.frame.y + 20;
    CHECK(view.cursorAt(w, x - 4, y) == Cursor::sizeWE);
    CHECK(view.hover(x - 4, y));
    u.build(w);
    CHECK(u.handleHeat.front().value == 1);
    CHECK(view.hover(x - 12, y));
    u.build(w);
    CHECK(!u.handleHeat.front().value);
}
void rowHover(Workspace w) {
    Studio view;
    auto out = target(view, w, Act::member, 1);
    CHECK(view.hover(out.x + 14, out.y + 28));
    auto& u = StudioTestAccess::layout(view, w);
    CHECK(has(u, Act::remove));
    view.hover(-1, -1);
    auto row = target(view, w, Act::device, 2);
    view.animationsEnabled = true;
    view.key(w, 0xdb, false);
    u.build(w);
    view.advanceAnimations(60);
    view.hover(180, row.y + 4);
    u.build(w);
    CHECK(view.layout.rail.w < 180);
    CHECK(std::ranges::none_of(u.interactions,
                               [](auto& i) { return i.act == Act::device && i.index == 2 && i.hover.to > 0; }));
    CHECK(std::ranges::none_of(u.rowHover, [&](auto r) { return r.contains(180, row.y + 4); }));
}
void covered(Workspace w) {
    Studio view;
    view.resize(1024, 680);
    press(view, w, Act::toggleInspector);
    auto r = target(view, w, Act::row, 2);
    auto& u = StudioTestAccess::layout(view, w);
    view.hover(960, r.y + 2);
    view.invalidate();
    u.build(w);
    CHECK(std::ranges::none_of(u.items, [&](const Item& i) {
        return i.mark == Mark::fill && i.r.y == r.y && i.r.x == r.x && i.color == u.colors[raised];
    }));
}
void closing(Workspace w) {
    Studio view;
    view.resize(1024, 360);
    press(view, w, Act::toggleInspector);
    auto& u = StudioTestAccess::layout(view, w);
    const auto cell = target(view, w, Act::edit, size_t(Field::width));
    view.animationsEnabled = true;
    press(view, w, Act::toggleInspector);
    u.build(w);
    CHECK(view.cursorAt(w, cell.x + 2, cell.y + 2) == Cursor::arrow);
    CHECK(click(view, w, cell.x + 2, cell.y + 2) == StudioAction::none && !view.hasPress());
    view.wheel(w, 980, 220, -120);
    CHECK(!u.inspectorScroll);
    for (const auto& t : u.targets)
        if (view.layout.inspector.contains(t.r.x, t.r.y)) CHECK(!u.navigable(t));
}
void legendHeat(Workspace w) {
    Studio view;
    press(view, w, Act::compare);
    auto& u = StudioTestAccess::layout(view, w);
    auto pos =
        std::ranges::find_if(u.targets, [](const Target& t) { return t.act == Act::legend && t.r.x > 600; });
    CHECK(pos != u.targets.end());
    view.hover(pos->r.x + 4, pos->r.y + 4);
    view.openGuide();
    u.build(w);
    CHECK(std::ranges::none_of(u.items,
                               [](const Item& i) { return i.mark == Mark::trace && i.color >> 24 == 0x30; }));
}
void clipped(Workspace w) {
    Studio view;
    view.resize(1280, 360);
    auto& u = StudioTestAccess::layout(view, w);
    auto field = target(view, w, Act::edit, size_t(Field::width));
    press(view, w, Act::source);
    view.wheel(w, 1100, 120, -120);
    u.build(w);
    CHECK(u.inspectorScroll == 48);
    const float y = field.y - u.inspectorScroll;
    view.hover(field.x + 3, y + 12);
    view.invalidate();
    u.build(w);
    CHECK(!u.targetAt(field.x + 3, y + 12));
    CHECK(std::ranges::none_of(u.items, [&](const Item& i) {
        return i.mark == Mark::stroke && i.r.y == y && i.r.x == field.x && i.color == u.colors[gray];
    }));
}
void modifiers(Workspace w) {
    Studio view;
    auto& u = StudioTestAccess::layout(view, w);
    for (auto r : {view.handle("VT", false), view.layout.split}) {
        view.down(w, r.x + 6, r.y + 4);
        for (auto key : {16, 17, 18}) {
            view.key(w, key, key == 17);
            CHECK(u.manipulating());
        }
        view.key(w, 27, false);
        CHECK(!u.manipulating() && !view.hasPress());
        view.down(w, r.x + 6, r.y + 4);
        view.resize(u.width + 1, u.height);
        CHECK(!view.hasPress() && !u.manipulating());
        view.resize(1280, 800);
        u.build(w);
    }
}
void held(Workspace w) {
    Studio view;
    auto& u = StudioTestAccess::layout(view, w);
    const auto frame = u.plots.back().frame;
    const auto x = frame.x + 16, y = frame.y + 16;
    view.down(w, x, y);
    CHECK(view.hasPress());
    CHECK(view.move(w, x + 1, y + 1));
    auto theme = target(view, w, Act::theme);
    CHECK(view.move(w, theme.x + 5, theme.y + 5));
    view.invalidate();
    u.build(w);
    CHECK(std::ranges::none_of(u.interactions, [](auto& i) { return i.press.value > 0; }));
    view.up(w, x, y);
    auto guide = target(view, w, Act::guide);
    view.down(w, theme.x + 5, theme.y + 5);
    u.build(w);
    CHECK(std::ranges::any_of(u.interactions, [](auto& i) { return i.act == Act::theme && i.press.value > 0; }));
    view.move(w, guide.x + 5, guide.y + 5);
    view.invalidate();
    u.build(w);
    CHECK(std::ranges::none_of(u.interactions, [](auto& i) { return i.press.value > 0; }));
    view.up(w, guide.x + 5, guide.y + 5);
    CHECK(!view.guideOpen && !view.hasPress());
}
void position(Workspace w) {
    Studio view;
    auto& u = StudioTestAccess::layout(view, w);
    view.hover(50, 200);
    view.wheel(w, 1100, 200, -120);
    u.build(w);
    CHECK(u.pointerX == 1100 && u.pointerY == 200);
}
void orphan(Workspace w) {
    Studio view;
    CHECK(press(view, w, Act::bound, 0) == StudioAction::edit);
    view.resize(416, 180);
    auto& u = StudioTestAccess::layout(view, w);
    CHECK(u.bands.empty() && u.field == Field::none && !view.editRect.w);
    view.resize(1280, 800);
    CHECK(press(view, w, Act::edit, size_t(Field::width)) == StudioAction::edit);
    view.resize(1280, 90);
    u.build(w);
    CHECK(u.field == Field::none && !view.editRect.w);
}
void stale(Workspace w) {
    Studio view;
    const auto search = target(view, w, Act::search);
    view.key(w, 0xdb, false);
    CHECK(view.cursorAt(w, search.x + 10, search.y + 10) != Cursor::ibeam);
}
} // namespace
void checkPointer(const Workspace& fixture) {
    caption(fixture);
    picker(fixture);
    selection(fixture);
    drainLabels();
    failedTlmMember(fixture);
    gateMidpoints();
    compare(fixture);
    occlusion(fixture);
    immovable(fixture);
    numbers(fixture);
    gutter(fixture);
    rowHover(fixture);
    covered(fixture);
    closing(fixture);
    legendHeat(fixture);
    clipped(fixture);
    modifiers(fixture);
    held(fixture);
    position(fixture);
    orphan(fixture);
    stale(fixture);
}
} // namespace px::test
