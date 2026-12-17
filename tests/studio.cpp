#include "studio_fixture.h"
#include "platform/files.h"
#include "platform/surface.h"

void checkApplicationIcon();
void checkWindowing(const px::Text& directory);

void test_studio() {
    using namespace px;
    using namespace px::test;
    checkApplicationIcon();
    Fixture data;
    checkWindowing(pathText(data.dir));
    // Reuse dynamic buffers and switch static glyph tables between draws.
    auto draw = [](Painter& p, float, float, void* warm) {
        Point points[]{{2, 2}, {10, 10}, {18, 2}};
        static constexpr uint8_t small[]{1, 0, 0, 66, 8, 0, 0, 8}, large[]{1, 0, 0, 66, 12, 0, 0, 8};
        static constexpr uint16_t offsets[]{0, 8};
        GlyphPlacement placement[]{{0, 0, 0}};
        auto render = [&](std::span<const uint8_t> path) {
            p.path(points, 0x111111, 2, false);
            p.glyphs(22, 4, 1, 0x334455, path, offsets, placement);
        };
        if (warm) {
            render(small);
            render(small);
            p.fill(0, 0, 48, 24, 0xffffff);
        }
        points[1].y = 20;
        render(large);
        placement[0].y = 10;
        render(large);
    };
    Text raster;
    for (bool warm : {false, true}) {
        Text error;
        auto file = pathText(data.dir / (warm ? "warm.png" : "cold.png"));
        CHECK(writePreviewPng(file, 48, 24, 96, draw, warm ? &data : nullptr, error));
        auto bytes = readBytes(file, error);
        CHECK(error.empty() && !bytes.empty());
        if (warm)
            CHECK(bytes == raster);
        else
            raster = std::move(bytes);
    }
    auto& w = data.work;
    {
        const auto theme = pathText(data.dir / "settings/theme.txt");
        CHECK(!loadDarkTheme(theme));
        saveTheme(theme, true);
        CHECK(loadDarkTheme(theme));
        Text error;
        CHECK(writeBytes(theme, "  dark \r\n", error) && loadDarkTheme(theme));
        CHECK(writeBytes(theme, "dark mode\n", error) && !loadDarkTheme(theme));
        saveTheme(theme, false);
        CHECK(!loadDarkTheme(theme));
        saveTheme({}, true);
        CHECK(!loadDarkTheme({}));
        const Text file = pathText(data.dir / "settings/recent.json");
        Vector<Text> sessions;
        for (int i = 1; i <= 6; ++i) {
            auto path = pathText(data.dir / ("Lot " + std::to_string(i) + ".paramex"));
            CHECK(writeBytes(path, "{}", error));
            recordRecentSession(file, sessions, path);
        }
        recordRecentSession(file, sessions, pathText(data.dir / "LOT 3.PARamex"));
        CHECK(sessions.size() == 5 && loadRecentSessions(file) == sessions);
        constexpr std::string_view names[]{"LOT 3.PARamex", "Lot 6.paramex", "Lot 5.paramex", "Lot 4.paramex",
                                           "Lot 2.paramex"};
        for (size_t i = 0; i < sessions.size(); ++i) CHECK(fileName(sessions[i]) == names[i]);
        CHECK(fs::remove(data.dir / "Lot 5.paramex"));
        sessions.erase(sessions.begin() + 2);
        CHECK(loadRecentSessions(file) == sessions && readBytes(file, error).find("Lot 5") == Text::npos);
        const auto unicode = pathText(data.dir / L"測定.paramex");
        CHECK(writeBytes(unicode, "{}", error));
        recordRecentSession(file, sessions, unicode);
        auto expected = sessions;
        for (const auto& removed : {pathText(data.dir / "lot 4.PARamex"), unicode, sessions.back()}) {
            std::erase_if(expected, [&](const auto& p) { return samePath(removed, p, error); });
            removeRecentSession(file, sessions, removed);
            CHECK(error.empty() && sessions == expected && loadRecentSessions(file) == expected &&
                  exists(removed, error));
            const auto bytes = readBytes(file, error);
            removeRecentSession(file, sessions, removed);
            CHECK(sessions == expected && readBytes(file, error) == bytes);
        }
        for (const auto& path : expected) removeRecentSession(file, sessions, path);
        CHECK(sessions.empty() && loadRecentSessions(file).empty() &&
              readBytes(file, error).find(".paramex") == Text::npos);
        sessions = {unicode};
        removeRecentSession({}, sessions, unicode);
        CHECK(sessions.empty());
    }
    CHECK(w.results.size() >= 13 && w.results.front().family == "Transfer");
    {
        using namespace ui;
        Workspace doc = w;
        Studio view;
        view.resize(1024, 680);
        auto& ui = StudioTestAccess::layout(view, doc);
        CHECK(view.layout.inspector.w == 0 && view.layout.rail.w == 244);
        CHECK(view.layout.stage.w == 780 && view.layout.drawer.w == 780 && view.layout.drawer.h > 34);
        press(view, doc, Act::toggleInspector);
        ui.build(doc);
        CHECK(view.layout.stage.w == 780 && view.layout.inspector.x == 756);
        CHECK(!view.overSplit(900, view.layout.split.y + 1));
        CHECK(
            view.layout.inspector.contains(target(view, doc, Act::exclude).x, target(view, doc, Act::exclude).y));
        view.key(doc, 27, false);
        ui.build(doc);
        CHECK(!view.layout.inspector.w && !view.dark);
        view.key(doc, 'T', false);
        ui.build(doc);
        CHECK(view.dark && ui.colors[primary] == 0xe6eaf1 && ui.colors[surface] == 0x1c2533);
        press(view, doc, Act::theme);
        CHECK(!view.dark);
        view.openGuide();
        view.key(doc, 'T', false);
        CHECK(view.guideOpen && !view.dark && view.guideTab == 0);
        for (unsigned key = '1'; key <= '4'; ++key) {
            view.key(doc, key, false);
            CHECK(view.guideTab == key - '1' && !view.outputView && !view.tlm);
        }
        view.key(doc, 0x70, false);
        CHECK(!view.guideOpen);
        ui.build(doc);
        for (auto key : {"VT", "mu_sat", "r_sat", "SS", "Ion/Ioff", "DeltaVT"}) {
            CHECK(std::ranges::any_of(ui.items, [&](const Item& item) {
                return item.text == metricName(key) && item.r.y >= view.layout.stage.y &&
                       item.r.y + item.r.h <= view.layout.stage.y + 34 && item.r.x >= view.layout.stage.x;
            }));
        }
        CHECK(view.key(doc, 'C', true) == StudioAction::copy && press(view, doc, Act::copy) == StudioAction::copy);
        const auto copy = target(view, doc, Act::copy);
        CHECK(view.hover(-1, -1));
        ui.build(doc);
        CHECK(view.hover(copy.x + 5, copy.y + 5));
        ui.build(doc);
        CHECK(std::ranges::any_of(ui.items, [&](const Item& item) {
            return item.text == "Copy TSV" && item.color == ui.colors[shade];
        }));
        CHECK(view.hover(-1, -1));
        const auto tsv = view.resultsTsv(doc);
        CHECK(tsv.find("TFT A07\t") != Text::npos && tsv.find("Overall CoV (%)") != Text::npos);
        const auto vt = *findMetric(doc.results[0], "VT", "Forward");
        CHECK(tsv.find("\t" + number(vt.value) + "\t") != Text::npos);
        view.key(doc, 'X', false);
        CHECK(doc.results[0].excluded && doc.results[1].excluded && doc.dirty());
        const auto itemCount = ui.items.size(), targetCount = ui.targets.size();
        CHECK(view.resultsTsv(doc).find("\tExcluded\r\n") != Text::npos);
        CHECK(ui.dirty && ui.items.size() == itemCount && ui.targets.size() == targetCount);
        ui.build(doc);
        CHECK(std::ranges::find(ui.items, "Overall (n = 5)", &Item::text) != ui.items.end());
        press(view, doc, Act::toggleInspector);
        press(view, doc, Act::exclude);
        press(view, doc, Act::toggleInspector);
        CHECK(!doc.results[0].excluded && view.resultsTsv(doc) == tsv);
        view.readOnly = true;
        view.key(doc, 'X', false);
        CHECK(!doc.results[0].excluded);
        view.readOnly = false;
        auto inspect = [&](size_t index, Str label) {
            ui.build(doc);
            const auto area = ui.plots.at(index);
            const auto& points = ui.traces[area.trace].points;
            const auto sample = points[points.size() / 2];
            CHECK(view.hover(float(sample.x), float(sample.y)));
            const auto count = ui.items.size();
            ui.readout(doc.results[view.selected]);
            CHECK(ui.items.size() > count && ui.items[count].mark == Mark::line);
            CHECK(ui.items[count].r.y == float(sample.y) && ui.items[count + 1].r.x == float(sample.x));
            CHECK(std::any_of(ui.items.begin() + count, ui.items.end(), [&](const auto& item) {
                return item.text.starts_with(label) && area.frame.contains(item.r.x, item.r.y) &&
                       area.frame.contains(item.r.x + item.r.w, item.r.y + item.r.h);
            }));
            ui.items.resize(count);
            view.guideOpen = true;
            ui.readout(doc.results[view.selected]);
            CHECK(ui.items.size() == count);
            view.guideOpen = false;
            CHECK(view.hover(-1, -1));
            ui.readout(doc.results[view.selected]);
            CHECK(ui.items.size() == count);
        };
        inspect(0, "|I_{D}|");
        inspect(1, "|I_{G}|");
        auto& issues = doc.results[0].analysis.diagnostics;
        issues.emplace_back(Text(1400, 'x') + " check the final line");
        view.invalidate();
        ui.build(doc);
        const auto& notice = ui.railNotice;
        CHECK(notice.max > 0);
        view.wheel(doc, notice.box.x + 10, notice.box.y + 10, -24000);
        ui.build(doc);
        CHECK(std::ranges::any_of(ui.items, [](const Item& item) { return item.text.ends_with("final line"); }));
        issues.clear();
        auto curves = std::move(doc.results[0].analysis.curves);
        view.message = "Rail message\n" + Text(1400, 'x') + "\nEnd of rail";
        view.invalidate();
        ui.build(doc);
        CHECK(std::ranges::find(ui.items, "No valid curve", &Item::text) != ui.items.end());
        const float nx = notice.box.x + 10, ny = notice.box.y + 10;
        CHECK(view.layout.rail.contains(nx, ny) && notice.max > 2);
        view.wheel(doc, nx, ny, 24000);
        ui.build(doc);
        CHECK(notice.offset == 0 && std::ranges::find(ui.items, "Rail message", &Item::text) != ui.items.end());
        view.wheel(doc, nx, ny, -120, 2);
        ui.build(doc);
        CHECK(notice.offset == 2);
        view.wheel(doc, nx, ny, -24000);
        ui.build(doc);
        CHECK(notice.offset == notice.max &&
              std::ranges::find(ui.items, "End of rail", &Item::text) != ui.items.end());
        view.message.clear();
        doc.results[0].analysis.curves = std::move(curves);
        Text error;
        CHECK(doc.review(0, {"VT", "Forward", vt.xMin, vt.xMax, {}}, error));
        view.invalidate();
        const auto& plot = StudioTestAccess::layout(view, doc).plots.front();
        CHECK(plot.resetAct == Act::reset && plot.resetIndex == 0);
        const auto window = plot.manualWindow;
        const float x = window.x + window.w / 2, y = window.y + 30;
        view.down(doc, x, y, true);
        view.up(doc, x, y);
        CHECK(!doc.hasReview(0, "VT", "Forward"));
        press(view, doc, Act::ivView, 1);
        inspect(0, "V_{DS}");
        const auto* conductance = findMetric(doc.results[1], "gds", ui.branches[ui.gate]);
        CHECK(conductance &&
              view.resultsTsv(doc).find("\t" + number(conductance->value * 1e6) + "\t") != Text::npos);
        view.key(doc, '2', false);
        inspect(0, "R_{tot}·W");
        press(view, doc, Act::zoom, 1);
        inspect(0, "µ_{0}");
        const auto input = std::ranges::find(doc.results, "L10", &Result::device);
        const auto row = size_t(input - doc.results.begin());
        press(view, doc, Act::member, row);
        view.key(doc, 'X', false);
        CHECK(doc.results[row].excluded && findMetric(doc.results.back(), "Rsh", "VGS=1 V")->n == 3);
        view.key(doc, 'X', false);
        CHECK(!doc.results[row].excluded && findMetric(doc.results.back(), "Rsh", "VGS=1 V")->n == 4);
    }
    {
        Studio scene;
        scene.resize(1024, 680);
        const auto& layout = StudioTestAccess::layout(scene, w);
        CHECK(std::ranges::count(layout.items, "ParamEx", &ui::Item::text) == 1);
        scene.dragHover = true;
        scene.invalidate();
        StudioTestAccess::layout(scene, w);
        for (auto [width, height] : {std::pair{1024.f, 680.f}, {1280.f, 800.f}, {1920.f, 1080.f}}) {
            using namespace ui;
            scene.resize(width, height);
            StudioTestAccess::layout(scene, w);
            const auto mark = [&](Mark kind, Color color) -> const Item& {
                const auto i = std::ranges::find_if(
                    layout.items, [&](const Item& m) { return m.mark == kind && m.color == color; });
                CHECK(i != layout.items.end());
                return *i;
            };
            const R wash = mark(Mark::fill, 0x28315ccb).r;
            CHECK(wash.x == 0 && wash.y == 0 && wash.w == width && wash.h == height);
            const auto& ring = mark(Mark::highlight, layout.colors[accent]);
            CHECK(ring.size == Tokens::card && ring.r.x == 8 && ring.r.y == 8 && ring.r.w == width - 16 &&
                  ring.r.h == height - 16);
            const auto footerIt = std::ranges::find_if(layout.items, [&](const Item& item) {
                return item.mark == Mark::fill && item.color == layout.colors[raised] &&
                       item.r.x == scene.layout.drawer.x && item.r.h == 34;
            });
            CHECK(footerIt != layout.items.end());
            const auto& footer = *footerIt;
            CHECK(footer.r.y == height - 34 && footer.r.h == 34);
            bool scrollbar = false;
            for (const auto& item : layout.items) {
                if (item.mark == Mark::fill && item.color == layout.colors[gray] && item.r.w == 4) {
                    CHECK(item.r.x + item.r.w < scene.layout.drawer.x + scene.layout.drawer.w);
                    scrollbar = true;
                }
                if (item.text == "n=5" || item.text.starts_with("×/÷ "))
                    CHECK(item.r.y >= footer.r.y && item.r.y + item.r.h < height - 8.75f);
            }
            if (height == 680) CHECK(scrollbar);
            const R card{(width - 260) / 2, (height - 56) / 2, 260, 56};
            const auto sameCard = [&](const Item& i) {
                return i.r.x == card.x && i.r.y == card.y && i.r.w == card.w && i.r.h == card.h &&
                       i.size == Tokens::card;
            };
            CHECK(std::ranges::any_of(layout.items, [&](const Item& i) {
                return i.mark == Mark::fill && i.color == layout.colors[white] && sameCard(i);
            }));
            const auto title = std::ranges::find(layout.items, "Drop files or folders to add", &Item::text);
            const auto hint = std::ranges::find(layout.items, "Drop .paramex to open session", &Item::text);
            CHECK(title != layout.items.end() && hint != layout.items.end());
            CHECK(title->size == Tokens::title && (title->flags & 1) && title->color == layout.colors[primary]);
            CHECK(hint->size == Tokens::small && !(hint->flags & 1) && hint->color == layout.colors[muted]);
            CHECK(title->r.y >= card.y && title->r.y + title->r.h < hint->r.y &&
                  hint->r.y + hint->r.h <= card.y + card.h);
        }
        scene.dragHover = false;
        scene.resize(1024, 680);
        scene.invalidate();
        auto checkDot = [&](const StudioRect& r, unsigned ink) {
            CHECK(std::ranges::any_of(layout.items, [&](const auto& mark) {
                return mark.mark == ui::Mark::dot && r.contains(mark.r.x, mark.r.y) && mark.color == ink;
            }));
        };
        for (auto [name, ink] :
             {std::pair{"TFT A01", 0x36765au}, {"TFT A03", 0x8a6415u}, {"TFT A04", 0xa23b52u}}) {
            auto row = std::ranges::find(w.results, name, &Result::device);
            CHECK(row != w.results.end());
            checkDot(target(scene, w, ui::Act::device, size_t(row - w.results.begin())), ink);
        }
        Workspace states = w;
        states.cohort(0)->geometry.widthUm = missing;
        states.recompute();
        scene.invalidate();
        CHECK(ui::status(states.results.front()) == ui::State::geometry);
        checkDot(target(scene, states, ui::Act::device, 0), 0x8a6415u);
        scene.key(w, '2', false);
        for (bool rejected : {false, true}) {
            if (rejected) {
                Text error;
                states = w;
                CHECK(states.setFallbackVds(.2, error));
                scene.invalidate();
            }
            const auto group = target(scene, rejected ? states : w, ui::Act::group);
            checkDot(group, rejected ? 0xa23b52u : 0x8a6415u);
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
        scene.resize(1024, 680);
        const auto row = target(scene, doc, ui::Act::device);
        scene.hover(row.x + row.w - 15, row.y + 13);
        const auto& hovered = StudioTestAccess::layout(scene, doc).items;
        CHECK(std::ranges::any_of(
            hovered, [&](const auto& i) { return i.mark == ui::Mark::close && row.contains(i.r.x, i.r.y); }));
        CHECK(std::ranges::any_of(
            hovered, [&](const auto& i) { return i.mark == ui::Mark::dot && row.contains(i.r.x, i.r.y); }));
        CHECK(press(scene, doc, ui::Act::remove) == StudioAction::none);
        for (int pass = 0; pass < 2; ++pass) {
            CHECK(doc.results.empty() && doc.hasDocument());
            CHECK(scene.key(doc, 'S', true) == StudioAction::save);
            CHECK(scene.key(doc, 'S', true, true) == StudioAction::saveAs);
            CHECK(scene.key(doc, 'E', true) == StudioAction::none);
            press(scene, doc, ui::Act::save);
            CHECK(press(scene, doc, ui::Act::choice, size_t(StudioAction::save)) == StudioAction::save);
            CHECK(click(scene, doc, 70, 116) == StudioAction::none);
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
                csv += "DataValue," + number(-v) + "," + number(-1e-7 * (v < 1 ? std::pow(10., v - 1) : v * v)) +
                       ",1e-12\n";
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
        CHECK(writeBytes(
            opened,
            R"({"version":2,"cohorts":[{"name":"Audit","geometry":{"widthUm":200,"lengthUm":20,"ci":20},"substrates":[{"name":"S","devices":[{"name":"D","files":[{"path":"mixed-widths.csv","family":"Transfer"}]}]}]}]})",
            error));
        Workspace doc;
        CHECK(doc.load({&opened, 1}, error) && doc.results.size() == 3);
        CHECK(doc.load({&single, 1}, error) && doc.save(opened, error) && doc.load({&opened, 1}, error));
        CHECK(!std::isfinite(doc.device(0)->geometry.widthUm) && !doc.dirty() && doc.results.size() == 4);
        Studio scene;
        scene.resize(1024, 900);
        press(scene, doc, ui::Act::toggleInspector);
        for (size_t i : {0, 1, 2}) {
            press(scene, doc, ui::Act::row, i);
            const double width = widths[i];
            CHECK(scene.selected == i && doc.results[i].fitGeometry->widthUm == width);
            const auto& layout = StudioTestAccess::layout(scene, doc);
            const auto cell = target(scene, doc, ui::Act::edit, size_t(ui::Field::width));
            CHECK(std::ranges::any_of(layout.items, [&](const auto& item) {
                return cell.contains(item.r.x, item.r.y) && item.text == number(width) &&
                       item.color == layout.colors[ui::primary];
            }));
            CHECK(std::ranges::any_of(layout.items, [&](const auto& item) {
                return cell.contains(item.r.x, item.r.y) && item.text == "µm" &&
                       item.color == layout.colors[ui::muted] && item.size == 11 && item.flags >> 2 == 2 &&
                       item.r.x + item.r.w == cell.x + cell.w - 9;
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
        press(scene, doc, ui::Act::apply);
        CHECK(doc.save(opened, error) && doc.load({&opened, 1}, error));
        for (const auto& r : doc.results)
            CHECK(r.fitGeometry->widthUm == 250); // Also overrides per-sweep metadata.
    }
    {
        Text error;
        Workspace doc = w;
        auto& substrates = doc.session.cohorts.front().substrates;
        auto& transfer = substrates.front().devices[1];
        transfer.geometry.widthUm = 230;
        transfer.geometry.lengthUm = 23;
        auto& tlmDevices = substrates.back().devices;
        tlmDevices.front().name = transfer.name; // Device names are local to their substrate.
        constexpr double lengths[]{10, 20, 40, 80};
        // Device override, sweep metadata, numeric parent folder, and source override.
        constexpr const char* sources[]{"device.csv", "metadata.csv", "40/trace.csv", "L81.csv"};
        CHECK(fs::create_directory(data.dir / "40"));
        for (size_t i = 0; i < std::size(lengths); ++i) {
            auto& d = tlmDevices[i];
            auto& f = d.files.front();
            auto csv = readBytes(pathText(data.dir / f.path), error);
            const auto header = csv.find('\n');
            CHECK(header != Text::npos);
            csv.insert(header + 1,
                       i == 1 ? "MetaData,Length,20 um\nMetaData,Width,210 um\n" : "MetaData,Width,210 um\n");
            d.geometry.widthUm = i == 0 ? 210 : missing;
            if (i != 0) d.geometry.lengthUm = missing;
            if (i == 3) f.lengthUm = lengths[i];
            f.path = sources[i];
            f.sha256.clear();
            CHECK(writeBytes(pathText(data.dir / f.path), csv, error));
        }
        const auto path = pathText(data.dir / "mixed-transfer-tlm.paramex");
        CHECK(doc.save(path, error) && doc.load({&path, 1}, error));
        auto checkTlm = [&](const Workspace& state, double width) {
            for (size_t i = 0; i < std::size(lengths); ++i) {
                auto r = std::ranges::find(state.results, sources[i], &Result::source);
                CHECK(r != state.results.end() && r->family == "TLM" && r->fitGeometry);
                CHECK(r->lengthUm == lengths[i] && r->fitGeometry->lengthUm == lengths[i]);
                CHECK(r->fitGeometry->widthUm == width);
            }
            auto group = std::ranges::find_if(
                state.results, [](const Result& r) { return r.family == "TLM" && r.source.empty(); });
            CHECK(group != state.results.end());
            for (int gate = 1; gate <= 10; ++gate) {
                const auto* fit = ui::findMetric(*group, "Rsh", "VGS=" + std::to_string(gate) + " V");
                CHECK(fit && fit->status == "Auto" && std::isfinite(fit->value) && fit->n == std::size(lengths));
            }
        };
        checkTlm(doc, 210);
        Studio scene;
        scene.resize(1024, 680);
        press(scene, doc, ui::Act::toggleInspector);
        CHECK(!scene.tlm && doc.results[scene.selected].family == "Transfer");
        for (int width : {320, 480}) {
            const int length = width / 10;
            for (auto [field, value] : {std::pair{ui::Field::width, width}, {ui::Field::length, length}}) {
                CHECK(press(scene, doc, ui::Act::edit, size_t(field)) == StudioAction::edit);
                CHECK(scene.commit(doc, std::to_string(value), error));
            }
            CHECK(press(scene, doc, ui::Act::apply) == StudioAction::none && doc.dirty());
            Text fingerprint;
            CHECK(doc.save(path, error, &fingerprint));
            doc.markSaved(path, std::move(fingerprint));
            Workspace reopened;
            CHECK(reopened.load({&path, 1}, error) && !reopened.dirty());
            for (const auto* state : {&doc, &reopened}) {
                checkTlm(*state, width);
                for (const auto& r : state->results)
                    if (r.family == "Transfer" && r.fitGeometry)
                        CHECK(r.fitGeometry->widthUm == width && r.fitGeometry->lengthUm == length);
            }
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
            for (auto branch : {"Forward", "Backward"}) {
                const auto* von = ui::findMetric(r, "Von", branch);
                CHECK(von && !std::isfinite(von->value) && von->reason == "Turn-on is masked by gate leakage.");
            }
        } else if (r.device == "TFT A04") {
            CHECK(r.analysis.metrics.empty() && !r.analysis.diagnostics.empty());
            Studio failed;
            failed.selected = size_t(&r - w.results.data());
            failed.resize(1024, 680);
            press(failed, w, ui::Act::toggleInspector);
            const auto& scene = StudioTestAccess::layout(failed, w);
            const auto message = ui::diagnosticText(r.analysis.diagnostics.front());
            CHECK(std::ranges::any_of(scene.items, [&](const auto& item) {
                return item.text == message && failed.layout.stage.contains(item.r.x, item.r.y);
            }));
            CHECK(std::ranges::any_of(scene.items, [&](const auto& item) {
                return !item.text.empty() && message.starts_with(item.text) &&
                       failed.layout.rail.contains(item.r.x, item.r.y);
            }));
            CHECK(std::ranges::none_of(scene.targets, [](const auto& t) {
                return t.act == ui::Act::edit && t.index == size_t(ui::Field::fallback);
            }));
        }
    }
    {
        Workspace doc = w;
        Text error;
        CHECK(doc.setRegime(0, Regime::lin, error) && ui::findMetric(doc.results[0], "r_lin", "Forward"));
        CHECK(doc.setExcluded(0, true, error) && doc.dirty());
        CHECK(doc.results[0].excluded && doc.results[1].excluded); // A01 transfer and output.
        for (const auto& avg : deviceAverages(doc.results)) CHECK(avg.result->device != "TFT A01");
        CHECK(doc.setExcluded(0, false, error) && !doc.results[1].excluded);
        CHECK(doc.setRegime(0, Regime::auto_, error) && ui::findMetric(doc.results[0], "r_sat", "Forward"));
        CHECK(!doc.setExcluded(doc.results.size(), true, error) && !error.empty());
        const auto input = std::ranges::find(doc.results, "L10", &Result::device);
        CHECK(input != doc.results.end());
        const auto row = size_t(input - doc.results.begin());
        CHECK(doc.setExcluded(row, true, error) && doc.results[row].excluded);
        const auto* sheet = ui::findMetric(doc.results.back(), "Rsh", "VGS=1 V");
        CHECK(sheet && std::isfinite(sheet->value) && sheet->n == 3);
    }
    CHECK(ui::diagnosticText("Turn-on bound unavailable because VT was rejected. (review: VT outlier)") ==
          "Turn-on bound unavailable because the threshold fit was rejected. (review: VT outlier)");
    {
        Workspace imported;
        Text error, outcome;
        const Text files[]{pathText(data.dir / "A01-transfer.csv"), pathText(data.dir / "A04-transfer.xlsx")};
        CHECK(imported.load(files, error, {}, &outcome));
        CHECK(outcome.starts_with("Files: 1 loaded, 1 rejected.") && outcome.find("Select") != Text::npos);
        Studio counts;
        counts.message = outcome;
        for (float width : {1024.f, 1280.f, 1600.f}) {
            counts.resize(width, 680);
            const auto& layout = StudioTestAccess::layout(counts, imported);
            CHECK(std::ranges::any_of(layout.items, [](const auto& item) { return item.text == "All 2"; }));
            CHECK(std::ranges::none_of(layout.items, [](const auto& item) {
                return item.text.starts_with("Devices") && item.text.ends_with("loaded");
            }));
        }
        auto partial = pathText(data.dir / "mixed.xlsx");
        auto bytes = writeWorkbook({{"Transfer", {{"VG", "ID [pA]"}, {0., 5.}, {1., 5.}, {2., 5.}}},
                                    {"TLM", {{"VG", "GateV", "ID"}, {1., 2., 3.}}}},
                                   error);
        CHECK(writeBytes(partial, bytes, error) && imported.load({&partial, 1}, error, {}, &outcome));
        CHECK(outcome.starts_with("Files: 0 loaded, 0 rejected, 1 partial."));
        CHECK(std::ranges::any_of(imported.results, [](const Result& r) {
            return r.sweep == "TLM" && r.analysis.metrics.empty() && !r.analysis.diagnostics.empty() &&
                   r.analysis.diagnostics.front().starts_with("Ambiguous");
        }));
        auto additional = pathText(data.dir / "A02-transfer.csv");
        CHECK(imported.load({&additional, 1}, error, {}, &outcome) && outcome == "Files: 1 loaded, 0 rejected");
    }
    {
        using namespace ui;
        Studio scene;
        scene.resize(1600, 1100);
        auto& state = StudioTestAccess::layout(scene, w);
        auto context = [&](StudioRect r) { return scene.contextAt(w, r.x + r.w / 2, r.y + r.h / 2); };
        auto selectedFill = [&](StudioRect r) {
            StudioTestAccess::layout(scene, w);
            return std::ranges::any_of(state.items, [&](const Item& i) {
                return i.mark == Mark::fill && i.color == Studio::Impl::themeColors[0][ui::selectedFill] &&
                       i.r.x == r.x && i.r.y == r.y && i.r.w == r.w && i.r.h == r.h;
            });
        };
        const auto device = target(scene, w, Act::device, 3);
        const auto sidebar = context(device);
        CHECK(sidebar && sidebar->scope == RemovalScope::device && sidebar->row == 3 && scene.selected == 3);
        const auto first = target(scene, w, Act::row, 0);
        CHECK(!selectedFill(first));
        scene.key(w, 'B', false);
        CHECK(state.branchIndex == 1);
        const auto table = context(first);
        CHECK(table && table->scope == RemovalScope::source && table->row == 0 && scene.selected == 0);
        CHECK(selectedFill(first) && state.branchIndex == 1 && state.bands.front().branch == "Backward");
        CHECK(context(target(scene, w, Act::member, 1)) && scene.selected == 1 && !scene.tlm && scene.outputView);
        auto checkGate = [&](size_t series, RemovalScope scope) {
            const auto& hits = StudioTestAccess::layout(scene, w).targets;
            const auto row = std::ranges::find_if(
                hits, [&](const Target& t) { return t.act == Act::row && t.series == series; });
            CHECK(row != hits.end() && state.gate != series);
            const auto r = row->r;
            const auto expected = row->index;
            const auto menu = context(r);
            CHECK(menu && menu->row == expected && menu->scope == scope && scene.selected == expected);
            CHECK(state.gate == series && selectedFill(r));
            const auto keyboard = scene.contextAt(w, -1, -1);
            CHECK(keyboard && keyboard->row == expected && state.gate == series);
        };
        checkGate(2, RemovalScope::source);
        checkGate(1, RemovalScope::source);
        scene.key(w, '2', false);
        press(scene, w, Act::sweep, 1);
        checkGate(2, RemovalScope::group);
        const auto group = target(scene, w, Act::fold);
        const auto member = target(scene, w, Act::member);
        CHECK(context(member) && w.results[scene.selected].family == "TLM" &&
              !w.results[scene.selected].source.empty());
        const auto groupMenu = context(group);
        CHECK(groupMenu && groupMenu->scope == RemovalScope::group && groupMenu->row == scene.selected &&
              state.folded.empty());
        scene.hover(member.x + 10, member.y + 10);
        const auto& hits = StudioTestAccess::layout(scene, w).targets;
        const auto remove = std::ranges::find_if(
            hits, [&](const Target& t) { return t.act == Act::remove && member.contains(t.r.x, t.r.y); });
        CHECK(remove != hits.end());
        const auto removeMenu = context(remove->r);
        CHECK(removeMenu && removeMenu->scope == RemovalScope::source && scene.selected == removeMenu->row &&
              !w.dirty());
    }
    checkWorkbench(w);
    checkTextLayout(w);
    checkControls(w);
    checkSweepIdentity(data.dir);
    checkPlotCases();
    {
        Workspace plain;
        Text error, csv = "Vg,Id\n";
        for (int i = -10; i <= 30; ++i) {
            const double v = i / 4.;
            csv += number(v) + "," + number(1e-7 * (v < 1 ? std::pow(10., v - 1) : v * v)) + "\n";
        }
        const auto path = pathText(data.dir / "plain.csv");
        CHECK(writeBytes(path, csv, error) && plain.load({&path, 1}, error));
        auto& g = plain.device(0)->geometry;
        g.ci = 10;
        g.widthUm = 100;
        g.lengthUm = 10;
        plain.recompute();
        Studio inspector;
        inspector.resize(1280, 800);
        for (auto bias : {"0.1", ""}) {
            const bool set = bias[0] != 0;
            CHECK(plain.results.front().condition.empty() == set);
            CHECK(press(inspector, plain, ui::Act::edit, size_t(ui::Field::fallback)) == StudioAction::edit);
            CHECK(inspector.commit(plain, bias, error));
            CHECK(set ? plain.results.front().condition.starts_with("Fallback VDS=")
                      : plain.results.front().condition.empty());
            const auto* m = ui::findMetric(plain.results.front(), set ? "mu_lin" : "mu_sat", "Forward");
            CHECK(m && std::isfinite(m->value));
        }

        using ui::Act;
        using ui::Field;
        plain.device(0)->geometry.widthUm = missing;
        plain.recompute();
        const Text savedPath = pathText(data.dir / "unset.paramex");
        auto saveClean = [&] {
            Text fingerprint;
            CHECK(plain.save(savedPath, error, &fingerprint));
            plain.markSaved(savedPath, std::move(fingerprint));
            CHECK(!plain.dirty());
        };
        saveClean();
        press(inspector, plain, Act::source);
        const auto& state = StudioTestAccess::layout(inspector, plain);
        auto edit = [&](Field field) {
            CHECK(press(inspector, plain, Act::edit, size_t(field)) == StudioAction::edit);
            CHECK(inspector.editValue.empty());
        };
        for (auto field : {Field::width, Field::epsilon, Field::thickness, Field::fallback}) {
            for (auto blank : {"", " ", "\t\r\n", "\v\f "}) {
                edit(field);
                CHECK(inspector.commit(plain, blank, error) && error.empty());
                CHECK(state.field == Field::none && !plain.dirty());
            }
            if (field == Field::fallback) continue;
            edit(field);
            for (auto invalid : {"abc", " -5 ", "0", "nan", "1e309"}) {
                CHECK(!inspector.commit(plain, invalid, error) && error == "Enter a finite positive number.");
                CHECK(state.field == field && !plain.dirty());
            }
            inspector.cancel();
        }
        press(inspector, plain, Act::addLayer);
        CHECK(!plain.dirty());
        for (auto field : {Field::epsilon, Field::thickness}) {
            CHECK(press(inspector, plain, Act::edit, size_t(field), 1) == StudioAction::edit);
            CHECK(inspector.editValue.empty() && inspector.commit(plain, "", error));
            CHECK(state.field == Field::none && !plain.dirty());
        }
        press(inspector, plain, Act::removeLayer, 1);
        edit(Field::width);
        CHECK(inspector.commit(plain, " 150 ", error) && plain.dirty());
        saveClean();
        CHECK(press(inspector, plain, Act::edit, size_t(Field::width)) == StudioAction::edit);
        CHECK(!inspector.commit(plain, " ", error) && state.field == Field::width && !plain.dirty());
        CHECK(inspector.commit(plain, "\t150.0 ", error) && state.field == Field::none && !plain.dirty());
        for (auto field : {Field::epsilon, Field::thickness}) {
            auto& geometry = plain.device(0)->geometry;
            geometry.layers = {{4, 100}};
            geometry.ci = 10;
            geometry.ciSource = "Manual";
            plain.recompute();
            inspector.invalidate();
            CHECK(press(inspector, plain, Act::edit, size_t(field)) == StudioAction::edit);
            CHECK(inspector.editValue == (field == Field::epsilon ? "4" : "100"));
            CHECK(inspector.commit(plain, inspector.editValue, error));
            CHECK(geometry.ciSource == "Stack" && std::abs(resolvedCi(geometry) - 35.4167512512) < 1e-8);
        }
    }
    {
        auto outputFirst = w;
        CHECK(outputFirst.results[1].family == "Output");
        std::swap(outputFirst.results[0], outputFirst.results[1]);
        Studio sourceOrder;
        sourceOrder.resize(1024, 680);
        sourceOrder.resetWorkspace(outputFirst);
        CHECK(sourceOrder.selected == 1 && !sourceOrder.outputView);
        Studio::Impl dataList(sourceOrder);
        dataList.lists(outputFirst);
        CHECK(dataList.tree[0].act == ui::Act::device && dataList.tree[0].row == 1);
        CHECK(dataList.tree.size() == 7);
        press(sourceOrder, outputFirst, ui::Act::device, 1);
        CHECK(sourceOrder.selected == 1 && outputFirst.results[sourceOrder.selected].family == "Transfer");
        press(sourceOrder, outputFirst, ui::Act::ivView, 0);
        CHECK(sourceOrder.selected == 0 && !sourceOrder.tlm && sourceOrder.outputView);
        outputFirst.results[0].device = "Output only";
        sourceOrder.invalidate();
        press(sourceOrder, outputFirst, ui::Act::device, 0);
        const auto& standalone = StudioTestAccess::layout(sourceOrder, outputFirst);
        CHECK(sourceOrder.selected == 0 && sourceOrder.outputView && standalone.devices.size() == 8);
        CHECK(std::ranges::count(standalone.targets, ui::Act::ivView, &ui::Target::act) == 2);
    }
    {
        Studio modeSwitch;
        modeSwitch.resize(1280, 800);
        press(modeSwitch, w, ui::Act::device, 2);
        CHECK(w.results[modeSwitch.selected].device == "TFT A02");
        press(modeSwitch, w, ui::Act::member, 1);
        CHECK(!modeSwitch.tlm && modeSwitch.outputView && w.results[modeSwitch.selected].device == "TFT A01");
        press(modeSwitch, w, ui::Act::device, 0);
        CHECK(w.results[modeSwitch.selected].family == "Transfer");
    }
    Studio view;
    view.resize(1280, 800);
    // Companion data can be inspected without moving it to a separate device.
    press(view, w, ui::Act::member, 1);
    CHECK(w.results[view.selected].family == "Output" && w.results[view.selected].device == "TFT A01");
    press(view, w, ui::Act::ivView, 0);
    CHECK(!view.outputView && w.results[view.selected].family == "Transfer");
    CHECK(view.key(w, 'O', true) == StudioAction::loadFiles && view.key(w, 'S', true) == StudioAction::save);
    CHECK(view.key(w, 'E', true) == StudioAction::bundle);
    CHECK(view.key(w, 'S', true, true) == StudioAction::saveAs);
    view.key(w, '2', false);
    CHECK(view.tlm);
    const auto& tlmLayout = StudioTestAccess::layout(view, w);
    CHECK(std::ranges::any_of(tlmLayout.items, [&](const auto& item) { return item.text == "TLM · 1"; }));
    view.key(w, '3', false);
    CHECK(view.tlm);
    view.key(w, '1', false);
    CHECK(!view.tlm);
    // Interactive targets keep their clicks. Gaps and the brand move the window.
    for (float width : {1024.f, 1280.f}) {
        view.resize(width, 800);
        auto open = target(view, w, ui::Act::open);
        auto exp = target(view, w, ui::Act::exports), help = target(view, w, ui::Act::guide);
        CHECK(view.layout.rail.contains(open.x, open.y) && view.layout.bar.contains(help.x, help.y));
        CHECK(exp.x + exp.w == width - 138 - 12 && separate(exp, help));
        CHECK(view.isCaptionDrag(80, 22) && view.isCaptionDrag(exp.x + exp.w + 6, 22));
        CHECK(!view.isCaptionDrag(80, 44) && !view.isCaptionDrag(width - 138, 22));
        CHECK(view.captionAt(width - 138, 0) == CaptionButton::minimize);
        CHECK(view.captionAt(width - 92, 22) == CaptionButton::maximize);
        CHECK(view.captionAt(width - 46, 43) == CaptionButton::close);
        CHECK(view.captionAt(width - 1, 44) == CaptionButton::none);
        for (const auto& t : StudioTestAccess::layout(view, w).targets)
            if (t.r.y < 44) CHECK(!view.isCaptionDrag(t.r.x + t.r.w / 2, 22) && t.r.x + t.r.w <= width - 150);
        press(view, w, ui::Act::open);
        auto files = target(view, w, ui::Act::choice, size_t(StudioAction::loadFiles));
        CHECK(files.x >= open.x && files.y + files.h < open.y && files.x + files.w <= width);
        CHECK(press(view, w, ui::Act::choice, size_t(StudioAction::loadFiles)) == StudioAction::loadFiles);
        CHECK(view.key(w, 'S', true) == StudioAction::save);
        CHECK(view.key(w, 'S', true, true) == StudioAction::saveAs);
    }
    press(view, w, ui::Act::guide);
    CHECK(view.guideOpen && view.key(w, 'O', true) == StudioAction::none);
    click(view, w, 640, 400);
    CHECK(view.guideOpen);
    view.key(w, 27, false);
    CHECK(!view.guideOpen);
    press(view, w, ui::Act::guide);
    click(view, w, 100, 100);
    CHECK(!view.guideOpen);
    press(view, w, ui::Act::guide);
    auto close = StudioTestAccess::layout(view, w).guideClose();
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
    CHECK(w.dirty() && d->overrides.size() == 1 && d->overrides.front().branch == "Backward");
    CHECK(d->overrides.front().reason.empty());
    CHECK(!ui::findMetric(w.results.front(), "VT", "Forward")->manual);
    const auto* moved = ui::findMetric(w.results.front(), "VT", "Backward");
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
    auto backwardVt = [](const Workspace& state) -> const Metric& {
        const auto& values = state.results.front().analysis.metrics;
        auto match = std::find_if(values.begin(), values.end(),
                                  [](auto& m) { return m.key == "VT" && m.branch == "Backward"; });
        CHECK(match != values.end());
        return *match;
    };
    CHECK(backwardVt(reopened).manual && backwardVt(reopened).xMax == moved->xMax);
    Studio restoredView;
    restoredView.resize(1280, 800);
    restoredView.key(reopened, 'B', false);
    press(restoredView, reopened, ui::Act::reset);
    CHECK(reopened.device(0)->overrides.empty());
    CHECK(backwardVt(reopened).status == "Auto" && std::isfinite(backwardVt(reopened).value));
    view.key(w, 'A', false);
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
        for (size_t i : {0u, 1u}) {
            const auto bound = target(view, w, ui::Act::bound, i * 2 + 1);
            const auto reset = i ? ssReset : vtReset;
            CHECK(reset.x >= bound.x + bound.w && reset.y <= bound.y && bound.y + bound.h <= reset.y + reset.h);
        }
    }
    view.resize(1280, 800);
    press(view, w, ui::Act::reset, 1);
    CHECK(ui::findMetric(w.results.front(), "SS", "Forward")->status == "Auto");
    CHECK(w.hasReview(0, "VT", "Forward") && w.hasReview(0, "VT", "Backward"));
    press(view, w, ui::Act::reset, 0);
    CHECK(!w.hasReview(0, "VT", "Forward") && w.hasReview(0, "VT", "Backward"));

    // The first gate step stops at -9 V. Handles on the next gate step
    // must still reach its measured saturation interval out to -18 V.
    auto output = std::find_if(w.results.begin(), w.results.end(), [](auto& r) { return r.family == "Output"; });
    CHECK(output != w.results.end());
    press(view, w, ui::Act::ivView, size_t(output - w.results.begin()));
    CHECK(!view.tlm && view.outputView && view.selected == size_t(output - w.results.begin()));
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
    view.key(w, '2', false);
    CHECK(view.tlm);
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
    CHECK(press(view, w, ui::Act::edit, size_t(ui::Field::fallback)) == StudioAction::edit);
    CHECK(!view.commit(w, "0", error));
    CHECK(view.commit(w, "0.2", error) && w.fallbackVds == .2);
    // The 80 µm device now uses 200 mV; it must not be pooled with the measured 100 mV devices.
    CHECK(!std::isfinite(lengthPoint(80)) && !std::isfinite(lengthPoint(20)));
    CHECK(std::ranges::any_of(w.results[view.selected].analysis.diagnostics, [](const Text& message) {
        return message.find("Mixed TLM drain conditions") != Text::npos;
    }));
    CHECK(w.setFallbackVds(.1, error) && lengthPoint(80) == fallbackPoint && lengthPoint(20) == measuredPoint);

    press(view, w, ui::Act::workspace, 0);
    CHECK(!view.tlm);
    CHECK(ui::fmt(7.77e8, 3) == "7.77 × 10⁸" && ui::fmt(-2.49e-7, 3) == "−2.49 × 10⁻⁷");
    CHECK(ui::quality(.99995) == "R² >0.9999" && ui::quality(.99994) == "R² 0.9999" &&
          ui::quality(.99983) == "R² 0.9998" && ui::fmt(1000, 3) == "1000");
    CHECK(ui::fmt(.001, 3) == "0.001" && ui::fmt(100000, 3) == "1 × 10⁵");
    CHECK(ui::fmt(.6, 3, true) == "0.600" && ui::fmt(1.7e8, 3, true) == "1.70 × 10⁸" &&
          ui::fmt(100, 3, true) == "100" && ui::fmt(1000, 3, true) == "1000" && ui::fmt(4, 3, true) == "4.00");
    constexpr StudioAction actions[]{StudioAction::png,     StudioAction::svg,    StudioAction::tsv,
                                     StudioAction::session, StudioAction::bundle, StudioAction::xlsx,
                                     StudioAction::csv};
    for (auto a : actions) {
        press(view, w, ui::Act::exports);
        CHECK(press(view, w, ui::Act::choice, size_t(a)) == a);
    }
    const float closedHeight = view.layout.inspector.h;
    auto edit = [&](ui::Field f, const char* value) {
        CHECK(press(view, w, ui::Act::edit, size_t(f)) == StudioAction::edit);
        CHECK(view.commit(w, value, error));
    };
    edit(ui::Field::width, "320");
    edit(ui::Field::length, "32");
    edit(ui::Field::ci, "40.25");
    const auto& manual = w.device(view.selected)->geometry;
    CHECK(manual.ciSource == "Manual" && resolvedCi(manual) == 40.25);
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
    inherited.geometry.extra = R"("globalWL":1,"note":7)"; // Older sessions copied defaults into devices.
    specific.geometry.widthUm = 123;
    specific.geometry.lengthUm = 17;
    specific.files.front().lengthUm = 13;
    CHECK(press(view, w, ui::Act::apply) == StudioAction::none);
    CHECK(lot.geometry.widthUm == 320 && lot.geometry.lengthUm == 32);
    CHECK(!std::isfinite(inherited.geometry.widthUm) && !std::isfinite(inherited.geometry.lengthUm));
    CHECK(inherited.geometry.extra == R"("note":7)" &&
          inheritGeometry(lot.geometry, inherited.geometry).widthUm == 320);
    CHECK(!std::isfinite(specific.geometry.widthUm) && !std::isfinite(specific.geometry.lengthUm));
    CHECK(specific.files.front().lengthUm == 13 && w.session.cohorts.back().geometry.widthUm == 420);
    CHECK(!std::isfinite(manual.widthUm) && !std::isfinite(manual.lengthUm) && manual.ci == 40.25);
    edit(ui::Field::width, "360");
    specific.geometry.ci = 78;
    CHECK(press(view, w, ui::Act::applyLotCi) == StudioAction::none);
    CHECK(lot.geometry.ciSource == "Manual" && lot.geometry.ci == 40.25);
    CHECK(manual.widthUm == 360 && manual.ciSource.empty() && !std::isfinite(specific.geometry.ci));
    CHECK(w.results[view.selected].fitGeometry->ci == 40.25 && lot.geometry.widthUm == 320);
    press(view, w, ui::Act::source);
    CHECK(StudioTestAccess::layout(view, w).stackOpen && view.layout.inspector.h == closedHeight);
    edit(ui::Field::epsilon, "3.9");
    CHECK(w.device(view.selected)->geometry.ciSource.empty() && w.results[view.selected].fitGeometry->ci == 40.25);
    edit(ui::Field::thickness, "100");
    const auto& stack = w.device(view.selected)->geometry;
    CHECK(stack.ciSource == "Stack" && std::abs(resolvedCi(stack) - 34.53133246992) < 1e-8);
    press(view, w, ui::Act::addLayer);
    for (auto field : {ui::Field::epsilon, ui::Field::thickness}) {
        CHECK(press(view, w, ui::Act::edit, size_t(field), 1) == StudioAction::edit);
        CHECK(view.commit(w, "20", error));
    }
    press(view, w, ui::Act::addLayer); // Unused placeholder is not broadcast.
    CHECK(press(view, w, ui::Act::applyLotCi) == StudioAction::none);
    CHECK(lot.geometry.ciSource == "Stack" && lot.geometry.layers.size() == 2);
    CHECK(stack.widthUm == 360 && stack.ciSource.empty() && stack.layers.empty());
    for (const auto& r : w.results)
        if (r.fitGeometry) CHECK(std::abs(resolvedCi(*r.fitGeometry) - 885.41878128 / (100 / 3.9 + 1)) < 1e-8);
    // Editing one inherited value copies both complete layers onto the device.
    auto& local = w.device(view.selected)->geometry;
    local.ci = 20;
    local.ciSource = "Manual";
    CHECK(press(view, w, ui::Act::edit, size_t(ui::Field::epsilon), 0) == StudioAction::edit);
    CHECK(view.commit(w, "7.8", error));
    CHECK(local.ciSource == "Stack" && !std::isfinite(local.ci) && local.layers.size() == 2);
    CHECK(std::abs(resolvedCi(*w.results[view.selected].fitGeometry) - 885.41878128 / (100 / 7.8 + 1)) < 1e-8);
    press(view, w, ui::Act::removeLayer, 1);
    CHECK(std::abs(resolvedCi(*w.results[view.selected].fitGeometry) - 69.06266493984) < 1e-8);
    press(view, w, ui::Act::source);
    view.key(w, 0, false);
    CHECK(view.layout.inspector.h == closedHeight);
    view.key(w, '2', false);
    view.key(w, 0, false);
    CHECK(press(view, w, ui::Act::applyLotCi) == StudioAction::none && lot.geometry.ciSource == "Stack");
    const auto groupRow = target(view, w, ui::Act::group);
    view.hover(groupRow.x + 20, groupRow.y + 10);
    CHECK(press(view, w, ui::Act::remove) == StudioAction::none);
    CHECK(std::none_of(w.results.begin(), w.results.end(), [](auto& a) { return a.family == "TLM"; }));
    CHECK(w.results.front().family == "Transfer");
}
