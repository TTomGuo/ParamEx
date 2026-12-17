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

void checkLayout(Workspace& work) {
    using namespace ui;
    Studio view;
    auto& scene = StudioTestAccess::layout(view, work);
    auto finite = [](R r) {
        return std::isfinite(r.x) && std::isfinite(r.y) && std::isfinite(r.w) && std::isfinite(r.h);
    };
    unsigned layouts = 0;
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
        std::vector<R> commands;
        for (const auto& target : scene.targets) {
            const auto& r = target.r;
            CHECK(finite(r) && separate(strip, r));
            if (r.y >= stage.y) continue;
            CHECK(r.x >= 0 && r.x + r.w <= view.layout.bar.w - Tokens::captionW);
            for (auto command : commands) {
                if (!separate(command, r))
                    std::fprintf(stderr, "Header overlap at %.1f DIP, %.1f..%.1f and %.1f..%.1f\n",
                                 view.layout.bar.w, command.x, command.x + command.w, r.x, r.x + r.w);
                CHECK(separate(command, r));
            }
            commands.push_back(r);
        }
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
        for (int width : {416, 640, 800, 1024, 1159, 1160, 1161, 1280, 1558, 1920}) {
            // Match Surface::paint after rounding the physical client size.
            const auto dip = [dpi](int n) { return std::round(n * dpi / 96) * 96 / dpi; };
            const int height = width == 416 ? 320 : width == 640 ? 480 : 680;
            view.resize(dip(width), dip(height));
            view.dark = !view.dark;
            view.invalidate();
            check(2);
            if (width == 416) {
                view.key(work, 'B', false);
                check(2);
                CHECK(scene.branchIndex == 1);
                view.key(work, 'A', false);
                check(2);
                CHECK(scene.branchIndex == 0);
                continue;
            }
            const auto anchor = scene.plots.front().frame;
            for (auto branch : {1u, 2u, 0u}) {
                press(view, work, Act::branch, branch);
                check(2);
                const auto r = scene.plots.front().frame;
                CHECK(r.x == anchor.x && r.y == anchor.y && r.w == anchor.w && r.h == anchor.h);
            }
            press(view, work, Act::ivView, 1);
            check(1);
            view.key(work, '2', false);
            check(1);
            view.key(work, '1', false);
            press(view, work, Act::ivView, 0);
        }
    }
    std::printf("%u layouts at 96/120/144/192 DPI, ", layouts);
}
} // namespace

void test_resilience() {
    const auto start = std::chrono::steady_clock::now();
    Fixture data;
    measurements();
    sessions(data);
    placement(data.dir);
    publication(data.dir);
    checkLayout(data.work);
    const auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start);
    std::printf("seed 0x%x, %.1f ms\n", seed, elapsed.count());
}
