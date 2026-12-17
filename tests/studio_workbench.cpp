#include "studio_fixture.h"
#include "app/entry.h"
#include "ui/guide_latex.h"
#include "core/version.h"
#include <dwrite.h>
#include <wrl/client.h>

#undef small // Windows RPC macro collides with Tokens::small.

namespace px::test {
namespace {
void layoutChecks(const StudioLayout& l) {
    if (!l.drawer.h) {
        CHECK(l.bar.h == 44 && l.rail.w == 244 && l.stage.x == 244 && l.stage.y == 44);
        CHECK(l.rail.y == 44 && l.rail.h == l.stage.h && !l.inspector.h);
        return;
    }
    const bool overlay = l.inspector.x < l.stage.x + l.stage.w;
    const StudioRect zones[] = {l.bar, l.rail, l.stage, l.inspector, l.drawer, l.split};
    for (size_t i = 0; i < std::size(zones); ++i) {
        CHECK((i == 1 || i == 3 ? zones[i].w >= 0 : zones[i].w > 0) &&
              (i >= 3 ? zones[i].h >= 0 : zones[i].h > 0));
        for (size_t j = 0; j < i; ++j)
            if (!overlay || (i != 3 && j != 3)) CHECK(separate(zones[i], zones[j]));
    }
    CHECK(l.bar.h == 44 && l.rail.x == 0 && l.rail.y == 44);
    CHECK(l.stage.x == l.rail.x + l.rail.w && l.stage.y == l.bar.h);
    CHECK(l.rail.w == 244 && (l.inspector.w == 268 || !l.inspector.w) && l.stage.w == l.drawer.w);
    CHECK(l.inspector.y == l.rail.y && l.inspector.x + (overlay ? l.inspector.w : 0) == l.stage.x + l.stage.w &&
          l.drawer.y == l.stage.y + l.stage.h + l.split.h);
    CHECK(l.drawer.y + l.drawer.h == l.inspector.y + l.inspector.h);
}

void tabularFigures(DirectWriteMeasurer& fonts) {
    Microsoft::WRL::ComPtr<IDWriteTextLayout> held = fonts.layout("cache", 12, false).layout;
    CHECK(held && held.Get() == fonts.layout("cache", 12, false).layout);
    CHECK(held.Get() != fonts.layout("cache", 13, false).layout);
    CHECK(held.Get() != fonts.layout("cache", 12, true).layout);
    fonts.reset();
    CHECK(held.Get() != fonts.layout("cache", 12, false).layout);
    for (bool semibold : {false, true}) {
        auto measured = fonts.layout("0123456789", 12, semibold);
        CHECK(measured.layout);
        CHECK(measured.layout->GetFontWeight() ==
              (semibold ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL));
        Microsoft::WRL::ComPtr<IDWriteTypography> typography;
        DWRITE_TEXT_RANGE applied{};
        CHECK(SUCCEEDED(measured.layout->GetTypography(9, &typography, &applied)) && typography);
        CHECK(applied.startPosition == 0 && applied.length == 10 && typography->GetFontFeatureCount() == 1);
        DWRITE_FONT_FEATURE feature{};
        CHECK(SUCCEEDED(typography->GetFontFeature(0, &feature)));
        CHECK(feature.nameTag == DWRITE_FONT_FEATURE_TAG_TABULAR_FIGURES && feature.parameter == 1);
        DWRITE_CLUSTER_METRICS digits[10]{};
        UINT32 count = 0;
        CHECK(SUCCEEDED(measured.layout->GetClusterMetrics(digits, 10, &count)) && count == 10);
        for (const auto& digit : digits) CHECK(std::abs(digit.width - digits[0].width) < .01f);
        CHECK(std::abs(fonts.layout("W", 12, semibold).advance - fonts.layout("i", 12, semibold).advance) > .5);
    }
}
float textWidth(DirectWriteMeasurer& fonts, const ui::Item& item) {
    ui::Str value = item.text;
    double advance = 0;
    const bool bold = (item.flags & 1) != 0;
    while (!value.empty()) {
        const auto pos = value.find_first_of("_^");
        auto plain = value.substr(0, pos);
        if (!plain.empty()) advance += fonts.layout(plain, item.size, bold).advance;
        if (pos == value.npos) break;
        CHECK(pos + 1 < value.size() && value[pos + 1] == '{');
        const auto end = value.find('}', pos);
        CHECK(end != value.npos);
        auto script = value.substr(pos + 2, end - pos - 2);
        advance += fonts.layout(script, item.size * .75f, bold).advance;
        value.remove_prefix(end + 1);
    }
    return float(advance);
}
bool containsRect(const StudioRect& outer, const StudioRect& inner) {
    return outer.contains(inner.x, inner.y) && inner.x + inner.w <= outer.x + outer.w + .01f &&
           inner.y + inner.h <= outer.y + outer.h + .01f;
}
void checkSessionPill(Workspace& document) {
    using namespace ui;
    Studio view;
    for (float width : {1024.f, 1280.f, 1920.f, 3840.f}) {
        view.resize(width, 680);
        const auto check = [&](Workspace& w, Str expected) {
            view.invalidate();
            auto& scene = StudioTestAccess::layout(view, w);
            const auto save = target(view, w, Act::save);
            const auto label = std::ranges::find_if(scene.items, [&](const Item& item) {
                return item.mark == Mark::text && item.r.x == save.x && item.r.y < 44;
            });
            CHECK(label != scene.items.end() && label->r.x + label->r.w < target(view, w, Act::theme).x);
            CHECK(scene.measure.advance(label->text, label->size) <= label->r.w);
            if (width >= 1280) CHECK(label->text.starts_with(expected) || label->text.find("…") != Text::npos);
        };
        view.sessionName.clear();
        check(document, "Unsaved");
        for (Str name : {"Lot 07.paramex", "Long_Session_Name_2026_Experiment.paramex"}) {
            view.sessionName = name;
            check(document, name);
        }
        for (size_t count : {30u, 60u, 120u, 240u}) {
            view.sessionName = "測定_" + Text(count, 'W') + ".paramex";
            check(document, view.sessionName);
        }
    }
}
void checkCompactButton(Studio& view, Workspace& w, ui::R r, ui::Act act, ui::Str title,
                        ui::Mark chevron = ui::Mark::text, bool expanded = false) {
    using namespace ui;
    const auto sameBounds = [&](R other) { return containsRect(r, other) && containsRect(other, r); };
    view.hover(-1, -1);
    for (bool hovered : {false, true}) {
        CHECK(view.hover(hovered ? r.x + r.w / 2 : -1, hovered ? r.y + r.h / 2 : -1) ==
              (hovered && act != Act::none));
        const auto& scene = StudioTestAccess::layout(view, w);
        const bool over = hovered && act != Act::none;
        const auto* palette = scene.colors;
        const Color ink = act == Act::none ? palette[gray] : palette[over || expanded ? shade : primary];
        const auto hasPlate = [&](Mark mark, Color color) {
            return std::ranges::any_of(scene.items, [&](const auto& item) {
                return item.mark == mark && item.color == color && item.size == Tokens::control &&
                       sameBounds(item.r);
            });
        };
        CHECK(hasPlate(Mark::fill, palette[act == Act::none ? mat : over ? selectedFill : surface]));
        CHECK(hasPlate(Mark::stroke, palette[edge]));
        const auto label = std::ranges::find_if(scene.items, [&](const Item& item) {
            return item.mark == Mark::text && item.text == title && containsRect(r, item.r);
        });
        CHECK(label != scene.items.end() && label->color == ink && label->size == Tokens::small &&
              label->flags == 5);
        CHECK(textWidth(view.measurer(), *label) <= label->r.w + .01f);
        CHECK(std::abs(label->r.y + label->r.h / 2 - (r.y + r.h / 2)) < .01f);
        if (chevron != Mark::text) {
            const auto glyph = std::ranges::find_if(
                scene.items, [&](const Item& item) { return item.mark == chevron && containsRect(r, item.r); });
            CHECK(glyph != scene.items.end() && glyph->color == ink && label->r.x + label->r.w <= glyph->r.x);
        }
        size_t hits = 0;
        for (const auto& t : scene.targets) {
            if (t.act == act && sameBounds(t.r))
                ++hits;
            else
                CHECK(separate(r, t.r));
        }
        CHECK(hits == (act == Act::none ? 0u : 1u));
    }
    view.hover(-1, -1);
}
void checkActionButtons(Workspace w) {
    using namespace ui;
    Studio view;
    Workspace empty;
    view.resize(1024, 680);
    const auto button = [&](Act act, Str title, R panel, float height, Mark chevron = Mark::text,
                            bool expanded = false) {
        const auto r = target(view, w, act);
        CHECK(containsRect(panel, r) && r.h == height);
        checkCompactButton(view, w, r, act, title, chevron, expanded);
        return r;
    };
    auto& scene = StudioTestAccess::layout(view, w);
    CHECK(view.layout.rail.w == 244);
    const auto open = button(Act::open, "Open Lot", view.layout.rail, 28, Mark::downChevron);
    CHECK(open.y + open.h == view.layout.rail.y + view.layout.rail.h - 8);
    view.invalidate();
    StudioTestAccess::layout(view, empty);
    CHECK(view.layout.rail.w == 244 && view.layout.stage.w == 780);
    CHECK(std::ranges::none_of(scene.items,
                               [&](const Item& item) { return item.text == "Clear" || item.text == "Open"; }));
    CHECK(std::ranges::none_of(scene.targets, [&](const Target& item) { return !separate(item.r, open); }));
    view.invalidate();
    press(view, w, Act::toggleInspector);
    StudioTestAccess::layout(view, w);
    const auto dock = view.layout.inspector;
    const auto wl = target(view, w, Act::apply), ci = target(view, w, Act::applyLotCi);
    const auto grid = target(view, w, Act::edit, size_t(Field::ci));
    size_t bounds = 0;
    R firstBound;
    for (const auto& t : scene.targets) {
        if (t.act != Act::bound || !dock.contains(t.r.x, t.r.y)) continue;
        CHECK(t.r.w == (grid.w - 20) / 2 && t.r.h == 28);
        CHECK(t.r.x == grid.x + (t.index % 2) * (t.r.w + 20));
        CHECK(!t.suffix && containsRect(t.r, t.editorRect()));
        for (Str value : {"−12.50", "−100.0", "-12.50", "-100.0"})
            CHECK(scene.measure.advance(value, 12, true) <= t.editorRect().w);
        if (!bounds) firstBound = t.r;
        ++bounds;
    }
    CHECK(bounds == 4);
    CHECK(click(view, w, firstBound.x + firstBound.w - 12, firstBound.y + 15) == StudioAction::edit);
    CHECK(view.editRect.x == firstBound.x + 8 && view.editValue.find('V') == Text::npos);
    CHECK(view.editRect.x + view.editRect.w == firstBound.x + firstBound.w - 4);
    scene.build(w);
    CHECK(std::ranges::any_of(scene.items, [&](const Item& item) {
        return item.text == "V_{TH} / µ (V)" && item.r.x + item.r.w < firstBound.x &&
               firstBound.contains(firstBound.x, item.r.y) && separate(item.r, view.editRect);
    }));
    view.cancel();
    CHECK(containsRect(dock, wl) && containsRect(dock, ci) && separate(wl, ci));
    const auto regime = [&] { return w.device(view.selected)->geometry.regime; };
    CHECK(regime() == Regime::auto_);
    constexpr Str labels[]{"Auto", "Lin", "Sat"};
    constexpr Regime values[]{Regime::auto_, Regime::lin, Regime::sat};
    for (size_t i : {1, 2, 0}) {
        const auto tab = target(view, w, Act::regime, i);
        CHECK(containsRect(dock, tab) && tab.x == grid.x + i * 52 && tab.w == 52 && tab.h == 28);
        CHECK(tab.y + 35 == firstBound.y && view.cursorAt(tab.x + 1, tab.y + 1) == Cursor::arrow);
        CHECK(std::ranges::any_of(scene.items, [&](const Item& item) {
            return item.mark == Mark::text && item.text == labels[i] && containsRect(tab, item.r);
        }));
        press(view, w, Act::regime, i);
        scene.build(w);
        CHECK(scene.menu == Act::none && regime() == values[i]);
        CHECK(std::ranges::any_of(scene.items, [&](const Item& item) {
            return item.mark == Mark::fill && item.color == scene.colors[selection] && item.r.x == tab.x + 2 &&
                   item.r.y == tab.y + 2 && item.r.w == tab.w - 4 && item.r.h == tab.h - 4;
        }));
    }
    for (size_t i = 0; i < scene.targets.size(); ++i) {
        view.key(w, 9, false);
        if (scene.focusTarget.act == Act::regime) break;
    }
    CHECK(scene.keyboardFocus && scene.focusTarget.act == Act::regime && scene.focusTarget.index == 0);
    view.key(w, 37, false);
    CHECK(regime() == Regime::sat);
    view.key(w, 39, false);
    CHECK(regime() == Regime::auto_);
    view.key(w, 9, false);
    view.key(w, 13, false);
    CHECK(regime() == Regime::lin);
    view.key(w, 9, false, true);
    view.key(w, 32, false);
    CHECK(regime() == Regime::auto_ && scene.menu == Act::none);
    view.cancel();
    Text error;
    CHECK(w.setExcluded(view.selected, true, error));
    view.invalidate();
    StudioTestAccess::layout(view, w);
    const auto tag = std::ranges::find(scene.items, "Out", &Item::text);
    const auto excluded = std::ranges::find(scene.items, "Excluded", &Item::text);
    CHECK(tag != scene.items.end() && excluded != scene.items.end() && excluded->r.x + excluded->r.w < tag->r.x);
    CHECK(std::ranges::count(scene.items, "Excluded", &Item::text) == 3);
    CHECK(std::ranges::count(scene.items, "Overall (n = 5)", &Item::text) == 1);
    CHECK(w.setExcluded(view.selected, false, error));
    view.invalidate();
    CHECK(containsRect(dock, target(view, w, Act::source)));
    press(view, w, Act::source);
    StudioTestAccess::layout(view, w);
    CHECK(scene.stackOpen);
    button(Act::addLayer, "+ Add layer", view.layout.inspector, 24);
    press(view, w, Act::source);

    press(view, w, Act::toggleInspector);
    const size_t row = view.selected;
    const auto* fit = findMetric(w.results[row], "VT", "Forward");
    CHECK(fit && w.review(row, {"VT", "Forward", fit->xMin, fit->xMax}, error));
    auto& curves = w.results[row].analysis.curves;
    const auto firstPair = curves;
    for (auto c : firstPair) {
        if (c.branch != "Forward" && c.branch != "Backward") continue;
        c.branch += " 2";
        curves.push_back(std::move(c));
    }
    view.invalidate();
    StudioTestAccess::layout(view, w);
    const auto stage = view.layout.stage;
    const R plotHeader{stage.x, stage.y + 34 + 8, stage.w / 2, 74};
    const auto reset = button(Act::reset, "Reset", plotHeader, 24);
    const auto upperBound = target(view, w, Act::bound, 1);
    CHECK(upperBound.y == reset.y + 2 && upperBound.x + upperBound.w < reset.x);
    view.readOnly = true;
    view.invalidate();
    StudioTestAccess::layout(view, w);
    checkCompactButton(view, w, reset, Act::none, "Reset");
    view.readOnly = false;
    view.invalidate();
    const R context = view.layout.bar;
    for (auto [index, title] : {std::pair{size_t{2}, "Pair 1"}, {size_t{0}, "Pair 2"}}) {
        const auto pair = target(view, w, Act::branch, index);
        CHECK(containsRect(context, pair) && pair.h == Tokens::controlH && pair.y == context.y + 8);
        CHECK(pair.x + pair.w + 8 <= target(view, w, Act::compare).x);
        checkCompactButton(view, w, pair, Act::branch, title, Mark::rightChevron);
        press(view, w, Act::branch, index);
    }

    press(view, w, Act::guide);
    for (auto [state, title] : {std::pair{UpdateView::idle, "Check for updates"},
                                {UpdateView::checking, "Checking…"},
                                {UpdateView::current, "Up to date"},
                                {UpdateView::failed, "Check failed · Retry"},
                                {UpdateView::notWritable, "App folder read-only · Retry"},
                                {UpdateView::idle, "Restart to v3.0.0"}}) {
        if (Str(title).starts_with("Restart")) view.updateVersion = "3.0.0";
        view.updateState = state;
        view.invalidate();
        StudioTestAccess::layout(view, w);
        const R close = scene.guideClose();
        const R update{scene.guideBox.x + scene.guideBox.w - 192, scene.height - 39, 164, 30};
        const Act act = !view.updateVersion.empty()     ? Act::restartUpdate
                        : state == UpdateView::checking ? Act::none
                                                        : Act::checkUpdate;
        CHECK(containsRect(scene.guideBox, update) && separate(update, close) && update.h == 30);
        checkCompactButton(view, w, update, act, title);
    }
}
void checkScene(Studio& view, Workspace& w) {
    using namespace ui;
    auto& scene = StudioTestAccess::layout(view, w);
    const auto dock = view.layout.inspector;
    const auto panel = std::ranges::find_if(scene.items, [&](const Item& i) {
        return i.mark == Mark::fill && i.r.x == dock.x && i.r.h == dock.h && i.color == scene.colors[surface];
    });
    if (!w.results.empty() && !w.results[view.selected].source.empty()) {
        const auto footer = target(view, w, Act::exclude);
        CHECK(footer.x == scene.width - 254 && footer.y == scene.height - 36 && footer.w == 240 && footer.h == 28);
        CHECK(std::ranges::any_of(scene.items, [&](const Item& item) {
            return item.mark == Mark::line && item.r.x == dock.x && item.r.w == scene.width &&
                   item.r.y == scene.height - 43.5f && item.r.h == item.r.y && item.size == 1;
        }));
    }
    float lowest = dock.y;
    for (const auto& item : scene.items) {
        if (panel != scene.items.end() && &item >= &*panel && dock.contains(item.r.x, item.r.y) &&
            (item.mark == Mark::stroke || item.mark == Mark::rightChevron || item.mark == Mark::downChevron))
            lowest = std::max(lowest, item.r.y + item.r.h);
        if (item.mark != Mark::text) continue;
        const bool bold = (item.flags & 1) != 0;
        const auto line = scene.measure.layout(item.text, item.size, bold);
        CHECK(line.layout && line.height <= item.r.h + .01f);
        CHECK(scene.measure.advance(item.text, item.size, bold) <= item.r.w + .03f);
    }
    for (const auto& t : scene.targets) {
        if (t.act != Act::exclude && dock.contains(t.r.x, t.r.y) && !w.results[view.selected].source.empty())
            CHECK(t.r.y + t.r.h <= target(view, w, Act::exclude).y - 8);
        if (t.act == Act::edit && (t.index <= size_t(Field::ci) || t.index == size_t(Field::gateValue) ||
                                   t.index == size_t(Field::fallback)))
            CHECK(t.r.x == dock.x + 98 && t.r.w == 156 && t.r.h == 28);
        if (t.act != Act::addLayer) continue;
        const auto layerGrid = std::ranges::find_if(scene.items, [&](const Item& item) {
            return item.mark == Mark::stroke && item.r.x == t.r.x && item.r.w == 48 &&
                   item.r.y + item.r.h + 6 == t.r.y;
        });
        CHECK(containsRect(dock, t.r) && layerGrid != scene.items.end() && t.r.h == 24);
        CHECK(t.r.x == dock.x + 14 && t.r.w == dock.w - 28);
        CHECK(t.r.y + t.r.h < target(view, w, Act::exclude).y);
    }
    for (const auto& item : scene.items)
        if (item.text == "Max 4 layers") lowest = std::max(lowest, item.r.y + (item.r.h + 24) / 2);
    for (const auto& t : scene.targets) {
        const bool parameter = dock.contains(t.r.x, t.r.y);
        if (t.act != Act::workspace && !(t.act == Act::edit && parameter)) continue;
        float baseline = 0;
        size_t count = 0;
        for (const auto& item : scene.items) {
            if (parameter && panel != scene.items.end() && &item < &*panel) continue;
            if (item.mark != Mark::text || !t.r.contains(item.r.x, item.r.y)) continue;
            const float y = item.r.y + scene.measure.layout(item.text, item.size, item.flags & 1).baseline;
            CHECK(!count || std::abs(y - baseline) < .5f);
            CHECK(item.r.y + item.r.h <= t.r.y + t.r.h);
            baseline = y;
            ++count;
        }
        const bool prefix =
            t.act == Act::edit && (t.index == size_t(Field::epsilon) || t.index == size_t(Field::thickness));
        CHECK(count == 1u + prefix + (t.suffix > 0));
        if (t.suffix > 0) {
            CHECK(std::ranges::any_of(scene.items, [&](const Item& item) {
                return item.mark == Mark::text && t.r.contains(item.r.x, item.r.y) &&
                       item.color == scene.colors[muted] && item.size == 11 && item.flags == (2 << 2) &&
                       separate(item.r, t.editorRect()) && item.r.x + item.r.w == t.r.x + t.r.w - 9 &&
                       scene.measure.advance(item.text, 11) + 12 == t.suffix;
            }));
        }
    }
    if (w.results.empty())
        CHECK(dock.h == 0);
    else
        CHECK(dock.y + dock.h - lowest >= 8);
}
void checkScenes(Workspace w) {
    using namespace ui;
    Workspace empty;
    for (float width : {1024.f, 1280.f}) {
        Studio view;
        view.resize(width, width == 1024 ? 680.f : 800.f);
        checkScene(view, empty);
        view.invalidate();
        if (width == 1024) press(view, w, Act::toggleInspector);
        auto calculator = [&] {
            checkScene(view, w);
            press(view, w, Act::source);
            checkScene(view, w);
            press(view, w, Act::source);
        };
        press(view, w, Act::source);
        checkScene(view, w);
        const float oneLayer = view.layout.inspector.h;
        const auto disclosure = target(view, w, Act::source);
        CHECK(disclosure.y == target(view, w, Act::edit, size_t(Field::ci)).y + 35);
        CHECK(disclosure.y + 35 == target(view, w, Act::edit, size_t(Field::epsilon)).y);
        for (size_t n = 2; n <= 4; ++n) {
            press(view, w, Act::addLayer);
            checkScene(view, w);
            layoutChecks(view.layout);
            CHECK(view.layout.inspector.h == oneLayer);
            const auto row = target(view, w, Act::edit, size_t(Field::thickness), n - 1);
            const auto name = target(view, w, Act::edit, size_t(Field::layerLabel), n - 1);
            CHECK(press(view, w, Act::edit, size_t(Field::layerLabel), n - 1) == StudioAction::edit);
            StudioTestAccess::layout(view, w);
            CHECK(containsRect(name, view.editRect));
            Text error;
            CHECK(view.commit(w, "HfO₂−δ", error));
            CHECK(press(view, w, Act::edit, size_t(Field::layerLabel), n - 1) == StudioAction::edit);
            CHECK(view.editValue == "HfO₂−δ" && view.commit(w, "", error));
            const auto remove = target(view, w, Act::removeLayer, n - 1);
            CHECK(row.y + row.h < target(view, w, Act::applyLotCi).y);
            CHECK(target(view, w, Act::applyLotCi).y + 24 < target(view, w, Act::regime).y);
            CHECK(remove.w == 20 && remove.h == 20 && separate(row, remove));
        }
        const auto& hits = StudioTestAccess::layout(view, w).targets;
        CHECK(std::ranges::none_of(hits, [](const auto& t) { return t.act == Act::addLayer; }));
        for (size_t n = 4; n > 1; --n) press(view, w, Act::removeLayer, n - 1);
        press(view, w, Act::source);
        press(view, w, Act::ivView, 1);
        calculator(); // Output
        view.key(w, '2', false);
        checkScene(view, w); // TLM has no calculator row.
        view.key(w, '1', false);
        const auto corrupt =
            std::ranges::find_if(w.results, [](const Result& r) { return r.source.ends_with(".xlsx"); });
        CHECK(corrupt != w.results.end());
        press(view, w, Act::device, size_t(corrupt - w.results.begin()));
        calculator();
    }
}
void checkWelcome() {
    using namespace ui;
    Workspace empty;
    Studio view;
    constexpr Str notice = "Removed missing session from Recent: 測定.paramex";
    const Vector<Text> sessions{"E:/Measurements/TFT/Lot 07.paramex", "E:/Runs/B.paramex", "E:/Runs/測定.paramex",
                                "E:/Runs/D.paramex",
                                "E:/Long folder for measurements/測定/Long filename for 測定.paramex"};
    auto& state = StudioTestAccess::layout(view, empty);
    const auto find = [&](auto matches) -> const Item& {
        auto item = std::ranges::find_if(state.items, matches);
        CHECK(item != state.items.end());
        return *item;
    };
    const auto text = [&](Str title) -> const Item& {
        return find([&](const Item& item) { return item.mark == Mark::text && item.text == title; });
    };
    for (auto [width, height] : {std::pair{320.f, 680.f},
                                 {479.f, 680.f},
                                 {480.f, 680.f},
                                 {560.f, 680.f},
                                 {719.f, 680.f},
                                 {1024.f, 680.f},
                                 {1280.f, 800.f},
                                 {1920.f, 1080.f}}) {
        view.resize(width, height);
        state.stackOpen = true; // Simulate clearing the last file with the calculator open.
        for (int rows : {0, 2, 5})
            for (bool hasNotice : {false, true}) {
                view.hover(-1, -1);
                view.dragHover = false;
                view.recentSessions.assign(sessions.begin(), sessions.begin() + rows);
                view.message = hasNotice ? Text(notice) : Text{};
                view.invalidate();
                checkScene(view, empty);
                const R rail = view.layout.rail, stage = view.layout.stage;
                CHECK(!state.stackOpen && !view.layout.inspector.h && !view.layout.drawer.h);
                CHECK(separate(rail, stage) && rail.y + rail.h == height && stage.x + stage.w == width);
                if (width >= 720) layoutChecks(view.layout);
                CHECK(containsRect(rail, text("RECENT SESSIONS").r));
                CHECK(containsRect(rail, text(Text("v").append(appVersion)).r));
                CHECK(std::ranges::count(state.targets, Act::openRecent, &Target::act) == rows);
                CHECK(std::ranges::count(state.items, Mark::close, &Item::mark) == 0);
                CHECK(std::ranges::count(state.items, Mark::document, &Item::mark) == rows + 1);
                CHECK(std::ranges::none_of(state.items, [&](const Item& i) {
                    return i.mark == Mark::highlight || i.color == state.colors[selectedFill];
                }));
                if (!rows) CHECK(containsRect(rail, text("No recent sessions yet").r));
                if (hasNotice) CHECK(containsRect(stage, text(notice).r));
                for (const auto& item : state.items)
                    if (item.mark == Mark::text)
                        CHECK(containsRect(rail, item.r) || containsRect(stage, item.r) ||
                              containsRect(view.layout.bar, item.r));

                const R help = target(view, empty, Act::guide), theme = target(view, empty, Act::theme);
                CHECK(help.x == width - 182 && theme.x == width - 218 && help.y == 8 && theme.y == 8);
                CHECK(!view.isCaptionDrag(help.x + 5, 24) && view.isCaptionDrag(10, 24));
                CHECK(view.captionAt(width - 138, 22) == CaptionButton::minimize);
                CHECK(view.captionAt(width - 23, 22) == CaptionButton::close);
                const R folder = target(view, empty, Act::loadFolder), files = target(view, empty, Act::loadFiles);
                CHECK(folder.y == files.y && folder.w == files.w && folder.h == files.h &&
                      separate(folder, files));
                CHECK(folder.x + files.x + files.w == stage.x * 2 + stage.w);
                CHECK(containsRect(folder, find([](const Item& i) { return i.mark == Mark::folder; }).r));
                CHECK(containsRect(files, find([](const Item& i) { return i.mark == Mark::document; }).r));
                const R logo = find([](const Item& i) { return i.mark == Mark::tft; }).r;
                CHECK(logo.w == 46 && logo.h == 46 && logo.x * 2 + logo.w == stage.x * 2 + stage.w);
                CHECK(text("Open files…").r.y == text("Open folder…").r.y);
                const auto prompt = text("Or drop files, folders, or a .paramex session here").r;
                CHECK(prompt.y > folder.y + folder.h && text("Keyboard shortcuts").r.y > prompt.y + prompt.h);
                float bottom = text("Keyboard shortcuts").r.y;
                for (auto label : {"Open measurement folder", "Toggle theme", "Open keyboard guide"}) {
                    const auto r = text(label).r;
                    CHECK(r.x == folder.x && r.y > bottom);
                    bottom = r.y + r.h;
                }
                for (auto key : {"Ctrl+O", "T", "?"}) {
                    const auto chip = text(key).r;
                    CHECK(chip.x + chip.w == files.x + files.w && containsRect(stage, chip));
                }
                if (width == 1280) {
                    CHECK(rail.x == 0 && rail.y == 44 && rail.w == 244 && rail.h == 756);
                    CHECK(folder.x == 532 && folder.y == 364 && folder.h == 38 && files.x + files.w == 992);
                    const auto rule =
                        find([&](const Item& i) { return i.mark == Mark::line && i.r.x == folder.x; }).r;
                    CHECK(rule.y == 466.5f && rule.w == 992 && text("?").r.y + text("?").r.h / 2 + 18 == 622);
                }
                for (auto act : {Act::loadFolder, Act::loadFiles, Act::guide, Act::theme}) {
                    const auto button = target(view, empty, act);
                    CHECK(view.cursorAt(button.x + 8, button.y + 8) == Cursor::arrow);
                }
                CHECK(press(view, empty, Act::loadFiles) == StudioAction::loadFiles);
                CHECK(press(view, empty, Act::loadFolder) == StudioAction::loadFolder);
                for (int i = 0; i < rows; ++i) {
                    const R row = target(view, empty, Act::openRecent, i);
                    const R remove = target(view, empty, Act::removeRecent, i);
                    CHECK(containsRect(rail, row) && containsRect(rail, remove) && separate(row, remove) &&
                          remove.w == 20 && remove.h == 20);
                    const float y = row.y + row.h / 2;
                    CHECK(view.cursorAt(row.x + 24, y) == Cursor::arrow);
                    const auto glyphs = [&](Ink ink) {
                        state.build(empty);
                        return std::ranges::count_if(state.items, [&](const Item& item) {
                            return item.mark == Mark::close && containsRect(remove, item.r) &&
                                   item.color == state.colors[ink];
                        });
                    };
                    CHECK(view.hover(row.x + 24, y) && glyphs(muted) == 1);
                    CHECK(view.hover(remove.x + 4, y) && glyphs(primary) == 1);
                    CHECK(view.hover(-1, -1) && glyphs(muted) == 0 && glyphs(primary) == 0);
                    CHECK(press(view, empty, Act::removeRecent, i) == StudioAction::removeRecent);
                    CHECK(view.openRecentPath == sessions[i]);
                    CHECK(press(view, empty, Act::openRecent, i) == StudioAction::openRecent);
                    CHECK(view.openRecentPath == sessions[i]);
                }
                view.hover(-1, -1);
                view.dragHover = true;
                view.invalidate();
                state.build(empty);
                const auto& cue = find([](const Item& i) { return i.mark == Mark::highlight; });
                CHECK(cue.flags && cue.color == state.colors[accent] && containsRect(stage, cue.r));
                CHECK(target(view, empty, Act::loadFolder).y == folder.y);
            }
    }
    view.dragHover = false;
    view.invalidate();
    for (unsigned key : {13u, 32u}) {
        view.key(empty, 9, false);
        view.key(empty, 9, false);
        state.build(empty);
        CHECK(state.keyboardFocus && state.focusTarget.act == Act::loadFiles);
        CHECK(state.items.back().mark == Mark::highlight && state.items.back().color == state.colors[accent]);
        CHECK(view.key(empty, key, false) == StudioAction::loadFiles);
        for (int tab = 0; tab < 4; ++tab) view.key(empty, 9, false);
        view.key(empty, 9, false, true);
        state.build(empty);
        CHECK(state.keyboardFocus && state.focusTarget.act == Act::openRecent && !state.focusTarget.index);
        CHECK(state.items.back().mark == Mark::highlight && state.items.back().color == state.colors[accent]);
        CHECK(view.key(empty, key, false) == StudioAction::openRecent && view.openRecentPath == sessions.front());
    }
    view.key(empty, 0x70, false);
    CHECK(view.guideOpen && view.guideTab == 3);
    view.cancel();
    view.animationsEnabled = true;
    double now = 0;
    for (auto act : {Act::loadFolder, Act::loadFiles, Act::openRecent}) {
        const auto r = target(view, empty, act);
        const float x = r.x + 14, y = r.y + r.h / 2;
        CHECK(view.hover(x, y));
        state.build(empty);
        CHECK(view.animating());
        view.advanceAnimations(now += 200);
        state.build(empty);
        CHECK(!view.animating());
        CHECK(view.down(empty, x, y) == StudioAction::none);
        state.build(empty);
        CHECK(view.animating());
        view.advanceAnimations(now += 200);
        state.build(empty);
        CHECK(!view.animating());
        CHECK(view.up(empty, -1, -1) == StudioAction::none);
        state.build(empty);
        view.advanceAnimations(now += 200);
        state.build(empty);
        CHECK(!view.animating());
    }
}
void checkSavePrompt(Workspace w) {
    using namespace ui;
    using enum StudioAction;
    const struct {
        StudioAction action;
        float width;
        Color fill, hover;
    } buttons[]{{confirmCancel, 76, 0xffffff, 0xfafbfc},
                {confirmDiscard, 82, 0xffffff, 0xf7e8ec},
                {confirmSave, 76, 0x315ccb, 0x264ca8}};
    for (float width : {1024.f, 1280.f, 1921.f})
        for (float height : {680.f, 801.f}) {
            for (bool guide : {false, true}) {
                Studio view;
                view.resize(width, height);
                const R row = target(view, w, Act::row, 0);
                CHECK(view.contextAt(w, row.x + 4, row.y + 4));
                CHECK(view.contextAt(w, -1, -1));
                view.guideOpen = guide;
                view.updateVersion = "3.0.0";
                view.invalidate();
                auto& state = StudioTestAccess::layout(view, w);
                const R guideClose = state.guideClose();
                const auto selected = view.selected, tab = view.guideTab;
                const bool wasTlm = view.tlm;
                const int rail = state.railScroll, table = state.tableScroll;
                const float guideScroll = state.guideScroll;
                view.savePrompt = true;
                view.invalidate();
                StudioTestAccess::layout(view, w);
                const R card = state.promptBox;
                CHECK(card.w == 400 && card.h == 152 && 2 * card.x + card.w == width &&
                      2 * card.y + card.h == height);
                CHECK(state.targets.size() == std::size(buttons));
                CHECK(view.cursorAt(row.x + 4, row.y + 4) == Cursor::arrow);
                if (guide) CHECK(view.cursorAt(guideClose.x + 4, guideClose.y + 4) == Cursor::arrow);
                for (const auto& t : state.targets) CHECK(t.act == Act::confirm);
                CHECK(std::ranges::count_if(state.items, [&](const Item& i) {
                          return i.mark == Mark::fill && i.color == 0x59131925 && i.r.w == width &&
                                 i.r.h == height;
                      }) == 1);
                if (guide) {
                    const auto guideTitle = std::ranges::find(state.items, "Technical Guide", &Item::text);
                    const auto promptTitle = std::ranges::find(state.items, "Save changes?", &Item::text);
                    CHECK(guideTitle != state.items.end() && guideTitle < promptTitle &&
                          promptTitle != state.items.end());
                    CHECK(!view.hover(guideClose.x + 4, guideClose.y + 4));
                }
                float right = 0;
                for (const auto& button : buttons) {
                    const R b = target(view, w, Act::confirm, size_t(button.action));
                    CHECK(b.w == button.width && b.h == 30 && b.y + b.h == card.y + card.h - 24);
                    CHECK(card.contains(b.x, b.y) && card.contains(b.x + b.w, b.y + b.h));
                    if (right) CHECK(b.x - right == 8);
                    right = b.x + b.w;
                    const auto hasFill = [&](Color fill) {
                        return std::ranges::any_of(state.items, [&](const Item& i) {
                            return i.mark == Mark::fill && i.color == fill && i.size == Tokens::control &&
                                   i.r.x == b.x && i.r.y == b.y && i.r.w == b.w && i.r.h == b.h;
                        });
                    };
                    CHECK(hasFill(button.fill));
                    for (float x : {.01f, .5f, .99f})
                        for (float y : {.01f, .5f, .99f}) {
                            const float px = b.x + x * b.w, py = b.y + y * b.h;
                            CHECK(view.cursorAt(px, py) == Cursor::arrow);
                            CHECK(view.hover(px, py) && !view.hover(px, py));
                            StudioTestAccess::layout(view, w);
                            CHECK(hasFill(button.hover));
                            CHECK(click(view, w, px, py) == button.action);
                            CHECK(view.hover(-1, -1));
                        }
                }
                CHECK(right == card.x + card.w - 24);
                for (auto [x, y] : {std::pair{1.f, 1.f}, {width - 1, height - 1}, {card.x - 1, card.y + 30}})
                    CHECK(click(view, w, x, y) == confirmCancel);
                CHECK(click(view, w, card.x + 24, card.y + 24) == none);
                CHECK(view.key(w, 13, false) == confirmSave && view.key(w, 27, false) == confirmCancel);
                for (bool ctrl : {false, true})
                    for (bool shift : {false, true})
                        for (unsigned key : {unsigned('O'), unsigned('S'), unsigned('2'), 9u, 38u, 40u, 93u})
                            CHECK(view.key(w, key, ctrl, shift) == none);
                for (int delta : {-5, 5}) {
                    view.wheel(w, view.layout.rail.x + 4, view.layout.rail.y + 4, delta);
                    CHECK(state.railScroll == rail && state.guideScroll == guideScroll);
                    view.wheel(w, row.x + 4, row.y + 4, delta);
                    CHECK(state.tableScroll == table && state.guideScroll == guideScroll);
                }
                CHECK(!view.contextAt(w, row.x + 4, row.y + 4) && !view.contextAt(w, -1, -1));
                CHECK(view.selected == selected && view.tlm == wasTlm && view.guideTab == tab &&
                      view.guideOpen == guide);
                view.savePrompt = false;
                view.invalidate();
                if (guide)
                    CHECK(press(view, w, Act::restartUpdate) == restartUpdate);
                else
                    CHECK(view.key(w, 'O', true) == loadFiles && view.contextAt(w, -1, -1));
            }
        }
}
void checkAnchors(Workspace w) {
    using namespace ui;
    auto same = [](R a, R b) { return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h; };
    for (auto [width, height] : {std::pair{1024.f, 680.f}, {1280.f, 800.f}, {1920.f, 1080.f}}) {
        Studio view;
        view.resize(width, height);
        auto& scene = StudioTestAccess::layout(view, w);
        auto rect = [&](Act act, size_t i = SIZE_MAX) { return target(view, w, act, i); };
        Vector<Target> fixed;
        for (const auto& t : scene.targets)
            if (t.act == Act::compare || t.act == Act::theme || t.act == Act::guide ||
                t.act == Act::toggleInspector || t.act == Act::exports || t.act == Act::save ||
                t.act == Act::workspace || t.act == Act::search || t.act == Act::filter || t.act == Act::open)
                fixed.push_back(t);
        CHECK(fixed.size() == 14);
        auto checkFixed = [&] {
            for (const auto& t : fixed) {
                auto area = rect(t.act, t.index);
                if (t.act == Act::search && !scene.query.empty()) {
                    const auto clear = rect(Act::clearSearch);
                    CHECK(area.x + area.w == clear.x && containsRect(t.r, clear));
                    area.w += clear.w + 4;
                }
                CHECK(same(t.r, area));
            }
        };
        const auto transfer = rect(Act::ivView, 0), output = rect(Act::ivView, 1);
        const auto chip = scene.bands.front().chip, zoom = rect(Act::zoom), copy = rect(Act::copy);
        const auto outTag = rect(Act::member, 1);
        for (auto i : {1u, 2u, 0u}) {
            press(view, w, Act::branch, i);
            checkFixed();
            CHECK(same(transfer, rect(Act::ivView, 0)) && same(output, rect(Act::ivView, 1)));
        }
        press(view, w, Act::compare);
        CHECK(same(outTag, rect(Act::member, 1)) && same(copy, rect(Act::copy)));
        CHECK(separate(outTag, rect(Act::check, 0)));
        CHECK(same(zoom, rect(Act::zoom)) && same(chip, scene.bands.front().chip));
        press(view, w, Act::compare);
        view.key(w, 'F', true);
        CHECK(view.type("A03"));
        checkFixed();
        press(view, w, Act::clearSearch);
        if (scene.compactInspector) press(view, w, Act::toggleInspector);
        const auto footer = rect(Act::exclude), apply = rect(Act::applyLotCi);
        CHECK(footer.y == rect(Act::open).y && footer.y + footer.h == height - 8);
        press(view, w, Act::exclude);
        CHECK(same(footer, rect(Act::exclude)) && same(outTag, rect(Act::member, 1)));
        press(view, w, Act::exclude);
        for (auto mode : {0u, 1u}) {
            press(view, w, Act::ivView, mode);
            for (bool open : {false, true}) {
                checkFixed();
                CHECK(scene.stackOpen == open && scene.bands.size() == 2 - mode);
                CHECK(same(transfer, rect(Act::ivView, 0)) && same(output, rect(Act::ivView, 1)));
                auto expected = apply;
                if (open) {
                    const auto add = rect(Act::addLayer);
                    expected.y = add.y + add.h + 1;
                }
                CHECK(same(footer, rect(Act::exclude)) && same(expected, rect(Act::applyLotCi)));
                press(view, w, Act::source);
            }
        }
        const auto gate = rect(Act::gateStep, 1);
        press(view, w, Act::gateStep, 1);
        CHECK(same(gate, rect(Act::gateStep, 1)));
        press(view, w, Act::workspace, 1);
        const auto sweep = rect(Act::sweep, 1);
        CHECK(rect(Act::sweep, 0).x == transfer.x);
        checkFixed();
        press(view, w, Act::sweep, 1);
        checkFixed();
        CHECK(same(sweep, rect(Act::sweep, 1)));
        press(view, w, Act::member, scene.tree[1].row);
        CHECK(same(footer, rect(Act::exclude)));
    }
}
void checkCursors(Workspace w) {
    using namespace ui;
    Studio view;
    view.resize(1280, 800);
    auto& u = StudioTestAccess::layout(view, w);
    auto cursor = [&](R r) { return view.cursorAt(r.x + r.w / 2, r.y + r.h / 2); };
    for (auto act : {Act::open,   Act::save,        Act::exports,         Act::compare,   Act::theme,
                     Act::guide,  Act::toggleRail,  Act::toggleInspector, Act::workspace, Act::ivView,
                     Act::branch, Act::filter,      Act::device,          Act::member,    Act::zoom,
                     Act::row,    Act::toggleTable, Act::regime,          Act::source,    Act::exclude})
        CHECK(cursor(target(view, w, act)) == Cursor::arrow);
    for (auto act : {Act::apply, Act::applyLotCi, Act::resetAll, Act::copy})
        CHECK(cursor(target(view, w, act)) == Cursor::hand);
    for (int i = 0; i < 3; ++i) {
        const float x = u.width - (i + .5f) * Tokens::captionButtonW;
        CHECK(view.captionAt(x, 22) != CaptionButton::none && view.cursorAt(x, 22) == Cursor::arrow);
    }
    const R search = target(view, w, Act::search), width = target(view, w, Act::edit, size_t(Field::width));
    const R ci = target(view, w, Act::edit, size_t(Field::ci));
    CHECK(cursor(search) == Cursor::ibeam);
    for (auto field : {Field::width, Field::length, Field::ci})
        CHECK(cursor(target(view, w, Act::edit, size_t(field))) == Cursor::ibeam);
    size_t bounds = 0;
    for (const auto& t : u.targets) {
        if (t.act != Act::bound) continue;
        const bool inspector = view.layout.inspector.contains(t.r.x, t.r.y);
        CHECK(cursor(t.r) == (inspector ? Cursor::ibeam : Cursor::arrow));
        if (inspector) ++bounds;
    }
    CHECK(bounds == 4);
    const auto chip = u.bands.front().chip;
    CHECK(cursor(chip) == Cursor::arrow && view.cursorAt(chip.x + chip.w - 5, chip.y + 10) == Cursor::arrow);
    const auto left = view.handle("VT", false), right = view.handle("VT", true);
    CHECK(left.w && right.x - left.x > 16);
    const float mid = (left.x + right.x + left.w) / 2, y = left.y + 10;
    CHECK(view.cursorAt(left.x + 13, y) == Cursor::sizeWE);
    CHECK(view.cursorAt(right.x - 1, y) == Cursor::sizeWE);
    CHECK(view.cursorAt(mid, y) == Cursor::sizeAll);
    for (float x : {left.x + 6, right.x + 6, mid}) {
        const auto expected = x == mid ? Cursor::sizeAll : Cursor::sizeWE;
        CHECK(view.cursorAt(x, y) == expected);
        view.down(w, x, y);
        CHECK(u.dragging >= 0 && u.wholeRange == (x == mid));
        view.move(w, x + 8, -20);
        CHECK(view.cursorAt(x + 8, -20) == expected && cursor(search) == expected);
        view.cancel();
        u.build(w);
        CHECK(cursor(search) == Cursor::ibeam);
    }
    const auto split = view.layout.split;
    CHECK(cursor(split) == Cursor::sizeNS);
    view.down(w, split.x + 20, split.y + 3);
    CHECK(view.move(w, 10, 10) && view.cursorAt(10, 10) == Cursor::sizeNS);
    view.up(w, split.x + 20, split.y + 3);
    CHECK(cursor(search) == Cursor::ibeam);

    u.build(w);
    const auto frame = u.plots.back().frame;
    const float px = frame.x + 16, py = frame.y + frame.h / 2;
    CHECK(view.cursorAt(px, py) == Cursor::cross);
    CHECK(view.cursorAt(px, frame.y + frame.h + 5) == Cursor::arrow);
    CHECK(press(view, w, Act::edit, size_t(Field::width)) == StudioAction::edit);
    CHECK(cursor(width) == Cursor::ibeam && view.cursorAt(px, py) == Cursor::arrow);
    view.cancel();
    CHECK(view.cursorAt(px, py) == Cursor::cross);
    press(view, w, Act::exports);
    u.build(w);
    CHECK(cursor(search) == Cursor::arrow && cursor(width) == Cursor::arrow);
    CHECK(view.cursorAt(left.x + 6, y) == Cursor::arrow && view.cursorAt(px, py) == Cursor::arrow);
    CHECK(cursor(target(view, w, Act::choice, size_t(StudioAction::png))) == Cursor::arrow);
    view.cancel();
    view.openGuide();
    u.build(w);
    CHECK(cursor(search) == Cursor::arrow && cursor(ci) == Cursor::arrow);
    CHECK(u.guideBox.contains(px, py) && view.cursorAt(px, py) == Cursor::arrow);
    CHECK(cursor(width) == Cursor::arrow); // The TLM guide tab covers W.
    CHECK(cursor(u.guideClose()) == Cursor::arrow && cursor(target(view, w, Act::guideTab)) == Cursor::arrow);
    view.cancel();
    view.readOnly = true;
    u.build(w);
    CHECK(cursor(width) == Cursor::arrow && cursor(chip) == Cursor::arrow);
    CHECK(cursor(left) == Cursor::cross && view.cursorAt(mid, y) == Cursor::cross);
    view.readOnly = false;
    view.invalidate();
    press(view, w, Act::source);
    for (auto field : {Field::layerLabel, Field::epsilon, Field::thickness})
        CHECK(cursor(target(view, w, Act::edit, size_t(field))) == Cursor::ibeam);
    press(view, w, Act::source);
    press(view, w, Act::compare);
    CHECK(cursor(target(view, w, Act::check)) == Cursor::arrow &&
          cursor(target(view, w, Act::legend)) == Cursor::arrow);
    press(view, w, Act::compare);
    press(view, w, Act::ivView, 1);
    u.build(w);
    const auto output = u.plots.front().frame;
    CHECK(view.outputView && view.cursorAt(output.x + output.w - 16, output.y + 10) == Cursor::cross);
    CHECK(cursor(target(view, w, Act::gateStep)) == Cursor::arrow);
    press(view, w, Act::ivView, 0);
    press(view, w, Act::workspace, 1);
    CHECK(cursor(target(view, w, Act::group)) == Cursor::arrow &&
          cursor(target(view, w, Act::sweep)) == Cursor::arrow);
    CHECK(cursor(u.plots.front().frame) == Cursor::cross);
    view.down(w, u.scrub.x + 2, u.scrub.y + 8);
    view.move(w, -20, -20);
    CHECK(u.scrubbing && view.cursorAt(-20, -20) == Cursor::sizeWE);
    view.up(w, -20, -20);
    CHECK(!u.scrubbing && view.cursorAt(-20, -20) == Cursor::arrow);
    for (auto field : {Field::gateValue, Field::fallback})
        CHECK(cursor(target(view, w, Act::edit, size_t(field))) == Cursor::ibeam);

    press(view, w, Act::workspace, 0);
    view.resize(1024, 680);
    u.build(w);
    const auto covered = view.handle("SS", true);
    const float hx = covered.x + 6, hy = ci.y + ci.h + 2; // Gap below C_ox.
    CHECK(covered.w && view.cursorAt(hx, hy) == Cursor::sizeWE);
    const float cx = u.plots.back().frame.x + 80;
    CHECK(view.cursorAt(cx, hy) == Cursor::cross);
    press(view, w, Act::toggleInspector);
    CHECK(cursor(target(view, w, Act::edit, size_t(Field::width))) == Cursor::ibeam);
    CHECK(view.layout.inspector.contains(hx, hy) && view.cursorAt(hx, hy) == Cursor::arrow);
    CHECK(view.layout.inspector.contains(cx, hy) && view.cursorAt(cx, hy) == Cursor::arrow);
    press(view, w, Act::toggleInspector);
    u.build(w);
    CHECK(view.cursorAt(cx, hy) == Cursor::cross);
    // Zero current leaves no sample to snap to on the log axis.
    for (auto& p : w.results[view.selected].analysis.curves[u.plots.back().curve].points) p.y = 0;
    view.invalidate();
    u.build(w);
    CHECK(u.plots.back().frame.contains(cx, hy) && view.cursorAt(cx, hy) == Cursor::arrow);
}
void checkBranchSwitches() {
    using namespace ui;
    Fixture data(true);
    auto& w = data.work;
    Text error;
    CHECK(w.review(0, {"VT", "Backward", -9.95, -.0004231}, error));
    auto& peer = w.results[2].analysis;
    std::erase_if(peer.curves, [](const auto& c) { return c.branch == "Backward"; });
    std::erase_if(peer.metrics, [](const auto& m) { return m.branch == "Backward"; });

    Studio view;
    view.resize(1558, 800);
    auto& u = StudioTestAccess::layout(view, w);
    view.animationsEnabled = true;
    auto snapped = [&](size_t index) {
        const auto slot = target(view, w, Act::branch, index);
        CHECK(std::ranges::any_of(u.items, [&](const Item& i) {
            return i.mark == Mark::fill && i.color == u.colors[selection] && i.r.x == slot.x && i.r.y == slot.y &&
                   i.r.w == slot.w;
        }));
    };
    const auto frame = u.bands.front().frame;
    const auto chipY = u.bands.front().chip.y;
    for (size_t index : {2u, 0u, 1u, 2u, 1u, 0u}) {
        const auto previous = u.both ? u.branches.size() : u.branchIndex;
        press(view, w, Act::branch, index);
        u.build(w);
        CHECK(u.stageReveal.value == 1);
        if ((previous == 0 && index == 2) || (previous == 2 && index == 0)) snapped(index);
        CHECK(u.bands.size() == 2);
        for (const auto& b : u.bands) {
            CHECK(b.frame.y == frame.y && b.frame.h == frame.h);
            CHECK(b.chip.y == chipY);
        }
        for (const auto& i : u.items) {
            if (!i.inspectorBound) continue;
            const auto& b = u.bands[i.flags / 2];
            const auto value = boundValue(i.flags & 1 ? b.right : b.left);
            CHECK(u.measure.advance(value, i.size, true) <= i.r.w);
            if (value.find("×") == Text::npos) CHECK(i.size == 12);
        }
        view.advanceAnimations(u.frameMs + 200);
        u.build(w);
    }
    press(view, w, Act::compare);
    u.build(w);
    CHECK(u.compared.size() == 2 && u.compared.front() == 2);
    press(view, w, Act::check, u.compared.back());
    press(view, w, Act::branch, 2);
    u.build(w);
    CHECK(u.overlay.size() == 2 && target(view, w, Act::legend, 1).w);
    const auto compared = u.bands.front().frame;
    CHECK(compared.y == frame.y + 24);
    press(view, w, Act::branch, 1);
    u.build(w);
    CHECK(std::ranges::none_of(u.targets, [](const Target& t) { return t.act == Act::legend; }));
    for (const auto& b : u.bands) CHECK(b.frame.y == compared.y && b.frame.h == compared.h);
    view.advanceAnimations(u.frameMs + 200);
    u.build(w);
    view.resetWorkspace(w);
    snapped(0);
    press(view, w, Act::branch, 2);
    u.build(w);
    view.advanceAnimations(u.frameMs + 200);
    u.build(w);
    press(view, w, Act::device, 2);
    snapped(0);
    CHECK(u.branches.size() == 1 && !u.both);
    press(view, w, Act::device, 0);
    u.build(w);
    CHECK(u.stageReveal.value == 0);
    view.key(w, 'B', false);
    u.build(w);
    CHECK(u.stageReveal.value == 1);
}
void checkMotionAndInput(const Workspace& fixture) {
    using namespace ui;
    unsigned char mask[]{0x10, 0, 0, 0, 0xef, 0x10};
    CHECK(remoteAnimationsEnabled({}) && remoteAnimationsEnabled({mask, 4}));
    CHECK(!remoteAnimationsEnabled(mask));
    mask[4] = 0x10;
    CHECK(remoteAnimationsEnabled(mask));
    Workspace w = fixture;
    for (int i = 0; i < 5; ++i) {
        w.results.push_back(fixture.results[2]);
        w.results.back().device = "Extra " + std::to_string(i);
    }
    Studio view;
    view.resize(1280, 680);
    auto& u = StudioTestAccess::layout(view, w);
    auto cursor = [&](R r) { return view.cursorAt(r.x + r.w / 2, r.y + r.h / 2); };
    CHECK(!view.animationsEnabled && !view.animating());
    view.key(w, '2', true);
    u.build(w);
    CHECK(view.tlm && cursor(u.scrub) == Cursor::sizeWE);
    CHECK(!view.isCaptionDrag(u.scrub.x + 1, 22));
    view.key(w, '1', true);
    u.build(w);
    CHECK(!view.tlm && !view.animating());
    view.wheel(w, 30, 190, -30, 2);
    CHECK(u.railScroll == 0);
    view.wheel(w, 30, 190, -30, 2);
    CHECK(u.railScroll == 1);
    const auto drawer = view.layout.drawer;
    view.wheel(w, 400, drawer.y + 10, -120, 0);
    CHECK(!u.tableScroll);
    view.wheel(w, 400, drawer.y + 10, -120, ~0u);
    CHECK(u.tableScroll == u.tableCapacity && u.tableCapacity > 0);

    view.animationsEnabled = true;
    double now = 0;
    auto frame = [&](double elapsed = 0) {
        now += elapsed;
        view.advanceAnimations(now);
        u.build(w);
    };
    constexpr float halfway = 7.f / 8; // Cubic ease-out at t = 0.5.
    frame();
    CHECK(u.selectionPill.value < 0 && !view.animating());
    view.wheel(w, 30, 190, 120, 2);
    frame();
    const auto first = target(view, w, Act::device, 0);
    CHECK(!view.animating() && u.selectionPill.value == first.y);
    const auto fifth = target(view, w, Act::device, u.devices[4].first);
    press(view, w, Act::device, u.devices[4].first);
    frame();
    CHECK(view.animating() && u.selectionPill.value == first.y && u.stageReveal.value == 0);
    frame(90);
    CHECK(view.animating() && u.selectionPill.value == first.y + halfway * (fifth.y - first.y));
    CHECK(u.stageReveal.value > 0 && u.stageReveal.value < 1);
    frame(60);
    CHECK(u.stageReveal.value == 1 && view.animating());
    frame(50);
    CHECK(!view.animating() && u.selectionPill.value == fifth.y);
    view.key(w, 'J', false);
    frame();
    frame(50);
    CHECK(view.animating() && u.selectionPill.value > fifth.y);
    view.resetWorkspace(w);
    frame();
    CHECK(!view.animating() && u.selectionPill.value == first.y);

    view.key(w, 'T', false);
    frame();
    CHECK(u.colors == u.themeColors[0] && view.animating());
    frame(90);
    CHECK(u.themeBlend.value == halfway && u.colors == u.blended);
    CHECK(u.colors[surface] == 0x38404d && u.colors[gray] == 0x6c798e);
    frame(90);
    CHECK(!view.animating() && u.colors == u.themeColors[1]);
    const auto exportButton = target(view, w, Act::exports);
    auto exportFill = [&] {
        auto fill = std::ranges::find_if(u.items, [&](const Item& item) {
            return item.mark == Mark::fill && item.r.x == exportButton.x && item.r.y == exportButton.y;
        });
        CHECK(fill != u.items.end());
        return fill->color;
    };
    view.down(w, exportButton.x + 8, exportButton.y + 8);
    frame();
    CHECK(exportFill() == u.colors[actionFill]);
    frame(35);
    CHECK(exportFill() != u.colors[actionFill] && exportFill() != u.colors[actionHover]);
    frame(125);
    view.up(w, exportButton.x + 8, exportButton.y + 8);
    frame();
    CHECK(exportFill() == u.colors[actionHover]);
    view.cancel();
    press(view, w, Act::theme);
    frame();
    frame(90);
    CHECK(view.animating() && u.themeBlend.value == 1 - halfway);
    frame(90);
    CHECK(!view.animating() && u.colors == u.themeColors[0]);

    press(view, w, Act::device, u.devices[1].first);
    frame();
    const auto live = view.handle("VT", false);
    CHECK(live.w && view.animating() && u.stageReveal.value == 0);
    view.down(w, live.x + 6, live.y + 10);
    CHECK(!view.animating() && view.move(w, live.x + 26, live.y + 10));
    frame(8);
    CHECK(!view.animating() && u.stageReveal.value == 1 && u.dragMoved);
    view.cancel();
    press(view, w, Act::device, 0);
    frame();
    const auto plot = u.plots.front().frame;
    CHECK(u.stageReveal.value == 0 && view.hover(plot.x + 20, plot.y + 20));
    frame();
    CHECK(u.stageReveal.value == 1);
    frame(200);
    CHECK(!view.animating());
    view.key(w, 'B', false);
    frame();
    CHECK(u.stageReveal.value == 1);
    view.down(w, 400, view.layout.split.y + 3);
    frame(8);
    CHECK(u.splitting && !view.animating() && u.stageReveal.value == 1);
    view.cancel();
    view.key(w, 'A', false);
    frame();
    frame(200);
    auto glide = [&](Act act, size_t index, const Studio::Impl::Pill& pill) {
        const auto start = pill.offset.value;
        press(view, w, act, index);
        frame();
        frame(80);
        const float mid = pill.offset.value;
        CHECK(view.animating() && mid != start);
        frame(100);
        CHECK(!view.animating() && mid == start + (pill.offset.value - start) * halfway);
    };
    glide(Act::regime, 1, u.regimePill);
    glide(Act::regime, 0, u.regimePill);
    glide(Act::branch, 1, u.branchPill);
    glide(Act::branch, 2, u.branchPill);
    glide(Act::branch, 1, u.branchPill);
    glide(Act::branch, 0, u.branchPill);
    glide(Act::ivView, 1, u.viewPill);
    glide(Act::ivView, 0, u.viewPill);
    glide(Act::filter, 1, u.filterPill);
    glide(Act::workspace, 1, u.workspacePill);
    glide(Act::sweep, 1, u.sweepPill);
    glide(Act::workspace, 0, u.workspacePill);
    view.key(w, 0x70, false);
    frame();
    CHECK(view.animating() && u.guideBox.x == 1280);
    frame(90);
    CHECK(u.guideBox.x == 1280 - 680 * halfway);
    frame(120);
    CHECK(!view.animating() && u.guideBox.x == 600);
    CHECK(cursor(target(view, w, Act::checkUpdate)) == Cursor::arrow);
    view.wheel(w, 700, 200, -15, 3);
    frame();
    CHECK(u.guideScroll == 6 && u.guideOffset.value == 0 && view.animating());
    frame(70);
    CHECK(u.guideOffset.value == 6 * halfway && view.animating());
    frame(70);
    CHECK(u.guideOffset.value == u.guideScroll && !view.animating());
    view.wheel(w, 700, 200, -1200, ~0u);
    frame();
    frame(140);
    CHECK(u.guideOffset.value == u.guideScrollMax && !view.animating());
    view.wheel(w, 700, 200, -120, 3);
    frame();
    CHECK(!view.animating());
    view.key(w, '4', false);
    frame();
    frame(70);
    CHECK(u.guideFade.value == halfway && u.guideOffset.value == 0);
    for (Str title : {"Gate Capacitance", "Navigation"})
        CHECK(std::ranges::any_of(u.items,
                                  [&](const Item& item) { return item.text == title && item.color >> 24; }));
    frame(10);
    CHECK(view.animating() && u.guidePill.offset.value == 3 * 154.5f * halfway);
    frame(100);
    CHECK(!view.animating());
    view.key(w, 0x70, false);
    frame();
    frame(90);
    CHECK(!view.guideOpen && u.guideBox.x == 1280 - 680 * (1 - halfway));
    frame(120);
    CHECK(!view.animating());
    for (auto menu : {Act::open, Act::exports, Act::save}) {
        press(view, w, menu);
        frame();
        const float start = target(view, w, Act::choice).y;
        frame(80);
        CHECK(u.popover.value == halfway);
        frame(80);
        CHECK(!view.animating() && target(view, w, Act::choice).y == start + 8);
        view.cancel();
    }
    press(view, w, Act::source);
    press(view, w, Act::toggleTable);
    view.key(w, 0xdb, false);
    view.key(w, 0xdd, false);
    frame();
    frame(90);
    CHECK(u.stackReveal.value == halfway && u.tableFold.value == halfway);
    CHECK(view.layout.rail.w > 52 && view.layout.rail.w < 244);
    CHECK(view.layout.inspector.w > 0 && view.layout.inspector.w < 268);
    frame(120);
    CHECK(!view.animating() && view.layout.drawer.h == 34 && view.layout.rail.w == 52 && !view.layout.inspector.w);
    view.key(w, 0xdb, false);
    frame();
    frame(65);
    const auto mid = view.layout.rail.w;
    view.key(w, 0xdb, false);
    frame();
    CHECK(mid == view.layout.rail.w && view.animating());
    view.animationsEnabled = false;
    frame(1);
    CHECK(!view.animating() && view.layout.rail.w == 52);
    view.key(w, 'T', false);
    frame();
    CHECK(!view.animating() && u.colors == u.themeColors[1]);
}

void checkGuide(Workspace& w) {
    using namespace ui;
    Studio view;
    auto open = [&](size_t page) {
        press(view, w, Act::guide);
        CHECK(view.guideOpen && view.guideTab == page);
    };
    auto close = [&] {
        view.key(w, 27, false);
        CHECK(!view.guideOpen);
    };
    view.resize(1024, 680);
    open(0);
    press(view, w, Act::guide);
    CHECK(!view.guideOpen);
    open(0);
    press(view, w, Act::exports);
    CHECK(!view.guideOpen && StudioTestAccess::layout(view, w).menu == Act::exports);
    view.cancel();
    press(view, w, Act::ivView, 1);
    CHECK(view.outputView);
    open(1);
    close();
    view.key(w, '2', false);
    open(2);
    const size_t selected = view.selected;
    auto pageIs = [&](size_t page) {
        CHECK(view.guideOpen && view.guideTab == page && view.tlm && view.selected == selected);
    };
    auto choose = [&](size_t page) {
        press(view, w, Act::guideTab, page);
        pageIs(page);
    };
    auto sameBounds = [](R a, R b) { return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h; };
    for (auto [width, height] : {std::pair{1024.f, 680.f}, {1280.f, 800.f}, {1921.f, 1081.f}}) {
        view.resize(width, height);
        for (size_t page = 0; page < 4; ++page) {
            choose(page);
            auto& scene = StudioTestAccess::layout(view, w);
            const auto& modal = scene.guideBox;
            CHECK(modal.x + modal.w == width && modal.y == 44 && modal.y + modal.h == height && modal.w == 680 &&
                  scene.guideScroll == 0);
            CHECK(scene.guideClose().y == 58 && view.isCaptionDrag(80, 22));
            CHECK(!view.isCaptionDrag(width - 189, 22));
            CHECK(std::ranges::none_of(scene.items, [&](const Item& item) {
                return item.mark == Mark::fill && item.r.w == width && item.r.h == height &&
                       item.color != scene.colors[bg];
            }));
            const auto overlay = std::ranges::find_if(scene.items, [&](const Item& item) {
                return item.mark == Mark::fill && item.color == scene.colors[surface] && sameBounds(item.r, modal);
            });
            CHECK(overlay != scene.items.end());
            const auto clip =
                std::find_if(overlay, scene.items.end(), [](const Item& item) { return item.mark == Mark::clip; });
            CHECK(clip != scene.items.end());
            const auto end =
                std::find_if(clip, scene.items.end(), [](const Item& item) { return item.mark == Mark::endClip; });
            CHECK(end != scene.items.end());
            if (page == 3) {
                CHECK(std::count_if(clip, end, [](const Item& i) { return i.text.find("Esc") != Text::npos; }) ==
                      1);
                for (Str label : {"Navigation", "Analysis & Views", "Files & Export", "F1", "Summary Statistics",
                                  "Supported Files", ".csv · .tsv · .txt · .dat · .xlsx · .paramex"})
                    CHECK(std::find_if(clip, end, [&](const Item& i) { return i.text == label; }) != end);
            }
            auto tab = [&](Act act, size_t index, Str name, bool active) {
                const R r = target(view, w, act, index);
                const auto label = std::find_if(overlay, clip, [&](const Item& item) {
                    return item.mark == Mark::text && item.text == name && containsRect(r, item.r);
                });
                CHECK(label != clip && bool(label->flags & 1) == active);
                const auto fill = scene.colors[surface];
                CHECK(std::any_of(overlay, clip, [&](const Item& item) {
                          return item.mark == Mark::fill && item.color == fill && sameBounds(item.r, r);
                      }) == active);
                return r;
            };
            constexpr Str labels[]{"Transfer", "Output", "TLM", "Shortcuts"};
            CHECK(std::ranges::count(scene.targets, Act::guideTab, &Target::act) == 4);
            R previous{};
            for (size_t i = 0; i < std::size(labels); ++i) {
                const auto r = tab(Act::guideTab, i, labels[i], i == page);
                CHECK(r.y == modal.y + 63 && r.h == 28 && r.y + r.h < clip->r.y);
                if (i) CHECK(previous.x + previous.w == r.x);
                previous = r;
            }
            const auto title =
                std::find_if(overlay, clip, [](const Item& i) { return i.text == "Technical Guide"; });
            CHECK(title != clip && title->size == 18 && title->r.x == modal.x + 28);
            CHECK(scene.guideClose().x == width - 56 && clip->r.y + clip->r.h == height - 48);
            const R content{clip->r.x, clip->r.y, clip->r.w, clip->r.h + scene.guideScrollMax};
            constexpr int order[]{0, 1, 10, 2, 3, 4, 5, 6, 7, 8, 9, 11};
            constexpr int rowStarts[]{0, 6, 8, 11, 12};
            R card{};
            float scale = 0;
            int row = rowStarts[page];
            for (auto it = clip + 1; it != end; ++it) {
                if (it->mark == Mark::fill && it->color == scene.colors[raised] && it->r.w == 624) {
                    CHECK(it->size == 8 && containsRect(content, it->r) && it->r.y >= card.y + card.h + 8);
                    card = it->r;
                    scale = 0;
                } else if (it->mark == Mark::text) {
                    CHECK(containsRect(content, it->r));
                } else if (it->mark == Mark::equation) {
                    CHECK(row < rowStarts[page + 1] && it->flags == order[row++] && containsRect(card, it->r));
                    const auto& eq = latex::rows[it->flags];
                    CHECK(it->size == 1.79f / latex::units);
                    CHECK(eq.w * it->size <= it->r.w + .01f && eq.h * it->size <= it->r.h + .01f);
                    if (scale) CHECK(scale == it->size);
                    scale = it->size;
                    CHECK(std::none_of(clip + 1, end, [&](const Item& other) {
                        return (&other != &*it && (other.mark == Mark::text || other.mark == Mark::equation)) &&
                               !separate(it->r, other.r);
                    }));
                }
            }
            CHECK(row == rowStarts[page + 1]);
        }
    }
    for (size_t start = 0; start < 4; ++start) {
        for (auto [key, page] : {std::pair{unsigned('1'), size_t{0}},
                                 {'2', 1},
                                 {'3', 2},
                                 {'4', 3},
                                 {37, (start + 3) % 4},
                                 {39, (start + 1) % 4}}) {
            choose(start);
            view.key(w, key, false);
            pageIs(page);
        }
    }
    // Constrain the linear equation alone. Its shorter saturation partner must shrink with it.
    choose(0);
    view.resize(640, 680);
    const auto& items = StudioTestAccess::layout(view, w).items;
    const auto sat = std::ranges::find(items, Mark::equation, &Item::mark);
    CHECK(sat != items.end() && sat + 1 != items.end() && sat[1].mark == Mark::equation);
    CHECK(sat->size > 0 && sat->size < 1.79f / latex::units && sat->size == sat[1].size);
    for (float height : {540.f, 610.f, 628.f}) {
        choose(0);
        view.resize(1024, height);
        auto& scene = StudioTestAccess::layout(view, w);
        CHECK(scene.guideScrollMax > 0 && scene.guideScroll == 0);
        const auto equationY = [&] {
            const auto it = std::ranges::find(scene.items, Mark::equation, &Item::mark);
            CHECK(it != scene.items.end());
            return it->r.y;
        };
        const float before = equationY();
        const auto pinned = scene.targets;
        view.wheel(w, scene.guideBox.x + 45, scene.guideBox.y + 110, -12000);
        StudioTestAccess::layout(view, w);
        CHECK(scene.guideScroll == scene.guideScrollMax && equationY() == before - scene.guideScroll);
        for (const auto& t : pinned) CHECK(sameBounds(t.r, target(view, w, t.act, t.index)));
        press(view, w, Act::guideTab, 1);
        pageIs(1);
        CHECK(scene.guideScroll == 0);
    }
    close();
}
double contrast(ui::Color color, ui::Color background) {
    auto luminance = [&](ui::Color rgb) {
        const double alpha = rgb >> 24 ? double(rgb >> 24) / 255 : 1;
        auto linear = [&](unsigned shift) {
            double channel = std::lerp(((background >> shift) & 255) / 255., ((rgb >> shift) & 255) / 255., alpha);
            return channel <= .04045 ? channel / 12.92 : std::pow((channel + .055) / 1.055, 2.4);
        };
        return .05 + .2126 * linear(16) + .7152 * linear(8) + .0722 * linear(0);
    };
    const auto a = luminance(color), b = luminance(background);
    return std::max(a, b) / std::min(a, b);
}
void checkNavigator(const Workspace& fixture) {
    using namespace ui;
    Studio view;
    view.resize(1024, 680);
    auto w = fixture;
    view.resetWorkspace(w);
    auto& scene = StudioTestAccess::layout(view, w);
    auto has = [&](Str text) {
        scene.build(w);
        return std::ranges::find(scene.items, text, &Item::text) != scene.items.end();
    };
    auto mixed = [&] {
        CHECK(has("FET · 7") && has("TLM · 1") && scene.showSwitcher());
        CHECK(has(view.tlm ? "All 1" : "All 7"));
        CHECK(target(view, w, Act::search).y == view.layout.rail.y + 8 + Tokens::headerH + 8);
    };
    auto single = [&](bool tlm) {
        CHECK(view.tlm == tlm);
        CHECK(has(tlm ? "Filter TLM…" : "Filter FETs…") && !scene.showSwitcher());
        CHECK(has(tlm ? "All 1" : "All 7"));
        CHECK(std::ranges::count(scene.targets, Act::workspace, &Target::act) == 0);
        CHECK(target(view, w, Act::search).y == view.layout.rail.y + 8);
        const auto row = view.selected;
        CHECK(row < w.results.size() && w.results[row].family == (tlm ? "TLM" : "Transfer"));
        CHECK(tlm ? w.results[row].source.empty() : row == 0);
        for (bool ctrl : {false, true}) {
            view.key(w, tlm ? '1' : '2', ctrl);
            CHECK(view.tlm == tlm && view.selected == row);
        }
        view.key(w, 'F', true);
        view.key(w, tlm ? '1' : '2', true);
        CHECK(view.searchFocused());
        view.cancel();
    };
    // Manual provenance and a warning can describe the same row.
    {
        Workspace lot;
        for (size_t i = 0; i < 4; ++i) {
            auto& row = lot.results.emplace_back();
            row.family = "Transfer";
            row.source = "transfer.csv";
            row.device = "TFT " + std::to_string(i);
            row.excluded = i == 3;
            auto& metric = row.analysis.metrics.emplace_back();
            metric.key = "VT";
            metric.value = 1;
            metric.manual = i == 1 || i == 2;
            if (i == 2) metric.status = "Warn";
        }
        Studio filters;
        Studio::Impl rail(filters);
        auto checkRows = [&](size_t filter, std::initializer_list<size_t> expected) {
            rail.filter = filter;
            rail.lists(lot);
            CHECK(std::ranges::equal(rail.tree, expected, {}, &TreeRow::row));
        };
        checkRows(0, {0, 1, 2, 3});
        checkRows(1, {0});
        checkRows(2, {1, 2});
        checkRows(3, {2, 3});
        rail.query = "tft 2";
        checkRows(0, {2});
        checkRows(3, {2});
    }
    for (size_t count : {7u, 12u, 99u}) {
        Workspace lot;
        for (size_t i = 0; i < count; ++i) {
            auto& row = lot.results.emplace_back();
            row.family = "Transfer";
            row.source = "transfer.csv";
            row.device = "TFT " + std::to_string(i);
        }
        Studio::Impl rail(view);
        rail.build(lot);
        const Text labels[]{"All " + std::to_string(count), "Auto", "Manual", "Flagged"};
        float left = view.layout.rail.x + 10;
        for (const auto& t : rail.targets)
            if (t.act == Act::filter) {
                const auto& label = labels[t.index];
                CHECK(t.r.x == left && t.r.w >= rail.measure.advance(label, Tokens::body, true) + 12);
                CHECK(std::ranges::any_of(rail.items, [&](const Item& item) {
                    return t.r.contains(item.r.x, item.r.y) && item.text == label;
                }));
                left += t.r.w;
            }
        CHECK(left == view.layout.rail.x + Tokens::railW - 10);
    }
    mixed();
    CHECK(view.selected == 0 && !view.tlm && has("Out") && has("Filter FETs…"));
    press(view, w, Act::member, 1);
    press(view, w, Act::compare);
    press(view, w, Act::filter, 2);
    view.key(w, 'F', true);
    CHECK(view.type("A03"));
    mixed();
    CHECK(has("No matching FETs") && scene.comparing);
    view.key(w, '2', true);
    CHECK(view.tlm && w.results[view.selected].source.empty());
    CHECK(!scene.searching && scene.query.empty() && !scene.filter && !scene.comparing && scene.compared.empty());
    CHECK(scene.railScroll == 0 && scene.tableScroll == 0 && scene.lastTableRow == -1);
    mixed();
    const auto group = view.selected;
    CHECK(scene.tree.size() > 2);
    const auto member = scene.tree[2].row;
    press(view, w, Act::member, member);
    press(view, w, Act::fold, group);
    press(view, w, Act::filter, 3);
    view.key(w, 'K', true);
    CHECK(view.type("A03"));
    mixed();
    CHECK(has("No matching TLM arrays"));
    press(view, w, Act::workspace, 0);
    CHECK(view.selected == 1 && view.outputView && scene.query.empty() && !scene.filter);
    view.key(w, '2', false);
    CHECK(view.selected == member && !view.outputView && target(view, w, Act::member, member).w > 0);
    view.key(w, '1', false);
    view.remove(w, 2, RemovalScope::device);
    view.key(w, '2', false);
    CHECK(view.selected == member - 1 && w.results[view.selected].source == fixture.results[member].source);
    view.remove(w, 1, RemovalScope::source);
    view.key(w, '1', true);
    CHECK(view.selected == 0 && !view.outputView);

    w = fixture;
    view.resetWorkspace(w);
    CHECK(scene.lastFetRow == Str::npos && scene.lastTlmRow == Str::npos);
    // Move a paired device below the fold and restore the badge on its parent row.
    w.results.insert(w.results.begin(), 10, fixture.results[2]);
    for (int i = 0; i < 10; ++i) w.results[i].device = "Extra " + std::to_string(i);
    view.resetWorkspace(w);
    for (int i = 0; i < 10; ++i) view.key(w, 'J', false);
    press(view, w, Act::member, 11);
    view.key(w, '2', false);
    view.key(w, '1', false);
    CHECK(view.selected == 11 && view.outputView && target(view, w, Act::member, 11).w > 0 &&
          scene.railScroll > 0);
    w = fixture;
    view.resetWorkspace(w);
    view.key(w, 0xdb, false);
    scene.build(w);
    CHECK(scene.showSwitcher() && std::ranges::count(scene.targets, Act::workspace, &Target::act) == 0);
    view.key(w, 0xdb, false);
    view.key(w, '2', false);
    view.remove(w, view.selected, RemovalScope::group);
    single(false);
    view.resetWorkspace(w);
    single(false);

    w = fixture;
    view.resetWorkspace(w);
    for (int i = 0; i < 7; ++i) view.remove(w, view.selected, RemovalScope::device);
    single(true);
    view.resetWorkspace(w);
    single(true);
    w.results.pop_back(); // A rejected array can have raw sources only.
    view.resetWorkspace(w);
    CHECK(view.tlm && view.selected == 0 && !w.results[0].source.empty());
    w = fixture;
    view.resetWorkspace(w);
    CHECK(!view.tlm && !view.selected && !view.outputView);
}
void checkEditorFocus(Workspace& w) {
    using namespace ui;
    Studio view;
    view.dark = true;
    auto& scene = StudioTestAccess::layout(view, w);
    press(view, w, Act::toggleInspector);
    view.resize(1024, 680);
    view.key(w, 0xdd, false);
    CHECK(scene.inspectorClosed && scene.overlayOpen);
    CHECK(press(view, w, Act::edit, size_t(Field::width)) == StudioAction::edit);
    const auto value = view.editValue;
    view.resize(1280, 800);
    scene.build(w);
    CHECK(!scene.overlayOpen && !scene.inspectorClosed && containsRect(view.layout.inspector, view.editRect));
    CHECK(scene.field == Field::width && view.editValue == value);
    CHECK(containsRect(target(view, w, Act::edit, size_t(Field::width)), view.editRect));
    CHECK(view.editorColors(true).background == scene.colors[raised]);
    CHECK(std::ranges::any_of(scene.items, [&](const Item& i) {
        return i.mark == Mark::fill && i.color == view.editorColors(true).background &&
               containsRect(view.editRect, i.r) && containsRect(i.r, view.editRect);
    }));
    view.cancel();

    for (size_t i = 0; i < scene.targets.size(); ++i) {
        view.key(w, 9, false);
        if (scene.keyboardFocus && scene.focusTarget.act == Act::search) break;
    }
    CHECK(scene.keyboardFocus && scene.focusTarget.act == Act::search);
    view.key(w, 32, false);
    CHECK(!view.type(" ") && !view.searchFocused() && scene.query.empty()); // WM_CHAR following Space
    view.key(w, 13, false);
    CHECK(view.searchFocused() && scene.query.empty());
    CHECK(view.type("A B") && scene.query == "A B");
}
void checkThemeAndFocus(Workspace& w) {
    using namespace ui;
    constexpr Ink roles[]{bg,     railBg,  surface,  raised,   edge,         grid,    primary,
                          muted,  gray,    accent,   shade,    selectedFill, cyan,    okInk,
                          okFill, warnInk, warnFill, errorInk, errorFill,    infoInk, infoFill};
    constexpr Color expected[][std::size(roles)]{
        {0xf7f8fa, 0xf1f3f6, 0xffffff, 0xfafbfc, 0xd9dee7, 0xe7eaf0, 0x1b2332,
         0x596579, 0x8791a1, 0x315ccb, 0x264ca8, 0xe8eeff, 0x187c91, 0x36765a,
         0xe5f1ea, 0x8a6415, 0xf5eedc, 0xa23b52, 0xf7e8ec, 0x2c6f9b, 0xe7f0f7},
        {0x131925, 0x171f2c, 0x1c2533, 0x212c3b, 0x354155, 0x2b3648, 0xe6eaf1,
         0xa4b0c2, 0x68758b, 0x7998e8, 0x91aaef, 0x293a5c, 0x62c4d4, 0x77b99a,
         0x263a33, 0xd8b66d, 0x443a28, 0xdb8295, 0x472d38, 0x74b2d6, 0x263947}};
    Studio view;
    view.resize(1024, 680);
    auto& scene = StudioTestAccess::layout(view, w);
    for (bool dark : {false, true}) {
        scene.build(w);
        CHECK(!view.animating() && view.dark == dark && scene.themeBlend.value == float(dark));
        for (size_t i = 0; i < std::size(roles); ++i) CHECK(scene.colors[roles[i]] == expected[dark][i]);
        CHECK(view.editorColors().border == scene.colors[edge]);
        view.key(w, 'T', false);
    }
    scene.build(w);
    view.animationsEnabled = true;
    auto tick = [&](double now) {
        view.advanceAnimations(now);
        scene.build(w);
    };
    view.key(w, 9, false);
    tick(0);
    CHECK(scene.keyboardFocus && scene.focusTarget.act == Act::toggleRail && view.animating());
    tick(60);
    CHECK(scene.focus.value == .875f && view.animating());
    tick(120);
    CHECK(!view.animating() && scene.items.back().mark == Mark::highlight &&
          scene.items.back().color == scene.colors[accent]);
    const auto settled = scene.revision;
    tick(1000);
    CHECK(scene.revision == settled);
    view.key(w, 9, false);
    view.key(w, 9, false, true);
    CHECK(view.key(w, 13, false) == StudioAction::none && scene.railClosed);
    tick(1000);
    tick(1180);
    CHECK(!view.animating() && !scene.keyboardFocus);
    view.key(w, 0xdd, false);
    tick(1180);
    tick(1270);
    CHECK(view.animating() && view.layout.inspector.w > 0 && view.layout.inspector.w < 268);
    CHECK(view.layout.stage.w == 972 && view.layout.drawer.w == 972);
    view.animationsEnabled = false;
    tick(1271);
    CHECK(view.layout.inspector.w == 268 && !view.animating());
    const auto field = target(view, w, Act::edit, size_t(Field::width));
    view.animationsEnabled = true;
    view.key(w, 27, false);
    tick(1272);
    CHECK(view.animating() && !scene.overlayOpen);
    CHECK(click(view, w, field.x + 8, field.y + 8) == StudioAction::none && scene.field == Field::none);
    view.animationsEnabled = false;
    tick(1273);
    press(view, w, Act::exports);
    scene.build(w);
    CHECK(std::ranges::all_of(scene.targets, [](const Target& t) { return t.act == Act::choice; }));
    CHECK(std::ranges::any_of(
        scene.items, [](const Item& i) { return i.mark == Mark::elevation && i.flags == int(Elevation::modal); }));
    click(view, w, scene.promptBox.x + 24, scene.promptBox.y + 20);
    CHECK(scene.menu == Act::exports);
    click(view, w, scene.promptBox.x - 1, scene.promptBox.y + 20);
    CHECK(scene.menu == Act::none);
    press(view, w, Act::exports);
    view.key(w, 9, false);
    CHECK(view.key(w, 32, false) == StudioAction::png && scene.menu == Act::none);
    view.resize(1160, 680);
    scene.build(w);
    CHECK(view.layout.inspector.w == 268);
    view.resize(1159, 680);
    scene.build(w);
    CHECK(view.layout.inspector.w == 0 && view.layout.drawer.h > 34);
}
void checkContrast(Workspace& w) {
    using namespace ui;
    for (bool dark : {false, true}) {
        Studio view;
        view.dark = dark;
        auto& scene = StudioTestAccess::layout(view, w);
        const auto* c = scene.colors;
        for (Ink fill : {bg, surface, raised, mat, railBg, selectedFill})
            for (Ink ink : {primary, muted, shade}) CHECK(contrast(c[ink], c[fill]) >= 4.5);
        for (auto [ink, fill] :
             {std::pair{okInk, okFill}, {warnInk, warnFill}, {rose, errorFill}, {infoInk, infoFill}})
            CHECK(contrast(c[ink], c[fill]) >= 4.5);
        for (Ink ink : {accent, cyan, shade, violet, gray, green, red, warnInk, reticle})
            CHECK(contrast(c[ink], c[surface]) >= 3);
        for (auto fill : {c[railBg], c[raised]}) CHECK(contrast(c[primary], fill) >= 4.5);
        Workspace empty;
        empty.session.cohorts.emplace_back();
        Studio lot;
        lot.dark = dark;
        auto& ui = StudioTestAccess::layout(lot, empty);
        auto checkButton = [&](R r) {
            for (bool over : {false, true}) {
                lot.hover(over ? r.x + 8 : -1, over ? r.y + 8 : -1);
                ui.build(empty);
                auto text = std::ranges::find_if(
                    ui.items, [&](const Item& i) { return i.mark == Mark::text && r.contains(i.r.x, i.r.y); });
                const Color fill = c[over ? actionHover : actionFill];
                CHECK(std::ranges::any_of(ui.items, [&](const Item& i) {
                    return i.mark == Mark::fill && i.r.x == r.x && i.r.y == r.y && i.color == fill;
                }));
                CHECK(text != ui.items.end() && contrast(text->color, fill) >= 4.5);
            }
        };
        CHECK(!ui.showSwitcher() &&
              std::ranges::none_of(ui.targets, [](const Target& t) { return t.act == Act::workspace; }));
        checkButton(target(lot, empty, Act::save));
        lot.savePrompt = true;
        lot.invalidate();
        checkButton(target(lot, empty, Act::confirm, size_t(StudioAction::confirmSave)));
        press(view, w, Act::guide);
        for (size_t page = 0; page < 4; ++page) {
            view.key(w, 39, false);
            scene.build(w);
            for (const auto& item : scene.items)
                if (item.mark == Mark::equation)
                    CHECK(item.color == c[primary] && contrast(item.color, c[mat]) >= 4.5);
        }
    }
}
} // namespace

void checkControls(const Workspace& fixture) {
    using ui::Act;
    using ui::Field;
    checkWelcome();
    checkAnchors(fixture);
    checkCursors(fixture);
    checkNavigator(fixture);
    checkSavePrompt(fixture);
    Studio view;
    Workspace empty, w = fixture;
    view.resize(1024, 680);
    auto& emptyUI = StudioTestAccess::layout(view, empty);
    for (auto action : {Act::save, Act::exports, Act::source, Act::edit, Act::apply, Act::applyLotCi})
        CHECK(std::none_of(emptyUI.targets.begin(), emptyUI.targets.end(),
                           [&](const auto& t) { return t.act == action; }));
    for (unsigned key : {'F', 'K'}) {
        view.key(empty, key, true);
        CHECK(!emptyUI.searching);
    }
    CHECK(view.key(empty, 'S', true) == StudioAction::none && view.key(empty, 'E', true) == StudioAction::none);
    for (unsigned activate : {13u, 32u}) {
        view.key(empty, 9, false);
        emptyUI.build(empty);
        CHECK(emptyUI.keyboardFocus && emptyUI.items.back().mark == ui::Mark::highlight);
        CHECK(emptyUI.items.back().color == emptyUI.colors[ui::accent]);
        CHECK(view.key(empty, activate, false) == StudioAction::loadFolder);
    }
    CHECK(view.key(empty, 'O', true) == StudioAction::loadFolder);
    CHECK(view.key(empty, 'O', true, true) == StudioAction::loadFiles);
    view.invalidate();

    auto& ui = StudioTestAccess::layout(view, w);
    const auto statusHeader = std::ranges::find(ui.items, "Status", &ui::Item::text);
    CHECK(statusHeader != ui.items.end() &&
          statusHeader->r.y + statusHeader->r.h / 2 == view.layout.drawer.y + 49.5f);
    const auto firstRow = target(view, w, Act::row, 0);
    CHECK(std::ranges::any_of(ui.items, [&](const ui::Item& item) {
        return item.mark == ui::Mark::fill && item.r.x == statusHeader->r.x && item.r.h == 18 &&
               item.r.y + item.r.h / 2 == firstRow.y + firstRow.h / 2;
    }));
    press(view, w, Act::toggleInspector);
    auto wl = target(view, w, Act::apply), ci = target(view, w, Act::applyLotCi);
    CHECK(separate(wl, ci) && containsRect(view.layout.inspector, wl) && containsRect(view.layout.inspector, ci));
    for (const auto& i : ui.items)
        if (i.text == "Device Geometry" || i.text.starts_with("Apply ")) {
            CHECK(textWidth(view.measurer(), i) <= i.r.w);
            if (i.text == "Device Geometry") CHECK(i.r.x + i.r.w + 6 <= wl.x);
        }
    view.readOnly = true;
    view.invalidate();
    const auto& locked = StudioTestAccess::layout(view, w).targets;
    CHECK(std::ranges::none_of(locked,
                               [](const auto& t) { return t.act == Act::apply || t.act == Act::applyLotCi; }));
    view.readOnly = false;
    view.invalidate();
    for (int i = 0; i < 6; ++i) view.key(w, 'J', false);
    press(view, w, Act::toggleInspector);
    auto selectedRow = target(view, w, Act::row, view.selected);
    CHECK(w.results[view.selected].device == "TFT A07" && ui.tableScroll == 7 - ui.tableCapacity);
    const auto context = view.contextAt(w, selectedRow.x + 10, selectedRow.y + 8);
    CHECK(context && context->label.starts_with("TFT A07 · ") && context->row == view.selected);
    CHECK(context->scope == RemovalScope::source && !context->path.empty());
    const auto keyboard = view.contextAt(w, -1, -1);
    CHECK(keyboard && keyboard->row == context->row && keyboard->scope == RemovalScope::device);
    view.key(w, 'K', false);
    StudioTestAccess::layout(view, w);
    CHECK(ui.tableScroll == 7 - ui.tableCapacity); // Already visible; don't rewind the grid.
    for (int i = 0; i < 5; ++i) view.key(w, 'K', false);
    StudioTestAccess::layout(view, w);
    CHECK(ui.tableScroll == 0);
    const size_t rowCount = w.results.size(), deviceCount = w.session.cohorts[0].substrates[0].devices.size();
    {
        constexpr auto family = "Output";
        auto it =
            std::find_if(w.results.begin(), w.results.end(), [&](const auto& r) { return r.family == family; });
        CHECK(it != w.results.end());
        const auto index = size_t(it - w.results.begin());
        view.hover(-1, -1);
        auto tag = target(view, w, Act::member, index);
        const float x = tag.x + tag.w / 2, y = tag.y + tag.h / 2;
        CHECK(view.hover(x, y));
        const auto row = target(view, w, Act::device, 0), remove = target(view, w, Act::remove);
        CHECK(tag.h == 18 && y == row.y + 14);
        CHECK(remove.w == 20 && remove.h == 20 && containsRect(view.layout.rail, remove) && separate(tag, remove));
        CHECK(separate(row, remove) && separate(row, tag));
        CHECK(tag.x + tag.w == view.layout.rail.w - 18);
        auto hovered = target(view, w, Act::member, index);
        CHECK(hovered.x == tag.x && hovered.y == tag.y && hovered.w == tag.w);
        click(view, w, x, y);
        CHECK(w.results.size() == rowCount && w.session.cohorts[0].substrates[0].devices.size() == deviceCount);
        CHECK(view.selected == index && w.results[index].family == family);
        press(view, w, Act::ivView, 0);
        CHECK(view.selected == 0 && w.results[view.selected].family == "Transfer");
    }
    press(view, w, Act::open);
    press(view, w, Act::exports);
    CHECK(ui.menu == Act::exports);
    view.openGuide();
    CHECK(!view.guideOpen && !view.overSplit(600, view.layout.split.y));
    for (unsigned key : {'2', '3', 'J', 'K', 'B', 'F'}) {
        view.key(w, key, false);
        CHECK(!view.tlm && view.selected == 0 && ui.branchIndex == 0 && ui.menu == Act::exports);
    }
    view.wheel(w, 20, 130, -240);
    view.wheel(w, view.layout.drawer.x + 30, view.layout.drawer.y + 50, -240);
    CHECK(ui.railScroll == 0 && ui.tableScroll == 0);
    view.key(w, 27, false);
    CHECK(ui.menu == Act::none);

    CHECK(press(view, w, Act::bound, 1) == StudioAction::edit);
    auto before = view.editRect;
    view.resize(1600, 900);
    auto after = target(view, w, Act::bound, 1);
    CHECK(after.x != before.x && view.editRect.x == after.x && view.editRect.y == after.y);
    auto hasFocusRing = [&](float radius) {
        return std::ranges::any_of(ui.items, [&](const ui::Item& item) {
            return item.mark == ui::Mark::focus && item.color == ui.colors[ui::accent] && item.size == radius &&
                   item.r.x == view.editRect.x && item.r.w == view.editRect.w;
        });
    };
    CHECK(hasFocusRing(4));
    CHECK(view.editorColors().background == ui.colors[ui::surface] &&
          view.editorColors().foreground == ui.colors[ui::primary]);
    view.cancel();
    view.resize(1024, 680);
    view.key(w, '2', false);
    const size_t group = view.selected;
    CHECK(w.results[group].family == "TLM" && w.results[group].source.empty());
    auto raw = std::find_if(w.results.begin(), w.results.end(), [](const auto& r) {
        return r.family == "TLM" && !r.source.empty() && r.lengthUm == 10;
    });
    CHECK(raw != w.results.end());
    const size_t member = size_t(raw - w.results.begin());
    press(view, w, Act::member, member);
    press(view, w, Act::fold, group);
    CHECK(view.selected == member && ui.folded.size() == 1);
    press(view, w, Act::fold, group);
    view.message = "Previous diagnostic";
    press(view, w, Act::group, group);
    CHECK(view.selected == group && ui.folded.empty() && view.message != "Previous diagnostic");
    press(view, w, Act::member, member);
    press(view, w, Act::toggleInspector);
    CHECK(press(view, w, Act::edit, size_t(Field::length)) == StudioAction::edit && view.editValue == "10");
    view.key(w, 'T', false);
    CHECK(!view.dark);
    before = view.editRect;
    view.resize(1600, 900);
    after = target(view, w, Act::edit, size_t(Field::length));
    CHECK(view.editRect.x != before.x && std::ranges::any_of(ui.items, [&](const ui::Item& item) {
              return item.mark == ui::Mark::highlight && item.color == ui.colors[ui::accent] &&
                     item.size == ui::Tokens::control && item.r.x == after.x && item.r.w == after.w;
          }));
    view.openGuide();
    CHECK(!view.guideOpen && view.editorColors(true).background == ui.colors[ui::raised] &&
          view.editorColors().foreground == ui.colors[ui::primary]);
    CHECK(view.editRect.x >= after.x + 10);
    CHECK(view.editRect.x + view.editRect.w == after.x + after.w - ui.measure.advance("µm", 11) - 16);
    CHECK(view.editRect.y > after.y && view.editRect.y + view.editRect.h < after.y + after.h);
    Text error;
    CHECK(view.commit(w, "13", error));
    CHECK(w.results[member].lengthUm == 13 && w.device(member)->geometry.lengthUm == 10);
    const auto session = w.base + "/length-edit.paramex";
    CHECK(w.save(session, error));
    Workspace reopened;
    CHECK(reopened.load({&session, 1}, error));
    CHECK(reopened.results[member].lengthUm == 13 && reopened.results[member].source == w.results[member].source);
    CHECK(press(view, w, Act::edit, size_t(Field::fallback)) == StudioAction::edit);
    CHECK(view.commit(w, "−1.255e−1", error) && std::abs(w.fallbackVds + .1255) < 1e-12);

    view.message = "Previous diagnostic";
    press(view, w, Act::row, group);
    CHECK(view.selected == group && view.message != "Previous diagnostic");
    checkBranchSwitches();
    checkMotionAndInput(w);
    checkGuide(w);
}

static void checkSummaryPopulations() {
    Workspace w;
    auto device = [&](Text name, Text lot, Text condition, int mobility, bool backward, bool rejectSS) {
        Result r{lot, "S", name, "Transfer", name + ".csv", {}, condition, {}};
        for (Text branch : {"Forward", "Backward"}) {
            if (branch == "Backward" && !backward) continue;
            auto& mu = r.analysis.metrics.emplace_back();
            mu.key = "mu_sat";
            mu.branch = branch;
            mu.value = mobility;
            auto& ss = r.analysis.metrics.emplace_back();
            ss.key = "SS";
            ss.branch = branch;
            ss.value = rejectSS ? missing : 1000.;
            if (rejectSS) ss.status = "Err";
        }
        w.results.push_back(std::move(r));
    };
    device("A1", "A", "VDS=-20 V", 10, true, true);
    device("A2", "A", "VDS=-20 V", 30, false, false);
    device("Plus", "A", "VDS=20 V", 60, false, false);
    device("B1", "B", "VDS=-20 V", 90, false, false);
    auto sheets = resultTables(w.results);
    for (float width : {1024.f, 1920.f}) {
        Studio view;
        view.resize(width, 800);
        StudioTestAccess::layout(view, w);
        auto check = [&](size_t row, size_t bi, int devices, int mobilityMean, int ssN, int ssRejected) {
            Studio::Impl scene(view);
            view.selected = row;
            scene.branches = {"Forward", "Backward"};
            scene.branchIndex = bi;
            scene.drawer(w);
            const auto& r = w.results[row];
            const auto branch = scene.branches[bi];
            const auto& drawer = view.layout.drawer;
            const float bottom = drawer.y + drawer.h - 34;
            auto has = [&](Str value) {
                return std::ranges::any_of(
                    scene.items, [&](const auto& item) { return item.r.y >= bottom && item.text == value; });
            };
            CHECK(has("Overall (n = " + std::to_string(devices) + ")"));
            if (bi)
                CHECK(std::ranges::any_of(scene.items,
                                          [](const auto& item) { return item.text == "Not measured"; }));
            const auto& summary = sheets[1].rows;
            auto exported = std::find_if(summary.begin() + 2, summary.end(), [&](const auto& cells) {
                return cells[0] == Cell(r.cohort) && cells[2] == Cell(r.condition) &&
                       cells[3] == Cell(Text(branch));
            });
            CHECK(exported != summary.end());
            for (Text key : {"mu_sat", "SS"}) {
                const Text heading = key == "mu_sat" ? "µ_{sat} (cm²/V·s)" : "SS (mV/dec)";
                const auto head = std::ranges::find_if(scene.items, [&](const auto& i) {
                    return i.text == heading || i.text == ui::metricName(key);
                });
                CHECK(head != scene.items.end());
                auto metricCell = [&](Text value) {
                    return std::ranges::any_of(scene.items, [&](const auto& item) {
                        return item.r.x >= head->r.x && item.r.x < head->r.x + head->r.w && item.r.y >= bottom &&
                               item.text.ends_with(value);
                    });
                };
                int n = key == "mu_sat" ? devices : ssN, rej = key == "mu_sat" ? 0 : ssRejected;
                double mean = key == "mu_sat" ? mobilityMean : ssN ? 1000. : missing;
                CHECK(metricCell(ui::fmt(mean, 3, true)));
                CHECK(metricCell(" (" + std::to_string(n) + ")") == (n > 0 && n < devices));
                for (size_t c = 4; c < summary[0].size(); ++c) {
                    if (!std::get<Text>(summary[0][c]).starts_with(key + " (")) continue;
                    const auto& stat = std::get<Text>(summary[1][c]);
                    if (stat == "Mean")
                        CHECK(n ? std::abs(std::get<double>((*exported)[c]) - mean) < 1e-9
                                : std::holds_alternative<std::monostate>((*exported)[c]));
                    if (stat == "n" || stat == "n_rejected")
                        CHECK(std::get<double>((*exported)[c]) == (stat == "n" ? n : rej));
                }
            }
        };
        check(0, 0, 2, 20, 1, 1);
        check(0, 1, 1, 10, 0, 1);
        check(2, 0, 1, 60, 1, 0);
        check(3, 0, 1, 90, 1, 0);
    }
}

static void checkTlmScopeSelection() {
    Workspace w;
    for (int i = 0; i < 2; ++i) {
        auto& r = w.results.emplace_back();
        r.cohort = "Lot";
        r.substrate = i ? "High" : "Low";
        r.device = "Length series";
        r.family = "TLM";
        for (int gate = 1; gate <= 3; ++gate) {
            Text br = "VGS=" + std::to_string(gate) + " V";
            const bool mixed = i && gate == 3;
            r.analysis.tlmGates.push_back({br,
                                           {},
                                           mixed            ? "Mixed VDS"
                                           : i && gate == 1 ? "VDS=0.15 V"
                                                            : "VDS=0.05 V"});
            auto& m = r.analysis.metrics.emplace_back();
            m.key = "Rsh";
            m.branch = br;
            m.tlmGate = r.analysis.tlmGates.size() - 1;
            if (mixed) {
                m.status = "Err";
                m.reason = "Mixed TLM drain conditions";
            } else {
                m.value = (i ? 30000. : 10000.) / gate;
                r.analysis.curves.push_back({"RtotW", br, {{10, 20}, {20, 30}, {30, 40}}});
            }
        }
    }
    for (float width : {1024.f, 1920.f}) {
        Studio view;
        view.resize(width, 800);
        view.key(w, '2', false);
        auto check = [&](Str title, double mean) {
            auto& ui = StudioTestAccess::layout(view, w);
            const auto footer = view.layout.drawer.y + view.layout.drawer.h - 34;
            auto head = std::ranges::find_if(ui.items, [&](const auto& i) {
                return i.r.y >= view.layout.drawer.y && i.text.starts_with("R_{sh}");
            });
            CHECK(head != ui.items.end());
            const auto x = head->r.x;
            CHECK(std::ranges::any_of(ui.items, [&](const auto& t) {
                return t.r.y >= footer && t.text == "Overall (" + Text(title) + ")";
            }));
            CHECK(std::ranges::any_of(ui.items, [&](const auto& t) {
                return t.r.x == x && t.r.y >= footer && t.text == ui::fmt(mean, 3, true);
            }));
        };
        check("n = 1", 10000);
        press(view, w, ui::Act::row, 1);
        check("n = 1", 30000);
        const auto slider = StudioTestAccess::layout(view, w).scrub;
        click(view, w, slider.x + slider.w / 2, slider.y + 4);
        check("n = 2", 10000);
        click(view, w, slider.x + slider.w - 1, slider.y + 4);
        check("n = 0", missing);
        CHECK(std::ranges::find(StudioTestAccess::layout(view, w).items, "1 rejected", &ui::Item::text) !=
              StudioTestAccess::layout(view, w).items.end());
    }
}

static void checkThresholdDrag() {
    using namespace ui;
    Fixture curved(true); // A curved transfer makes the intercept depend on the selected samples.
    auto& w = curved.work;
    for (float width : {1024.f, 1280.f}) {
        Studio drag;
        drag.resize(width, 800);
        drag.key(w, 'B', false);
        auto& scene = StudioTestAccess::layout(drag, w);
        const auto intercept = [&] {
            const auto dot = std::ranges::find(scene.items, Mark::fitDot, &Item::mark);
            CHECK(dot != scene.items.end());
            const auto p = scene.thresholdIntercept(dot->flags);
            CHECK(p);
            return *p;
        };
        const auto* points = scene.traces.front().points.data();
        const auto* samples = scene.bands.front().samples.data();
        drag.invalidate();
        StudioTestAccess::layout(drag, w);
        CHECK(points == scene.traces.front().points.data() && samples == scene.bands.front().samples.data());
        const auto saved = intercept();
        const auto bound = drag.handle("VT", true);
        const float x = bound.x + bound.w / 2, y = bound.y + bound.h / 2;
        const bool dirty = w.dirty();
        for (float delta : {-12.f, -24.f}) {
            CHECK(drag.down(w, x, y) == StudioAction::none);
            CHECK(drag.move(w, x + delta, y));
            CHECK(!drag.move(w, x + delta, y));
            StudioTestAccess::layout(drag, w);
            CHECK(scene.dragMoved && scene.dragging >= 0 && w.dirty() == dirty);
            const auto live = intercept();
            CHECK((scene.previewDerived.key == "mu_sat" || scene.previewDerived.key == "mu_lin") &&
                  std::isfinite(scene.previewDerived.value));
            const auto count = scene.items.size();
            scene.readout(w.results[drag.selected]);
            CHECK(scene.items.size() > count && scene.items.back().text == quality(scene.preview.r2));
            for (const auto* metric : {&scene.preview, &scene.previewDerived}) {
                const Text expected = Text(metricName(metric->key)) + "   " + fmt(metric->value, 4, true) + " " +
                                      Text(metricUnit(metric->key));
                CHECK(std::any_of(scene.items.begin() + count, scene.items.end(),
                                  [&](const Item& item) { return item.text == expected; }));
            }
            CHECK(std::none_of(scene.items.begin() + count, scene.items.end(), [](const Item& item) {
                return item.mark == Mark::line || item.mark == Mark::dot;
            }));
            scene.items.resize(count);
            const auto& band = scene.bands[static_cast<size_t>(scene.dragging)];
            CHECK(live.x == band.screenX(scene.preview.value) && std::abs(live.x - saved.x) > .05 &&
                  live.y == saved.y);
            drag.key(w, 27, false);
            StudioTestAccess::layout(drag, w);
            CHECK(intercept().x == saved.x && intercept().y == saved.y && w.dirty() == dirty);
        }
    }
    const Override draft{"VT", "Forward", -5, -3};
    CHECK(!w.previewFit(0, draft).metrics.empty());
    auto& files = w.device(0)->files;
    files.front().path = "replaced.csv";
    CHECK(w.previewFit(0, draft).metrics.empty());
    files.clear();
    CHECK(w.previewFit(0, draft).metrics.empty());
}

void checkWorkbench(Workspace& w) {
    for (float width : {1080.f, 1280.f}) {
        Studio view;
        view.resize(width, 800);
        if (width < 1160) press(view, w, ui::Act::toggleInspector);
        view.hover(-1, -1);
        auto& scene = StudioTestAccess::layout(view, w);
        const auto open = target(view, w, ui::Act::open);
        const auto revision = scene.revision;
        view.animationsEnabled = true;
        for (double time : {0., 200.}) {
            CHECK(view.hover(time ? -1.f : open.x + 4, time ? -1.f : open.y + 4));
            for (double step : {0., 70., 140.}) {
                view.advanceAnimations(time + step);
                scene.build(w);
                CHECK(scene.revision == revision);
                CHECK(view.animating() == (step < 140.));
            }
        }
        view.animationsEnabled = false;
        for (auto action : {ui::Act::toggleRail, ui::Act::guide, ui::Act::theme, ui::Act::compare, ui::Act::save,
                            ui::Act::edit}) {
            const auto r = target(view, w, action);
            CHECK(view.hover(r.x + 4, r.y + 4));
            scene.build(w);
            const auto control = std::ranges::find(scene.targets, action, &ui::Target::act);
            CHECK(control != scene.targets.end() && control->feedback != ui::Feedback::none);
            const auto& plate = scene.items[control->first + (action == ui::Act::compare)];
            CHECK(plate.r.w == r.w &&
                  plate.color == scene.colors[action == ui::Act::edit ? ui::gray : ui::selectedFill]);
            CHECK(view.hover(-1, -1));
            scene.build(w);
            CHECK(scene.revision == revision && !view.animating());
            CHECK(action == ui::Act::edit ? plate.color == scene.colors[ui::edge] : !plate.r.w);
        }
        view.invalidate();
        scene.build(w);
        CHECK(scene.revision != revision);
    }
    checkEditorFocus(w);
    checkThemeAndFocus(w);
    checkContrast(w);
    checkThresholdDrag();
    checkSessionPill(w);
    checkActionButtons(w);
    checkScenes(w);
    checkSummaryPopulations();
    checkTlmScopeSelection();
    const auto output =
        std::find_if(w.results.begin(), w.results.end(), [](const auto& r) { return r.family == "Output"; });
    const auto group = std::find_if(w.results.begin(), w.results.end(),
                                    [](const auto& r) { return r.family == "TLM" && r.source.empty(); });
    CHECK(output != w.results.end() && group != w.results.end());
    Workspace empty;
    Studio view;
    tabularFigures(view.measurer());
    struct Size {
        unsigned width, height, dpi;
    };
    for (auto [width, height, dpi] :
         {Size{1024, 680, 96}, Size{1280, 800, 96}, Size{1440, 900, 96}, Size{1920, 1080, 96},
          Size{1536, 1020, 144}, Size{1920, 1200, 144}, Size{2400, 1350, 144}, Size{2880, 1620, 144},
          Size{2048, 1360, 192}, Size{2560, 1600, 192}, Size{3840, 2160, 192}}) {
        view.resize(float(width) * 96 / dpi, float(height) * 96 / dpi);
        {
            for (size_t tab = 0; tab < 3; ++tab) {
                const bool tlm = tab == 2;
                const auto header = [&](Workspace& state, size_t selected) {
                    view.tlm = tlm;
                    view.selected = selected;
                    Studio::Impl workbench(view);
                    workbench.width = float(width) * 96 / dpi;
                    workbench.height = float(height) * 96 / dpi;
                    workbench.compactInspector = workbench.width < 1160;
                    workbench.build(state);
                    layoutChecks(view.layout);
                    CHECK(std::count_if(workbench.targets.begin(), workbench.targets.end(), [](const auto& t) {
                              return t.act == ui::Act::workspace;
                          }) == (state.results.empty() ? 0 : 2));
                    Vector<StudioRect> boxes;
                    if (workbench.scrub.w) boxes.push_back(workbench.scrub);
                    const auto& drawer = view.layout.drawer;
                    const auto& fit = view.layout.bar;
                    for (const auto& target : workbench.targets) {
                        const auto& r = target.r;
                        if ((drawer.contains(r.x, r.y) && r.y < drawer.y + 34) ||
                            (fit.contains(r.x, r.y) && r.y < fit.y + 34)) {
                            if (fit.contains(r.x, r.y)) CHECK(r.h == 28 && r.y == 8);
                            if (target.act == ui::Act::toggleRail) CHECK(r.x == 12);
                            if (target.act == ui::Act::exports) CHECK(r.x + r.w == workbench.width - 138 - 12);
                            for (const auto& previous : boxes) CHECK(separate(previous, r));
                            boxes.push_back(r);
                        }
                    }
                    if (!state.results.empty()) {
                        // Shared column bounds contain header, row and footer marks, including
                        // the two separate text runs used for each mean and spread.
                        StudioRect columns[9]{};
                        float end = drawer.x;
                        int headings = 0;
                        for (const auto& item : workbench.items) {
                            if (item.mark != ui::Mark::text || !drawer.contains(item.r.x, item.r.y) ||
                                item.r.y < drawer.y + 34 || item.r.y >= drawer.y + 65)
                                continue;
                            CHECK(headings < 9);
                            if (headings) CHECK(item.r.x - end >= 11.99f);
                            columns[headings++] = item.r;
                            end = item.r.x + item.r.w;
                        }
                        CHECK(headings == 9);
                        for (const auto& item : workbench.items) {
                            if (item.mark != ui::Mark::text || !drawer.contains(item.r.x, item.r.y) ||
                                item.r.y < drawer.y + 65)
                                continue;
                            CHECK(std::ranges::any_of(columns, [&](StudioRect cell) {
                                return item.r.x >= cell.x && item.r.x + item.r.w <= cell.x + cell.w + .01f;
                            }));
                        }
                    }
                    bool footer = false;
                    size_t traces = 0;
                    for (const auto& mark : workbench.items) {
                        if (mark.mark == ui::Mark::trace || mark.mark == ui::Mark::fit) {
                            CHECK(contrast(mark.color, workbench.colors[ui::surface]) >= 3);
                            if (mark.mark == ui::Mark::trace) ++traces;
                        }
                        if (mark.mark != ui::Mark::text) continue;
                        if (mark.text.starts_with("Overall (n = ")) {
                            footer = true;
                            CHECK(mark.r.y >= drawer.y + drawer.h - 34);
                        }
                        if (tab == 0 && mark.r.y >= drawer.y + drawer.h - 34 &&
                            mark.text.starts_with("Overall (n = "))
                            CHECK(mark.text == "Overall (n = 6)");
                        if (state.results.empty()) CHECK(mark.text != "Device" && mark.text != "Status");
                        for (auto key : {"Cohort", "House", "auto-routed", "Batch CLI", "Characterization Studio",
                                         "mu_sat", "Ion/Ioff", "RcW", " VT ", "VGS="})
                            CHECK(mark.text.find(key) == Text::npos);
                        if (drawer.contains(mark.r.x, mark.r.y) && mark.text != "No results for this view.") {
                            const auto used = textWidth(view.measurer(), mark);
                            if (used > mark.r.w + .01f)
                                std::fprintf(stderr, "Clipped at %u DPI (%u x %u): %s (%.1f > %.1f DIP)\n", dpi,
                                             width, height, mark.text.c_str(), used, mark.r.w);
                            CHECK(used <= mark.r.w + .01f);
                        }
                    }
                    if (!state.results.empty()) {
                        constexpr Str headings[][9]{
                            {"Device", "µ_{sat} (cm²/V·s)", "r_{sat} (%)", "V_{TH} (V)", "V_{on} (V)",
                             "SS (mV/dec)", "I_{on}/I_{off}", "ΔV_{TH} (V)", "Status"},
                            {"Device", "V_{GS} (V)", "R_{on} (kΩ)", "g_{ohmic} (µS)", "r_{o} (MΩ)", "g_{ds} (µS)",
                             "V_{A} (V)", "λ (V⁻¹)", "Status"},
                            {"Group", "V_{GS} (V)", "R_{c}·W (Ω·cm)", "R_{sh} (Ω/sq)", "L_{T} (µm)",
                             "µ_{0} (cm²/V·s)", "R_{c} (Ω)", "2R_{c} (Ω)", "Status"}};
                        size_t column = 0;
                        for (const auto& m : workbench.items)
                            if (m.mark == ui::Mark::text && m.r.x >= drawer.x && m.r.y >= drawer.y + 34 &&
                                m.r.y < drawer.y + 65 && m.r.x < drawer.x + drawer.w) {
                                if (m.text == "Copy") {
                                    CHECK(containsRect(target(view, state, ui::Act::copy), m.r));
                                    continue;
                                }
                                CHECK(column < 9 && Str(headings[tab][column]).starts_with(m.text));
                                ++column;
                            }
                        CHECK(column == 9);
                    }
                    if (tab == 0 && &state == &w) {
                        CHECK(std::ranges::count_if(workbench.items,
                                                    [](const auto& m) { return m.text.ends_with(" (5)"); }) == 2);
                        CHECK(std::ranges::any_of(workbench.items,
                                                  [](const auto& m) { return m.text == "|I_{D}|, |I_{G}| (A)"; }));
                        float baseline = 0;
                        size_t means = 0, spreads = 0;
                        for (const auto& m : workbench.items) {
                            if (m.mark != ui::Mark::text || !drawer.contains(m.r.x, m.r.y) ||
                                m.r.y < drawer.y + drawer.h - 34)
                                continue;
                            const float y = m.r.y + workbench.measure.layout(m.text, m.size, m.flags & 1).baseline;
                            if (baseline) CHECK(std::abs(y - baseline) < .01f);
                            baseline = y;
                            if (m.flags & 1) ++means;
                            if (m.text.starts_with("± ") || m.text.starts_with("×/÷ ")) ++spreads;
                        }
                        CHECK(means == 8 && (drawer.w < 1250 || spreads == 7));
                        const auto branch = [&](size_t i) {
                            auto button =
                                std::find_if(workbench.targets.begin(), workbench.targets.end(),
                                             [&](auto& t) { return t.act == ui::Act::branch && t.index == i; });
                            CHECK(button != workbench.targets.end());
                            workbench.activate(state, *button);
                            workbench.build(state);
                        };
                        const auto overlay = [&] {
                            return std::count_if(workbench.items.begin(), workbench.items.end(), [](auto& m) {
                                return m.mark == ui::Mark::trace && m.color == 0x5c315ccb;
                            });
                        };
                        branch(1);
                        CHECK(workbench.bands.front().branch == "Backward" && overlay() == 0);
                        branch(workbench.branches.size());
                        CHECK(workbench.bands.front().branch == "Backward" && overlay() == 2);
                        branch(0);
                        CHECK(workbench.bands.front().branch == "Forward" && overlay() == 0);
                    }
                    CHECK(footer == !state.results.empty());
                    if (&state == &w && !tlm && tab == 1) CHECK(traces == 6);
                    if (state.results.empty()) CHECK(boxes.size() == 2 && drawer.h == 0);
                };
                header(empty, 0);
                header(w, tlm        ? size_t(group - w.results.begin())
                          : tab == 1 ? size_t(output - w.results.begin())
                                     : 0);
            }
        }
    }
}

void checkTextLayout(const Workspace& fixture) {
    using namespace ui;
    Workspace w = fixture;
    auto& lot = w.session.cohorts.front();
    lot.substrates.front().devices.front().name = "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW";
    lot.geometry.ciSource = "Manual";
    lot.geometry.ci = .001234;
    w.fallbackVds = -12.55;
    w.recompute();
    Studio view;
    view.sessionName = "A long session name with wide WWW characters.paramex";
    auto& state = StudioTestAccess::layout(view, w);
    bool passed = true;
    auto audit = [&](bool guide) {
        state.build(w);
        struct Run {
            StudioRect r;
            Text text;
        };
        Vector<Run> runs;
        bool overlay = false;
        for (const auto& mark : state.items) {
            if (state.compactInspector && state.overlayOpen && mark.mark == Mark::elevation &&
                mark.r.x == view.layout.inspector.x)
                runs.clear();
            // Pinned chrome and the clipped, scrollable page occupy separate planes.
            if (overlay && mark.mark == Mark::endClip) runs.clear();
            if (mark.mark == Mark::fill && mark.color == state.colors[surface] && mark.r.x == state.guideBox.x &&
                mark.r.h == state.guideBox.h)
                overlay = true;
            if (guide != overlay) continue;
            Text value = mark.text;
            int align = mark.flags >> 2;
            bool bold = (mark.flags & 1) != 0;
            if (mark.mark == Mark::boundText) {
                const auto& b = state.bands[static_cast<size_t>(mark.flags / 2)];
                value = boundValue((mark.flags & 1) ? b.right : b.left) + mark.text;
                align = mark.inspectorBound || (mark.flags & 1) ? 0 : 2;
                bold = mark.inspectorBound;
            } else if (mark.mark == Mark::fitText) {
                align = 2;
                bold = false;
            } else if (mark.mark != Mark::text)
                continue;
            std::string_view lines = value;
            float y = mark.r.y;
            while (!lines.empty()) {
                const auto end = lines.find('\n');
                auto line = lines.substr(0, end);
                float used = state.measure.advance(line, mark.size, bold);
                float x = mark.r.x + (mark.r.w - used) * (align == 2 ? 1.f : align == 1 ? .5f : 0.f);
                if (used > mark.r.w + .03f || x < -.03f || x + used > state.width + .03f) {
                    std::fprintf(stderr, "Clipped at %.0fx%.0f: %.*s (%.2f in %.2f)\n", state.width, state.height,
                                 int(line.size()), line.data(), used, mark.r.w);
                    passed = false;
                }
                // Compare horizontal neighbours on the same baseline, including
                // aligned labels/values, legend entries and the split footer statistics.
                for (const auto& prev : runs)
                    if (std::abs(y - prev.r.y) < 3 && x < prev.r.x + prev.r.w - .04f &&
                        prev.r.x < x + used - .04f) {
                        std::fprintf(stderr, "Overlap at %.0fx%.0f: %s / %.*s\n", state.width, state.height,
                                     prev.text.c_str(), int(line.size()), line.data());
                        passed = false;
                    }
                runs.push_back({{x, y, used, mark.size}, Text(line)});
                if (end == lines.npos) break;
                lines.remove_prefix(end + 1);
                y += mark.size * 1.3f;
            }
        }
    };
    for (float width : {1024.f, 1050.f, 1089.f, 1090.f, 1280.f, 1440.f, 1600.f})
        for (float height : {680.f, 900.f}) {
            view.resize(width, height);
            view.key(w, '1', false);
            audit(false);
            press(view, w, Act::ivView, 1);
            audit(false);
            view.key(w, '2', false);
            audit(false);
            view.key(w, '1', false);
            press(view, w, Act::ivView, 0);
            if (state.compactInspector) press(view, w, Act::toggleInspector);
            if (!state.stackOpen) press(view, w, Act::source);
            audit(false);
            CHECK(separate(target(view, w, Act::edit, size_t(Field::ci)),
                           target(view, w, Act::edit, size_t(Field::epsilon))));
            if (state.compactInspector) press(view, w, Act::toggleInspector);
            press(view, w, Act::guide);
            for (size_t page = 0; page < 4; ++page) {
                audit(true);
                view.key(w, 39, false);
            }
            view.cancel();
        }
    view.resize(1024, 680);
    auto hasText = [&](Str text) {
        return std::any_of(state.items.begin(), state.items.end(),
                           [&](const auto& mark) { return mark.mark == Mark::text && mark.text == text; });
    };
    press(view, w, Act::guide);
    audit(true);
    CHECK(hasText(Text("v").append(appVersion)) && hasText("Check for updates"));
    CHECK(press(view, w, Act::checkUpdate) == StudioAction::checkUpdate);
    view.updateState = UpdateView::checking;
    view.invalidate();
    audit(true);
    CHECK(hasText("Checking…") && std::none_of(state.targets.begin(), state.targets.end(),
                                               [](const auto& t) { return t.act == Act::checkUpdate; }));
    view.updateState = UpdateView::current;
    view.invalidate();
    audit(true);
    CHECK(hasText("Up to date") && press(view, w, Act::checkUpdate) == StudioAction::checkUpdate);
    view.cancel();
    view.updateVersion = "3.0.0";
    view.invalidate();
    audit(false);
    press(view, w, Act::guide);
    audit(true);
    CHECK(hasText("Restart to v3.0.0") && separate(target(view, w, Act::restartUpdate), state.guideClose()));
    CHECK(press(view, w, Act::restartUpdate) == StudioAction::restartUpdate);
    CHECK(passed);
}
} // namespace px::test
