#include "studio_fixture.h"
#include "platform/files.h"
#include "platform/surface.h"

using namespace px;
using namespace px::test;

namespace {
struct Frame {
    Studio view;
    Workspace work;
};

void draw(Painter& p, float w, float h, void* ctx) {
    auto& f = *static_cast<Frame*>(ctx);
    f.view.resize(w, h);
    f.view.paint(p, f.work);
}
} // namespace

void render_previews(const std::filesystem::path& dir) {
    using enum ui::Act;
    fs::create_directories(dir);
    Fixture data(true);
    checkPixels(data.work, dir);
    Frame f;
    auto& view = f.view;
    auto& w = f.work;
    auto render = [&](Text name, unsigned width, unsigned height, unsigned dpi, float x = -1, float y = -1) {
        view.hover(x, y);
        view.invalidate();
        Text error;
        CHECK(writePreviewPng(pathText(dir / ("preview-" + name + ".png")), width, height, dpi, draw, &f, error));
    };
    auto pair = [&](Text name) {
        render("compact-" + name, 1024, 680, 96);
        render(name, 1280, 800, 192);
    };
    auto matrix = [&](const Text& name, unsigned width = 1280, unsigned height = 800, float x = -1, float y = -1) {
        const bool dark = view.dark;
        for (bool theme : {false, true}) {
            view.dark = theme;
            const Text stem = theme ? "qa-dark-" : "qa-light-";
            for (unsigned dpi : {96u, 144u, 192u})
                render(stem + name + '-' + std::to_string(dpi), width, height, dpi, x, y);
        }
        view.dark = dark;
        view.invalidate();
    };
    view.recentSessions = {"E:/Measurements/TFT/Lot 07.paramex", "E:/Measurements/TLM/Length series.paramex"};
    view.message = "Removed missing session from Recent: Archived Lot.paramex";
    view.resize(1024, 680);
    const auto slot = target(view, w, removeRecent, 0);
    render("compact-welcome", 1024, 680, 96, slot.x + slot.w / 2, slot.y + slot.h / 2);
    render("welcome", 1280, 800, 192);
    view.dark = true;
    render("dark-welcome", 1280, 800, 144);
    view.dark = false;
    view.message.clear();
    matrix("welcome");
    matrix("welcome-compact", 1024, 680);
    matrix("welcome-wide", 1920, 1080);
    render("welcome-narrow", 560, 680, 96);
    render("welcome-stacked", 320, 680, 96);
    view.resize(1280, 800);
    view.key(w, 9, false);
    matrix("welcome-focus");
    view.cancel();
    view.dragHover = true;
    matrix("welcome-drop", 1024, 680);
    view.dragHover = false;
    view.invalidate();
    view.recentSessions.clear();
    pair("welcome-empty");
    w.session.cohorts.emplace_back();
    view.dark = true;
    render("dark-empty-lot", 1024, 680, 96);
    view.savePrompt = true;
    render("dark-empty-save", 1024, 680, 96);
    view.savePrompt = false;
    view.dark = false;
    w = std::move(data.work);
    w.base = "."; // Keep workstation paths out of preview images.
    view.sessionName = "Lot 07.paramex";
    view.resize(1024, 680);
    const auto& items = StudioTestAccess::layout(view, w).items;
    CHECK(std::ranges::any_of(items, [](const auto& i) { return i.text.starts_with("Overall (n = "); }));
    matrix("studio", 1440, 900);
    press(view, w, compare);
    matrix("compare", 1440, 900);
    for (auto i : {5u, 6u, 7u}) press(view, w, check, i);
    CHECK(StudioTestAccess::layout(view, w).overlay.size() == 6);
    matrix("compact-six", 1024, 680);
    for (auto i : {5u, 6u, 7u}) press(view, w, check, i);
    press(view, w, compare);
    matrix("compact-transfer", 1024, 680);
    CHECK(view.layout.inspector.w == 0 && view.layout.stage.w == 780 && view.layout.drawer.h > 34);
    press(view, w, toggleInspector);
    matrix("compact-inspector", 1024, 680);
    CHECK(view.layout.inspector.w == 268 && view.layout.stage.w == 780);
    press(view, w, toggleInspector);
    matrix("wide-transfer", 1920, 1080);
    matrix("transfer");
    const auto activeHandle = view.handle("VT", false);
    matrix("fit-handle", 1280, 800, activeHandle.x + 6, activeHandle.y + 20);
    for (bool tlmOnly : {false, true}) {
        auto mixed = w;
        if (tlmOnly) {
            for (int i = 0; i < 7; ++i) w.remove(0, RemovalScope::device);
        } else {
            view.key(w, '2', false);
            view.remove(w, view.selected, RemovalScope::group);
        }
        view.resetWorkspace(w);
        matrix(tlmOnly ? "tlm-only" : "fet-only");
        w = std::move(mixed);
    }
    view.resetWorkspace(w);
    view.maximized = true;
    matrix("maximized", 1440, 900);
    view.maximized = false;
    view.captionHover = CaptionButton::close;
    matrix("close-hover");
    view.captionHover = CaptionButton::none;
    view.windowActive = false;
    matrix("inactive");
    view.windowActive = true;
    view.key(w, 'F', true);
    render("filter-empty", 1280, 800, 96);
    CHECK(view.type("A05"));
    render("filter-active", 1280, 800, 96);
    press(view, w, clearSearch);
    view.key(w, 27, false);
    pair("transfer");
    const auto frame = StudioTestAccess::layout(view, w).bands.front().frame;
    render("crosshair", 1280, 800, 144, frame.x + .38f * frame.w, frame.y + .52f * frame.h);
    matrix("crosshair", 1280, 800, frame.x + .38f * frame.w, frame.y + .52f * frame.h);
    view.key(w, 'T', false);
    render("compact-dark-transfer", 1024, 680, 96);
    render("dark-transfer", 1280, 800, 144);
    render("dark-crosshair", 1280, 800, 144, frame.x + .38f * frame.w, frame.y + .52f * frame.h);
    view.key(w, 'T', false);
    view.key(w, 'Z', false);
    render("zoom", 1280, 800, 144);
    matrix("zoom");
    view.key(w, 'Z', false);
    StudioTestAccess::layout(view, w);
    const auto handle = view.handle("VT", false);
    view.down(w, handle.x + 6, handle.y + 25);
    CHECK(view.move(w, handle.x + 36, handle.y + 25));
    render("live-fit", 1280, 800, 96);
    matrix("live-fit");
    view.cancel();
    view.resize(1024, 680);
    StudioTestAccess::layout(view, w);
    const auto split = view.layout.split;
    view.down(w, split.x + split.w / 2, split.y + 5);
    view.up(w, split.x + split.w / 2, 0);
    render("compact-split", 1024, 680, 96);
    const auto grip = view.layout.split;
    view.down(w, grip.x + grip.w / 2, grip.y + 5, true);
    view.up(w, grip.x + grip.w / 2, grip.y + 5);
    view.key(w, 'X', false);
    CHECK(w.results[0].excluded);
    pair("excluded");
    matrix("excluded");
    view.key(w, 'X', false);
    view.copied = true;
    render("copied", 1024, 680, 96);
    view.copied = false;
    render("wide-144dpi", 1600, 900, 144);
    view.dragHover = true;
    view.invalidate();
    view.resize(1024, 680);
    StudioTestAccess::layout(view, w);
    CHECK(std::ranges::any_of(items,
                              [](const auto& i) { return i.text.starts_with("Overall (n = ") && i.r.y >= 646; }));
    render("compact-drag-over", 1024, 680, 96);
    view.dragHover = false;
    CHECK(w.dirty()); // The preview fixture has reviewed fit windows that have not been saved.
    view.sessionName = "• Lot 07.paramex";
    view.savePrompt = true;
    render("compact-save-prompt", 1024, 680, 96);
    matrix("save-prompt");
    view.savePrompt = false;
    view.sessionName = "Lot 07.paramex";
    render("compact-transfer-hidpi", 1024, 680, 192);
    render("transfer-96dpi", 1280, 800, 96);
    render("wide-transfer", 1920, 1080, 96);
    render("wide-transfer-hidpi", 1920, 1080, 192);
    press(view, w, exports);
    pair("export");
    matrix("export");
    view.cancel();
    press(view, w, branch, 1);
    pair("backward");
    press(view, w, branch, 2);
    pair("dual");
    view.dark = true;
    render("dark-dual", 1280, 800, 144);
    view.dark = false;
    view.invalidate();
    view.key(w, 'J', false);
    pair("review");
    matrix("fit-review");
    view.key(w, 'J', false);
    pair("warning");
    matrix("warning");
    view.key(w, 'J', false);
    pair("corrupt");
    matrix("corrupt");
    press(view, w, member, 1);
    CHECK(!view.tlm && view.outputView && w.results[view.selected].family == "Output");
    pair("output");
    matrix("compact-output", 1024, 680);
    matrix("output");
    press(view, w, gate);
    matrix("output-picker");
    view.key(w, 27, false);
    view.dark = true;
    render("dark-output", 1280, 800, 144);
    view.dark = false;
    view.invalidate();
    render("output-crosshair", 1280, 800, 96, 970, 229);
    view.key(w, '2', false);
    CHECK(view.tlm && w.results[view.selected].source.empty());
    pair("tlm");
    matrix("compact-tlm", 1024, 680);
    matrix("tlm");
    press(view, w, gate);
    matrix("tlm-picker");
    view.key(w, 27, false);
    view.dark = true;
    render("dark-tlm", 1280, 800, 144);
    view.dark = false;
    view.invalidate();
    render("tlm-crosshair", 1280, 800, 96, 1008, 280);
    press(view, w, sweep, 1);
    view.wheel(w, view.layout.drawer.x + 20, view.layout.drawer.y + 70, -1200);
    pair("tlm-sweep");
    view.key(w, '1', false);
    CHECK(view.outputView && view.selected == 1);
    press(view, w, ivView, 0);
    press(view, w, guide);
    CHECK(view.guideOpen && view.guideTab == 0);
    pair("guide");
    matrix("guide-transfer");
    matrix("full-guide-transfer", 1440, 1120);
    view.dark = true;
    render("dark-guide", 1280, 800, 144);
    view.dark = false;
    view.invalidate();
    press(view, w, guideTab, 1);
    CHECK(view.guideTab == 1);
    pair("guide-output");
    matrix("guide-output");
    press(view, w, guideTab, 2);
    CHECK(view.guideTab == 2);
    pair("guide-tlm");
    matrix("guide-tlm");
    press(view, w, guideTab, 3);
    CHECK(view.guideTab == 3);
    pair("guide-shortcuts");
    matrix("guide-shortcuts");
    matrix("full-guide-shortcuts", 1440, 1120);
    view.dark = true;
    render("dark-guide-shortcuts", 1280, 800, 144);
    view.dark = false;
    view.invalidate();
    for (auto [status, name] : {std::pair{UpdateView::checking, "update-checking"},
                                {UpdateView::current, "update-current"},
                                {UpdateView::notWritable, "update-read-only"}}) {
        view.updateState = status;
        pair(name);
    }
    view.updateState = UpdateView::failed;
    pair("update-failed");
    view.updateVersion = "3.0.0";
    pair("update-ready");
    view.cancel();
    view.updateVersion.clear();
    view.key(w, '1', false);
    CHECK(w.results[view.selected].family == "Transfer");
    press(view, w, source);
    Text error;
    auto& geometry = w.device(view.selected)->geometry;
    for (auto [field, value] :
         {std::pair{ui::Field::layerLabel, "SiO2"}, {ui::Field::epsilon, "3.9"}, {ui::Field::thickness, "100"}}) {
        CHECK(press(view, w, edit, size_t(field)) == StudioAction::edit);
        CHECK(view.commit(w, value, error));
    }
    press(view, w, addLayer);
    for (auto [field, value] :
         {std::pair{ui::Field::layerLabel, "HfO2"}, {ui::Field::epsilon, "20"}, {ui::Field::thickness, "20"}}) {
        CHECK(press(view, w, edit, size_t(field), 1) == StudioAction::edit);
        CHECK(view.commit(w, value, error));
    }
    CHECK(geometry.ciSource == "Stack" && geometry.layers.size() == 2);
    view.resize(1024, 680);
    press(view, w, toggleInspector);
    matrix("compact-cox-calc", 1024, 680);
    pair("cox-calc");
    matrix("cox-calc");
    press(view, w, source);

    Session session;
    auto& lot = session.cohorts.emplace_back();
    lot.name = "測定ロット · 유전체";
    lot.geometry.widthUm = 100;
    lot.geometry.lengthUm = 10;
    lot.geometry.ci = 40;
    auto& substrate = lot.substrates.emplace_back();
    substrate.name = "基板 Δ";
    auto& sample = substrate.devices.emplace_back();
    sample.name = "試料α · longitudinal device 測定位置１２３４５６７８９";
    sample.files.push_back({"測定.csv", {}, "Transfer", {}});
    Text csv = "SetupTitle,Linear transfer\nMeasurement.Bias,VDS,0.1\nDataName,VG [V],ID [A]\n";
    for (int i = 0; i <= 40; ++i) {
        const double vg = .25 * i;
        csv += "DataValue," + number(vg) + ',' + number(vg >= 2.25 ? 2e-6 * (vg - 2.05) : 1e-10) + '\n';
    }
    CHECK(writeBytes(pathText(data.dir) + "/測定.csv", csv, error));
    view.sessionName = "測定 · 実験ロット１２３４５６７８９.paramex";
    const auto path = pathText(data.dir) + '/' + view.sessionName;
    const auto bytes = writeSession(session, error);
    CHECK(error.empty() && writeBytes(path, bytes, error) && w.load({&path, 1}, error));
    view.selected = 0;
    view.invalidate();
    CHECK(ui::findMetric(w.results.front(), "gm_max", "Forward"));
    pair("linear-unicode");
    CHECK(press(view, w, bound, 1) == StudioAction::edit);
    CHECK(view.commit(w, "8.75", error));
    const auto* fit = ui::findMetric(w.results.front(), "VT", "Forward");
    CHECK(fit && fit->manual && fit->xMax == 8.75 && std::isfinite(fit->value));
    pair("linear-unicode-edit");

    Sweep bipolar;
    bipolar.columns = {{Role::VG, "VG", {}}, {Role::VD, "VD", {}}, {Role::ID, "ID", {}}};
    for (int bias = -25; bias <= 25; ++bias)
        for (int step = -20; step <= (bias == 25 ? 0 : 20); ++step) {
            bipolar.columns[0].values.push_back(bias);
            bipolar.columns[1].values.push_back(.05 * step);
            bipolar.columns[2].values.push_back((bias + 26) * step * 1e-8);
        }
    auto& sampleRow = w.results.front();
    sampleRow.family = "Output";
    sampleRow.condition.clear();
    sampleRow.analysis = output(bipolar);
    view.invalidate();
    auto& pickerState = StudioTestAccess::layout(view, w);
    CHECK(pickerState.branches.size() == 101);
    pickerState.selectGate(48);
    press(view, w, gate);
    matrix("many-picker");
}
