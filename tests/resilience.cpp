#include "studio_fixture.h"
#include "io/measurement.h"
#include "platform/files.h"
#include "platform/window_placement.h"
#include <chrono>
#include <fstream>
#include <random>

namespace {
using namespace px;
using namespace px::test;
using namespace std::string_view_literals;

constexpr unsigned seed = 0x250;
template <class Check> void mutate(const Text& good, Check check) {
    std::mt19937 random(seed);
    for (unsigned i = 0; i < 64; ++i) {
        const size_t pos = random() % good.size();
        Text sample = good;
        if (i % 3 == 0)
            sample.resize(pos);
        else if (i % 3 == 1)
            sample.erase(pos, 1);
        else
            sample[pos] ^= char(1 << (random() % 8));
        check(sample);
    }
}

void measurements() {
    Text error;
    auto replay = [&](std::string_view name, std::string_view bytes) {
        auto first = readMeasurement(name, bytes, error);
        Text again;
        auto second = readMeasurement(name, bytes, again);
        CHECK(error == again && first.size() == second.size() && (!first.empty() || !error.empty()));
        for (size_t i = 0; i < first.size(); ++i) {
            const auto& a = first[i];
            const auto& b = second[i];
            CHECK(a.name == b.name && a.meta == b.meta && a.diagnostics == b.diagnostics &&
                  a.columns.size() == b.columns.size());
            for (size_t j = 0; j < a.columns.size(); ++j) {
                const auto& x = a.columns[j];
                const auto& y = b.columns[j];
                CHECK(x.label == y.label && x.role == y.role &&
                      x.values.size() == a.columns.front().values.size());
                CHECK(std::ranges::equal(x.values, y.values, [](double v, double w) {
                    return std::isnan(v) ? std::isnan(w) : std::isfinite(v) && v == w;
                }));
            }
        }
    };
    for (auto name : {"m.csv", "m.tsv", "m.xlsx"})
        CHECK(readMeasurement(name, {}, error).empty() && !error.empty());
    for (char sep : {',', '\t'}) {
        const auto name = sep == ',' ? "m.csv" : "m.tsv";
        Text good = "VG,ID\n0,0\n1,1e-9\n2,2e-8\n";
        std::ranges::replace(good, ',', sep);
        for (auto bad : {"\x80", "\xc0\x80", "\xed\xa0\x80", "\xf4\x90\x80\x80", "\xe2\x82"}) {
            CHECK(readMeasurement(name, good + bad, error).empty() && error.find("Unicode") != Text::npos);
        }
        for (auto value : {"NaN", "-Inf", "+inf", "1e99999", "1e-99999"}) {
            auto sweeps = readMeasurement(name, good + "3" + sep + value, error);
            CHECK(sweeps.size() == 1 && sweeps[0].get(Role::ID));
            const auto& ids = *sweeps[0].get(Role::ID);
            CHECK(ids.size() == 4 && std::isnan(ids.back()) && !sweeps[0].diagnostics.empty());
        }
        CHECK(readMeasurement(name, Text(16384, sep) + "\n", error).empty() && !error.empty());
        CHECK(readMeasurement(name, "VG" + Text(1, sep) + "VG" + sep + "ID\n0" + sep + "0" + sep + "1", error)
                  .empty() &&
              error.find("Ambiguous") != Text::npos);
        auto wide =
            readMeasurement(name, Text(65536, 'a') + sep + "VG" + sep + "ID\nx" + sep + "0" + sep + "1", error);
        CHECK(wide.size() == 1 && wide.front().columns.size() == 2 && wide.front().columns[1].values.size() == 1 &&
              wide.front().columns[1].values.front() == 1.);
        mutate(good, [&](const Text& sample) {
            replay(name, sample);
            replay("auto.dat", sample);
        });
    }
    auto book = writeWorkbook({{"Trace", {{"VG", "ID"}, {0., 1e-9}, {1., 1e-8}}}}, error);
    CHECK(error.empty() && book.size() > 22 && readMeasurement("m.xlsx", book, error).size() == 1);
    for (size_t cut : {size_t(1), size_t(4), book.size() / 2, book.size() - 22, book.size() - 1}) {
        CHECK(readMeasurement("m.xlsx", std::string_view(book).substr(0, cut), error).empty() && !error.empty());
    }
    mutate(book, [&](const Text& sample) { replay("m.xlsx", sample); });
}

void sessions(Fixture& data) {
    auto& w = data.work;
    Text error;
    const auto good = writeSession(w.session, error);
    CHECK(!good.empty() && error.empty());
    // Simulate a failed path conversion at every source reference. No partial JSON may escape.
    struct Fault {
        size_t index;
        bool persistent;
        mutable size_t calls = 0;
    };
    auto mapPath = [](const Text& input, const void* context, Text& problem) {
        const auto& fault = *static_cast<const Fault*>(context);
        if (++fault.calls == fault.index || (fault.persistent && fault.calls > fault.index))
            problem = "Path unavailable";
        return input;
    };
    size_t paths = 0;
    for (const auto& lot : w.session.cohorts)
        for (const auto& sub : lot.substrates)
            for (const auto& device : sub.devices) paths += device.files.size() + device.overrides.size();
    CHECK(paths > 1);
    for (bool persistent : {false, true}) {
        for (size_t n = 1; n <= paths + 1; ++n) {
            const Fault fault{n, persistent};
            const auto saved = writeSession(w.session, error, mapPath, &fault);
            if (n <= paths)
                CHECK(saved.empty() && error == "Path unavailable" && fault.calls == n);
            else
                CHECK(saved == good && error.empty() && fault.calls == paths);
        }
    }
    const auto path = pathText(data.dir / "corrupt.paramex");
    auto reviewed = w;
    CHECK(!reviewed.results.at(0).sweep.empty());
    CHECK(reviewed.review(0, {"VT", "Forward", -10, -6}, error));
    auto& review = reviewed.device(0)->overrides.at(0);
    for (auto name : {"", "Unknown sweep"}) {
        review.sweep = name;
        const auto bytes = writeSession(reviewed.session, error);
        Workspace reopened;
        CHECK(error.empty() && writeBytes(path, bytes, error) && reopened.load({&path, 1}, error));
        const auto& result = reopened.results.at(0);
        CHECK(!reopened.hasReview(0, "VT", "Forward"));
        CHECK(std::ranges::none_of(result.analysis.diagnostics, [](const Text& diagnostic) {
            return diagnostic.starts_with("VT review not applied");
        }));
        CHECK(reopened.sourceWarnings.size() == 1);
        const auto& warning = reopened.sourceWarnings.front();
        CHECK(warning.input == result.origin.input && warning.reason.starts_with("VT review not applied") &&
              warning.reason.ends_with(*name ? name : "(unnamed)"));
        auto sheets = resultTables(reopened.results, reopened.sourceWarnings);
        CHECK(sheets[2].rows.at(1) == Vector<Cell>({result.cohort, result.substrate, result.device, "",
                                                    result.source, "", "", "Warn", warning.reason}));
        CHECK(sheets[0].rows == resultTables(w.results)[0].rows);
        reopened.recompute();
        CHECK(reopened.sourceWarnings.size() == 1);
    }
    for (auto bad :
         {""sv, "{"sv, "null"sv, R"({"version":"2","cohorts":[]})"sv, R"({"version":2,"cohorts":{}})"sv,
          R"({"version":2,"cohorts":[1]})"sv, R"({"version":2,"cohorts":[{"name":false,"substrates":[]}]})"sv,
          R"({"version":2,"cohorts":[{"name":"C","geometry":3,"substrates":[]}]})"sv,
          std::string_view(good).substr(0, good.size() - 1)}) {
        error.clear();
        CHECK(writeBytes(path, bad, error) && !w.load({&path, 1}, error) && !error.empty());
        CHECK(writeSession(w.session, error) == good && !w.dirty());
    }
    mutate(good, [&](const Text& bytes) {
        auto session = readSession(bytes, error);
        if (!error.empty()) {
            CHECK(session.cohorts.empty());
            return;
        }
        const auto saved = writeSession(session, error);
        CHECK(error.empty() && !saved.empty());
        auto reopened = readSession(saved, error);
        CHECK(error.empty() && writeSession(reopened, error) == saved);
    });
}

void placement(const fs::path& directory) {
    const auto file = pathText(directory / "window.json");
    const WindowPlacement saved{{-1600, -90, -80, 910}, 144, true};
    savePlacement(file, saved);
    Text error;
    const auto good = readBytes(file, error);
    CHECK(!good.empty() && good.size() < 1024);
    for (auto bad : {"", "[", "{}", R"({"left":false,"top":0,"right":20,"bottom":20,"dpi":96,"maximized":true})",
                     R"({"left":30,"top":0,"right":20,"bottom":20,"dpi":96,"maximized":true})",
                     R"({"left":-2147483648,"top":0,"right":2147483647,"bottom":20,"dpi":96,"maximized":true})",
                     R"({"left":0,"top":0,"right":20,"bottom":1e999,"dpi":96,"maximized":true})"}) {
        CHECK(writeBytes(file, bad, error) && !loadPlacement(file));
    }
    for (size_t length : {1023u, 1024u, 1025u}) {
        CHECK(writeBytes(file, good + Text(length - good.size(), ' '), error));
        CHECK(loadPlacement(file).has_value() == (length <= 1024));
    }
    mutate(good, [&](const Text& bytes) {
        CHECK(writeBytes(file, bytes, error));
        auto restored = loadPlacement(file);
        for (UINT dpi : {96u, 120u, 144u, 192u}) {
            const auto r = placeWindow({40, 20, 1280, 720}, dpi, {1040, 688}, restored).normal;
            CHECK(r.left >= 40 && r.top >= 20 && r.right <= 1280 && r.bottom <= 720);
            CHECK(r.right - r.left >= 1040 && r.bottom - r.top >= 688);
        }
    });
    savePlacement(file, saved);
    CHECK(readBytes(file, error) == good);
    {
        std::ifstream lock(directory / "window.json", std::ios::binary);
        CHECK(lock.is_open());
        savePlacement(file, {{0, 0, 1280, 720}, 96, false});
    }
    CHECK(readBytes(file, error) == good);
}

void publication(const fs::path& root) {
    // Lock each successive destination in the sorted promotion order, including the last
    // one after all earlier promotions. Read back every generation after a failed save.
    const auto dir = root / "publish";
    const auto out = pathText(dir);
    Text error;
    Workspace w;
    const auto csv = pathText(root / "A01-transfer.csv");
    CHECK(w.load({&csv, 1}, error) && w.bundle(out, error));
    const auto files = listFiles(out, error);
    CHECK(error.empty() && files.size() == 5);
    const auto session = out + "/session.paramex";
    CHECK(w.setExcluded(0, true, error));
    const auto changed = writeSession(w.session, error);
    CHECK(!changed.empty());
    for (const auto& file : files) {
        const auto prior = readBytes(file, error);
        CHECK(error.empty() && !prior.empty());
        CHECK(writeBytes(file, "previous " + fileName(file), error));
    }
    for (const auto& file : files) {
        std::ifstream lock(dir / fileName(file), std::ios::binary);
        CHECK(lock.is_open());
        for (int attempt = 0; attempt < 2; ++attempt) {
            CHECK(!w.bundle(out, error) && error.find("File in use") != Text::npos);
            error.clear();
            CHECK(listFiles(out, error) == files);
            CHECK(std::distance(fs::directory_iterator(dir), fs::directory_iterator{}) == 5);
            for (const auto& dest : files) CHECK(readBytes(dest, error) == "previous " + fileName(dest));
            CHECK(error.empty() && writeSession(w.session, error) == changed);
        }
    }
    CHECK(w.bundle(out, error));
    Workspace reopened;
    CHECK(reopened.load({&session, 1}, error) && reopened.device(0) && reopened.device(0)->excluded);
    Text fingerprint = "untouched";
    const auto original = readBytes(session, error);
    CHECK(reopened.setExcluded(0, false, error) && reopened.dirty());
    {
        std::ifstream lock(dir / "session.paramex", std::ios::binary);
        CHECK(lock.is_open() && !reopened.save(session, error, &fingerprint));
        CHECK(!error.empty() && fingerprint == "untouched" && reopened.dirty());
    }
    error.clear();
    CHECK(readBytes(session, error) == original && reopened.save(session, error, &fingerprint));
    const auto saved = readBytes(session, error);
    CHECK(fingerprint == sha256(saved, error) && error.empty());
    CHECK(w.load({&session, 1}, error) && w.device(0) && !w.device(0)->excluded);
}

using namespace ui;

bool inside(R outer, R inner) {
    return inner.w > 0 && inner.h > 0 && inner.x >= outer.x && inner.y >= outer.y &&
           inner.x + inner.w <= outer.x + outer.w + .01f && inner.y + inner.h <= outer.y + outer.h + .01f;
}

R pane(const StudioLayout& l, const Target& hit) {
    switch (hit.act) {
    case Act::openRecent:
    case Act::removeRecent:
    case Act::search:
    case Act::clearSearch:
    case Act::filter:
    case Act::workspace:
    case Act::device:
    case Act::member:
    case Act::group:
    case Act::fold:
    case Act::remove:
    case Act::check:
    case Act::open:
        return l.rail;
    case Act::toggleTable:
    case Act::row:
    case Act::copy:
        return l.drawer;
    case Act::loadFiles:
    case Act::loadFolder:
    case Act::legend:
    case Act::gateStep:
    case Act::zoom:
    case Act::reset:
    case Act::resetLengths:
        return l.stage;
    case Act::bound:
        return hit.feedback == Feedback::input ? l.inspector : l.stage;
    case Act::apply:
    case Act::edit:
    case Act::source:
    case Act::addLayer:
    case Act::removeLayer:
    case Act::applyLotCi:
    case Act::resetAll:
    case Act::regime:
    case Act::exclude:
        return l.inspector;
    default:
        return {0, 0, l.bar.w - Tokens::captionW, l.bar.h};
    }
}

void checkTargets(Studio& view, Workspace& w) {
    const auto& scene = StudioTestAccess::layout(view, w);
    const auto& l = view.layout;
    const R client{0, 0, scene.width, scene.height};
    const R strip{l.stage.x, l.stage.y, l.stage.w, 34};
    for (const auto& hit : scene.targets) {
        const R r = hit.r, area = pane(l, hit);
        if (!inside(client, r) || !inside(area, r))
            std::fprintf(stderr, "Outside pane at %.1f x %.1f DIP, action %d [%.1f,%.1f %.1fx%.1f]\n", scene.width,
                         scene.height, int(hit.act), r.x, r.y, r.w, r.h);
        CHECK(inside(client, r) && inside(area, r));
        if (!w.results.empty()) {
            if (area.x == l.inspector.x && area.w == l.inspector.w)
                CHECK(inside(l.inspector, r));
            else
                CHECK(separate(strip, r) && (!l.inspector.w || separate(l.inspector, r)));
            CHECK(!l.split.h || separate(l.split, r));
        }
        for (const auto& prior : scene.targets) {
            if (&prior == &hit) break;
            if (!separate(prior.r, r))
                std::fprintf(stderr, "Overlap at %.1f x %.1f DIP, actions %d and %d at %.1f,%.1f / %.1f,%.1f\n",
                             scene.width, scene.height, int(prior.act), int(hit.act), prior.r.x, prior.r.y, r.x,
                             r.y);
            CHECK(separate(prior.r, r));
        }
        CHECK(scene.targetAt(r.x + r.w / 2, r.y + r.h / 2) == &hit);
    }
    if (scene.picker.w) CHECK(inside({0, 0, l.bar.w - Tokens::captionW, l.bar.h}, scene.picker));
}

void checkWelcome() {
    Workspace empty;
    Studio view;
    unsigned layouts = 0;
    for (int dpi : {96, 120, 144, 192}) {
        const auto scale = dpi / 96.f;
        for (auto [width, height] :
             {std::pair{416, 320}, {417, 321}, {479, 320}, {480, 320}, {640, 480}, {1280, 800}}) {
            view.resize(std::round(width * scale) / scale, std::round(height * scale) / scale);
            for (int count : {0, 5}) {
                view.recentSessions.resize(count, "C:/Lab/Current.paramex");
                for (bool notice : {false, true}) {
                    view.message = notice ? "Update unavailable. Check your connection." : "";
                    view.invalidate();
                    auto& scene = StudioTestAccess::layout(view, empty);
                    const auto stage = view.layout.stage;
                    const auto folder = target(view, empty, Act::loadFolder);
                    const auto files = target(view, empty, Act::loadFiles);
                    CHECK(separate(folder, files));
                    if (notice)
                        CHECK(std::ranges::any_of(scene.items, [&](const Item& item) {
                            return item.mark == Mark::text && item.text == view.message && inside(stage, item.r) &&
                                   separate(item.r, folder) && separate(item.r, files);
                        }));
                    for (const auto& action : {files, folder}) {
                        if (!inside(stage, action))
                            std::fprintf(
                                stderr, "Welcome action [%.1f,%.1f %.1fx%.1f], stage [%.1f,%.1f %.1fx%.1f]\n",
                                action.x, action.y, action.w, action.h, stage.x, stage.y, stage.w, stage.h);
                        CHECK(inside(stage, action) && action.y >= Tokens::commandH);
                        // desktop.cpp returns HTCLIENT only after both caption tests decline the point.
                        for (int py = int(std::ceil(action.y * scale)); py < (action.y + action.h) * scale; ++py)
                            for (int px = int(std::ceil(action.x * scale)); px < (action.x + action.w) * scale;
                                 ++px) {
                                CHECK(view.captionAt(px / scale, py / scale) == CaptionButton::none);
                                CHECK(!view.isCaptionDrag(empty, px / scale, py / scale));
                            }
                    }
                    checkTargets(view, empty);
                    CHECK(press(view, empty, Act::loadFolder) == StudioAction::loadFolder);
                    CHECK(press(view, empty, Act::loadFiles) == StudioAction::loadFiles);
                    if (count) {
                        const auto rail = view.layout.rail;
                        CHECK(target(view, empty, Act::openRecent, 0).h > 0);
                        view.wheel(empty, 20, rail.y + 20, -1200);
                        checkTargets(view, empty);
                        CHECK(target(view, empty, Act::openRecent, 4).h > 0);
                        view.wheel(empty, 20, rail.y + 20, 1200);
                        scene.build(empty);
                    }
                    ++layouts;
                }
            }
        }
    }
    std::printf("%u Welcome layouts, ", layouts);
}

void checkInspector(Studio& view, Workspace& w) {
    auto& scene = StudioTestAccess::layout(view, w);
    const bool open = view.layout.inspector.w > 0;
    if (!open) press(view, w, Act::toggleInspector);
    scene.build(w);
    const auto panel = view.layout.inspector;
    CHECK(panel.w == Tokens::inspectorW);
    const bool device = !w.results[view.selected].source.empty();
    const R footer = device ? target(view, w, Act::exclude) : R{};
    auto verify = [&]() {
        scene.build(w);
        if (device) {
            const auto pinned = target(view, w, Act::exclude);
            CHECK(pinned.y == footer.y && pinned.y + pinned.h == scene.height - 8);
            for (auto& t : scene.targets) {
                if (!panel.contains(t.r.x, t.r.y) || t.act == Act::exclude) continue;
                if (t.r.y + t.r.h > footer.y - 8)
                    std::fprintf(stderr, "Inspector action %d at %.1f..%.1f, footer at %.1f..%.1f\n", int(t.act),
                                 t.r.y, t.r.y + t.r.h, footer.y, footer.y + footer.h);
                CHECK(t.r.y + t.r.h <= footer.y - 8);
            }
        }
        checkTargets(view, w);
    };
    verify();
    CHECK(target(view, w, Act::edit, size_t(Field::width)).w > 0);
    view.wheel(w, panel.x + 20, panel.y + 20, -1200);
    verify();
    if (!scene.bands.empty()) {
        CHECK(target(view, w, Act::resetAll).w > 0);
        if (!view.outputView) CHECK(target(view, w, Act::regime).w > 0);
        for (size_t i = 0; i < 2 * scene.bands.size(); ++i) {
            const auto hit = std::ranges::find_if(scene.targets, [&](const Target& t) {
                return t.act == Act::bound && t.index == i && inside(panel, t.r);
            });
            CHECK(hit != scene.targets.end());
        }
    }
    view.wheel(w, panel.x + 20, panel.y + 20, 1200);
    verify();
    CHECK(target(view, w, Act::edit, size_t(Field::width)).w > 0);
    if (!open) press(view, w, Act::toggleInspector);
}

void checkSearch(Workspace& w) {
    Studio view;
    for (unsigned key : {'F', 'K'}) {
        view.resize(755, 320);
        view.key(w, key, true);
        CHECK(!view.searchFocused() && !view.type("hidden") && view.key(w, 'S', true) == StudioAction::save);
        view.resize(756, 320);
        view.key(w, key, true);
        CHECK(view.searchFocused() && view.type("TFT"));
        checkTargets(view, w);
        view.resize(416, 320);
        CHECK(!view.searchFocused() && !view.type("hidden") && view.key(w, 'S', true) == StudioAction::save);
        CHECK(view.key(w, 'O', true) == StudioAction::loadFiles);
        view.resize(756, 320);
        CHECK(!view.searchFocused());
        view.key(w, key, true);
        view.key(w, 27, false);
    }
    view.message = "First diagnostic line\nSecond diagnostic line";
    view.invalidate();
    const auto& scene = StudioTestAccess::layout(view, w);
    CHECK(scene.railCapacity >= 1);
    CHECK(separate(target(view, w, Act::device), scene.railNotice.box));
}

void checkCompactControls(Workspace w) {
    Studio view;
    Text error;
    CHECK(w.review(0, {"VT", "Forward", -10, -6}, error));
    view.resize(416, 320);
    auto& scene = StudioTestAccess::layout(view, w);
    checkTargets(view, w);
    CHECK(target(view, w, Act::reset, 0).x >= scene.bands.front().chip.x + scene.bands.front().chip.w);
    for (size_t i = 0; i < 4; ++i) {
        CHECK(inside(scene.bands[i / 2].chip, target(view, w, Act::bound, i)));
        CHECK(press(view, w, Act::bound, i) == StudioAction::edit);
        CHECK(!scene.inspectorBound);
        view.cancel();
    }
    press(view, w, Act::toggleInspector);
    press(view, w, Act::source);
    const auto footer = target(view, w, Act::exclude);
    CHECK(scene.stackOpen && footer.y == 284);
    for (int i = 0; i < 7; ++i) {
        checkTargets(view, w);
        view.wheel(w, 300, 180, -120, 2);
    }
    view.key(w, 34, false);
    checkTargets(view, w);
    CHECK(scene.inspectorScroll > 0 && scene.inspectorScroll == scene.inspectorMax);
    CHECK(target(view, w, Act::exclude).y == footer.y);
    view.key(w, 33, false);
    view.key(w, 33, false);
    CHECK(!scene.inspectorScroll);
    press(view, w, Act::source);

    // A live editor must stay inside the viewport even when it moves from a dock to an overlay.
    view.resize(1280, 800);
    scene.build(w);
    const auto bound = std::ranges::find_if(scene.targets, [&](const Target& t) {
        return t.act == Act::bound && t.index == 3 && inside(view.layout.inspector, t.r);
    });
    CHECK(bound != scene.targets.end());
    const auto cell = bound->r;
    CHECK(click(view, w, cell.x + 4, cell.y + 4) == StudioAction::edit && scene.inspectorBound);
    view.resize(416, 320);
    checkTargets(view, w);
    CHECK(inside(view.layout.inspector, view.editRect) && view.editRect.y + view.editRect.h <= footer.y - 8);
    const auto offset = scene.inspectorScroll;
    view.wheel(w, 300, 180, 120);
    CHECK(offset > 0 && scene.inspectorScroll == offset);
    view.cancel();
    view.resize(1280, 800);
    checkTargets(view, w);
    CHECK(!scene.inspectorScroll && !scene.inspectorMax);
    const auto device = target(view, w, Act::device, 0);
    view.hover(device.x + 10, device.y + 12);
    checkTargets(view, w);
    CHECK(target(view, w, Act::remove).w > 0);
    press(view, w, Act::compare);
    checkTargets(view, w);
    CHECK(target(view, w, Act::check).w > 0);
    view.animationsEnabled = true;
    view.key(w, 0xdb, false);
    for (double ms : {0, 16, 40, 80, 160, 180}) {
        view.advanceAnimations(ms);
        checkTargets(view, w);
    }
    CHECK(view.layout.rail.w == Tokens::collapsedRailW);
}

void checkLayout(Workspace& work) {
    Studio view;
    auto& scene = StudioTestAccess::layout(view, work);
    auto finite = [](R r) {
        return std::isfinite(r.x) && std::isfinite(r.y) && std::isfinite(r.w) && std::isfinite(r.h);
    };
    unsigned layouts = 0, inspectors = 0;
    auto check = [&](size_t count) {
        scene.build(work);
        const auto stage = view.layout.stage;
        const R strip{stage.x, stage.y, stage.w, 34};
        CHECK(scene.plots.size() == count);
        for (const auto& plot : scene.plots) {
            const auto& r = plot.frame;
            CHECK(finite(r) && r.w > 0 && r.h > 0 && r.x >= stage.x && r.y >= strip.y + strip.h);
            CHECK(r.x + r.w <= stage.x + stage.w + .01f && r.y + r.h <= stage.y + stage.h + .01f);
            CHECK(finite(plot.manualWindow) && plot.manualWindow.w >= 0 && plot.manualWindow.h >= 0);
        }
        for (size_t i = 0; i < scene.bands.size(); ++i) {
            const float span = stage.w / scene.bands.size();
            R interior{stage.x + span * i + 12, stage.y + 34, span - 24, stage.h - 34};
            const auto chip = scene.bands[i].chip;
            if (!inside(interior, chip))
                std::fprintf(stderr, "Fit chip %.1f..%.1f, plot inset %.1f..%.1f at %.1f DIP\n", chip.x,
                             chip.x + chip.w, interior.x, interior.x + interior.w, scene.width);
            CHECK(inside(interior, chip));
        }
        checkTargets(view, work);
        float end = strip.x;
        int readings = 0;
        for (const auto& item : scene.items) {
            const auto& r = item.r;
            CHECK(finite(r));
            if (item.mark != Mark::text || !strip.contains(r.x, r.y) || r.x < strip.x + 1) continue;
            CHECK(r.x >= end && r.y + r.h <= strip.y + strip.h && r.x + r.w <= strip.x + strip.w);
            CHECK(scene.measure.advance(item.text, item.size, item.flags & 1) <= r.w + .01f);
            end = r.x + r.w;
            if (!item.metric.empty()) ++readings;
        }
        CHECK(readings > 0);
        ++layouts;
    };
    for (float dpi : {96.f, 120.f, 144.f, 192.f}) {
        for (auto [width, height] : {std::pair{416, 320},
                                     {417, 321},
                                     {479, 320},
                                     {512, 320},
                                     {640, 480},
                                     {755, 320},
                                     {756, 320},
                                     {756, 680},
                                     {757, 680},
                                     {800, 680},
                                     {1024, 680},
                                     {1159, 680},
                                     {1160, 320},
                                     {1160, 680},
                                     {1161, 680},
                                     {1280, 800},
                                     {1558, 680},
                                     {1920, 1080}}) {
            // Match Surface::paint after rounding the physical client size.
            const auto dip = [dpi](int n) { return std::round(n * dpi / 96) * 96 / dpi; };
            view.resize(dip(width), dip(height));
            view.dark = !view.dark;
            view.invalidate();
            check(2);
            const auto anchor = scene.plots.front().frame;
            for (auto branch : {1u, 2u, 0u}) {
                if (std::ranges::any_of(scene.targets, [](const Target& t) { return t.act == Act::branch; }))
                    press(view, work, Act::branch, branch);
                else if (branch == 2)
                    scene.activate(work, {{}, Act::branch, branch});
                else
                    view.key(work, branch ? 'B' : 'A', false);
                check(2);
                CHECK(scene.both == (branch == 2) && scene.branchIndex == (branch ? 1u : 0u));
                const auto r = scene.plots.front().frame;
                CHECK(r.x == anchor.x && r.y == anchor.y && r.w == anchor.w && r.h == anchor.h);
            }
            checkInspector(view, work);
            ++inspectors;
            press(view, work, Act::ivView, 1);
            check(1);
            CHECK(view.outputView);
            checkInspector(view, work);
            ++inspectors;
            view.key(work, '2', false);
            check(1);
            CHECK(view.tlm);
            checkInspector(view, work);
            ++inspectors;
            view.key(work, '1', false);
            press(view, work, Act::ivView, 0);
        }
    }
    std::printf("%u plot layouts, %u inspector sequences at 96/120/144/192 DPI, ", layouts, inspectors);
}
} // namespace

void test_resilience() {
    const auto start = std::chrono::steady_clock::now();
    Fixture data;
    measurements();
    sessions(data);
    placement(data.dir);
    publication(data.dir);
    checkWelcome();
    checkCompactControls(data.work);
    checkSearch(data.work);
    checkLayout(data.work);
    const auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start);
    std::printf("seed 0x%x, %.1f ms\n", seed, elapsed.count());
}
