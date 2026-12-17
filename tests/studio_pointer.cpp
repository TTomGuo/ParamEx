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
    for (float x : {forward.x - 2, forward.x + forward.w + 4, forward.x + 180}) CHECK(!view.isCaptionDrag(x, 22));
    CHECK(view.isCaptionDrag(80, 22));
}
void picker(Workspace w) {
    for (auto dpi : {96, 120, 144, 192})
        for (auto width : {720.f, 1280.f})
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
                        Text label = "VGS=" + std::to_string(i - 10) + " V";
                        if (tlm)
                            a.tlmGates.push_back({i == n - 1 ? "Ohmic" : label, {}, {}});
                        else
                            a.curves.push_back(
                                {"Output", label + (i % 2 ? " (+VD)" : " (-VD)"), {{0, 0}, {1, 1}}});
                    }
                    auto& u = StudioTestAccess::layout(view, w);
                    const float left = (width < 1024 ? 120 : (width - 412) / 2) + 144,
                                span = width < 1024 ? 136.f : 164.f;
                    CHECK(u.branches.size() == size_t(n));
                    CHECK(has(u, Act::gate) == (n > 1));
                    for (int px = int(std::ceil(left * scale)); px < (left + span) * scale; ++px) {
                        const auto x = px / scale;
                        CHECK(view.isCaptionDrag(x, 22) == (n == 0));
                        CHECK(view.cursorAt(x, 22) == Cursor::arrow);
                        if (n == 1) CHECK(!u.targetAt(x, 22));
                    }
                    if (n <= 1) continue;
                    auto center = target(view, w, Act::gate);
                    CHECK(center.x == left + 28 && center.w == span - 56 && center.y == 8 && center.h == 28);
                    CHECK(!u.targetAt(left + 8, 22));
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
    press(view, w, Act::ivView, 1);
    auto& u = StudioTestAccess::layout(view, w);
    press(view, w, Act::gateStep, 1);
    CHECK(u.gate == 1);
    press(view, w, Act::row, 1, 2);
    CHECK(u.gate == 2);
    view.key(w, '2', false);
    CHECK(press(view, w, Act::edit, size_t(Field::gateValue)) == StudioAction::edit);
    Text error;
    CHECK(view.commit(w, "4.5", error) && u.gate == 3);
    press(view, w, Act::gateNext);
    CHECK(press(view, w, Act::edit, size_t(Field::gateValue)) == StudioAction::edit);
    CHECK(view.editValue == "5");
    view.cancel();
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
    press(view, w, Act::compare);
    view.key(w, '2', false);
    view.key(w, 'C', false);
    u.build(w);
    CHECK(!has(u, Act::compare) && !u.comparing && u.compared.empty());
    view.key(w, '1', false);
    auto button = target(view, w, Act::compare);
    w.results.resize(2);
    w.results.push_back(w.results.front());
    view.invalidate();
    view.key(w, 'C', false);
    u.build(w);
    CHECK(!u.comparing && !has(u, Act::compare));
    CHECK(!view.isCaptionDrag(button.x + 4, 22));
    CHECK(std::ranges::any_of(u.items,
                              [&](const Item& i) { return i.text == "Compare" && i.color == u.colors[gray]; }));
}
} // namespace
void checkPointer(const Workspace& fixture) {
    caption(fixture);
    picker(fixture);
    selection(fixture);
    compare(fixture);
}
} // namespace px::test
