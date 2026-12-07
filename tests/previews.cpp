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
    Frame f;
    auto& view = f.view;
    auto& w = f.work;
    auto render = [&](Text name, unsigned width, unsigned height, unsigned dpi, float x = -1, float y = -1) {
        view.hover(x, y);
        view.invalidate();
        Text error;
        CHECK(writePreviewPng(pathText(dir / ("stellar-" + name + ".png")), width, height, dpi, draw, &f, error));
    };
    auto pair = [&](Text name) {
        render("compact-" + name, 1024, 680, 96);
        render(name, 1280, 800, 192);
    };
    view.recentSessions = {"D:/Measurements/TFT/Lot 07.paramex", "D:/Measurements/TLM/Length series.paramex"};
    view.message = "Removed missing session from Recent: Archived Lot.paramex";
    view.resize(1024, 680);
    const auto slot = target(view, w, removeRecent, 0);
    render("compact-welcome", 1024, 680, 96, slot.x + slot.w / 2, slot.y + slot.h / 2);
    render("welcome", 1280, 800, 192);
    view.message.clear();
    view.invalidate();
    press(view, w, open);
    pair("open");
    view.cancel();
    w = std::move(data.work);
    view.sessionName = "Lot 07.paramex";
    view.resize(1024, 680);
    const auto& items = StudioTestAccess::layout(view, w).items;
    const auto delta = std::ranges::find(items, "−0.480", &ui::Item::text);
    const auto sd = std::ranges::find(items, " ± 0.012", &ui::Item::text);
    CHECK(delta != items.end() && sd != items.end());
    CHECK(std::abs(delta->r.y - sd->r.y) < 1 && delta->r.x + delta->r.w == sd->r.x);
    const auto reliability = std::ranges::find(items, "103.1", &ui::Item::text);
    const auto reliabilitySD = std::ranges::find(items, " ± 1.3", &ui::Item::text);
    CHECK(reliability != items.end() && reliabilitySD != items.end());
    CHECK(reliability->r.x + reliability->r.w == reliabilitySD->r.x && std::abs(reliability->r.y - reliabilitySD->r.y) < 1);
    pair("transfer");
    view.dragHover = true;
    view.invalidate();
    view.resize(1024, 680);
    StudioTestAccess::layout(view, w);
    for (const auto label : {"n=5", " ×/÷ 1.26"}) {
        const auto item = std::ranges::find(items, label, &ui::Item::text);
        CHECK(item != items.end() && item->r.y >= 640 && item->r.y + item->r.h < 671.25f);
    }
    render("compact-drag-over", 1024, 680, 96);
    view.dragHover = false;
    CHECK(w.dirty()); // The preview fixture has reviewed fit windows that have not been saved.
    view.sessionName = "* Lot 07.paramex";
    view.savePrompt = true;
    render("compact-save-prompt", 1024, 680, 96);
    view.savePrompt = false;
    view.sessionName = "Lot 07.paramex";
    render("compact-transfer-hidpi", 1024, 680, 192);
    render("transfer-96dpi", 1280, 800, 96);
    render("wide-transfer", 1920, 1080, 96);
    render("wide-transfer-hidpi", 1920, 1080, 192);
    press(view, w, exports);
    pair("export");
    view.cancel();
    press(view, w, branch, 1);
    pair("reverse");
    press(view, w, branch, 2);
    pair("both");
    view.key(w, 'J', false);
    pair("review");
    view.key(w, 'J', false);
    pair("warning");
    view.key(w, 'J', false);
    pair("corrupt");
    press(view, w, member, 1);
    CHECK(view.mode == 0 && view.outputView && w.results[view.selected].family == "Output");
    pair("output");
    view.key(w, '2', false);
    CHECK(view.tlm && w.results[view.selected].source.empty());
    pair("tlm");
    press(view, w, sweep, 1);
    view.wheel(w, view.layout.drawer.x + 20, view.layout.drawer.y + 70, -10);
    pair("tlm-sweep");
    view.key(w, '1', false);
    press(view, w, guide);
    CHECK(view.guideOpen && view.guideTab == 0);
    view.updateState = UpdateView::checking;
    pair("guide");
    press(view, w, guideTab, 1);
    CHECK(view.guideTab == 1);
    view.updateState = UpdateView::current;
    pair("guide-output");
    press(view, w, guideTab, 2);
    CHECK(view.guideTab == 2);
    view.updateState = UpdateView::notWritable;
    pair("guide-tlm");
    view.updateState = UpdateView::failed;
    pair("update-failed");
    view.updateVersion = "2.1.4";
    pair("update-ready");
    view.cancel();
    view.updateVersion.clear();
    view.key(w, '1', false);
    CHECK(w.results[view.selected].family == "Transfer");
    press(view, w, source);
    Text error;
    auto& geometry = w.device(view.selected)->geometry;
    for (auto [field, value] : {std::pair{ui::Field::layerLabel, "SiO2"}, {ui::Field::epsilon, "3.9"}, {ui::Field::thickness, "100"}}) {
        CHECK(press(view, w, edit, size_t(field)) == StudioAction::edit);
        CHECK(view.commit(w, value, error));
    }
    press(view, w, addLayer);
    for (auto [field, value] : {std::pair{ui::Field::layerLabel, "HfO2"}, {ui::Field::epsilon, "20"}, {ui::Field::thickness, "20"}}) {
        CHECK(press(view, w, edit, size_t(field), 1) == StudioAction::edit);
        CHECK(view.commit(w, value, error));
    }
    CHECK(geometry.ciSource == "Stack" && geometry.layers.size() == 2);
    pair("cox-calc");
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
}
