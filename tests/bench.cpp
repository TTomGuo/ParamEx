#include "studio_fixture.h"
#include "io/measurement.h"
#include "io/workbook.h"
#include "platform/files.h"
#include "platform/surface.h"
#include <windows.h>
#include <chrono>

using namespace px;
using namespace px::test;

namespace {
using Clock = std::chrono::steady_clock;
double elapsed(Clock::time_point start) {
    return std::chrono::duration<double, std::micro>(Clock::now() - start).count();
}
void report(const char* label, Vector<double> times) {
    std::ranges::sort(times);
    const auto n = times.size();
    std::printf("%s median %.3f p95 %.3f\n", label, (times[(n - 1) / 2] + times[n / 2]) / 2,
                times[n - 1 - n / 20]);
}
void batch(const char* label, auto run) {
    run();
    Vector<double> times;
    for (int i = 0; i < 20; ++i) {
        const auto start = Clock::now();
        run();
        times.push_back(elapsed(start) / 1000);
    }
    report(label, times);
}

void generate(const fs::path& dir) {
    CHECK(fs::create_directory(dir));
    Text error;
    auto save = [&](Text file, const Text& data) {
        CHECK(error.empty() && writeBytes(pathText(dir / file), data, error));
    };
    for (int i = 1; i <= 40; ++i) {
        const Text id = std::to_string(i);
        const double scale = 1e-7 * (1 + i * .01);
        Text transfer = "SetupTitle,Transfer\nW,200,um\nL,20,um\nCi,36,nF/cm2\nMeasurement.Bias,VDS,20\n"
                        "DataName,VG [V],ID [A]\n";
        Grid gates = {
            {"W", 200., "um"}, {"L", 20., "um"}, {"Ci", 36., "nF/cm2"}, {"VDS", 20.}, {"VG [V]", "ID [A]"}};
        for (int j = -60; j <= 140; ++j) {
            double v = j / 10., t = v - 2, a = scale * (t < 1 ? std::pow(10., t - 1) : t * t);
            transfer += "DataValue," + number(v) + ',' + number(a) + '\n';
            gates.push_back({v, a});
        }
        save("transfer" + id + ".csv", transfer);
        if (i > 20) continue;

        Text output = "SetupTitle,Output\nDataName,VG [V],VD [V],ID [A]\n";
        Grid drains = {{"VG [V]", "VD [V]", "ID [A]"}};
        for (double g : {4., 6., 8.})
            for (int j = 0; j <= 80; ++j) {
                double v = j * .05, a = scale * g * (v < 1 ? v : 1 + .01 * (v - 1));
                output += "DataValue," + number(g) + ',' + number(v) + ',' + number(a) + '\n';
                drains.push_back({g, v, a});
            }
        save("output" + id + ".csv", output);
        save("pair" + id + ".xlsx", writeWorkbook({{"Transfer", gates}, {"Output", drains}}, error));

        Text tlm = "SetupTitle,TLM\nW,200,um\nL," + id + ",um\nDataName,VD [V],ID [A]\n";
        for (int j = 1; j <= 40; ++j) {
            double v = .005 * j;
            tlm += "DataValue," + number(v) + ',' + number(v / (1600 + i * 900.)) + '\n';
        }
        save("tlm" + id + ".csv", tlm);
    }
}

void cli(const fs::path& input, const fs::path& out) {
    auto exe = fs::absolute("dist/ParamEx.exe");
    auto command =
        L"\"" + exe.wstring() + L"\" --extract \"" + input.wstring() + L"\" --out \"" + out.wstring() + L"\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof startup;
    PROCESS_INFORMATION process{};
    const auto start = Clock::now();
    CHECK(CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup,
                         &process));
    CloseHandle(process.hThread);
    if (WaitForSingleObject(process.hProcess, 90000) != WAIT_OBJECT_0) {
        TerminateProcess(process.hProcess, 1);
        testFailure("CLI timed out");
    }
    const double ms = elapsed(start) / 1000;
    DWORD status;
    CHECK(GetExitCodeProcess(process.hProcess, &status));
    CloseHandle(process.hProcess);
    std::printf("CLI ms %.3f exit %lu\n", ms, status);
    CHECK(status == 0 && fs::exists(out / "Results.csv"));
}

struct Scene {
    Studio view;
    Workspace& work;
    double drawUs = 0;
    static void draw(Painter& p, float width, float height, void* context) {
        auto& f = *static_cast<Scene*>(context);
        const auto start = Clock::now();
        f.view.resize(width, height);
        f.view.paint(p, f.work);
        f.drawUs = elapsed(start);
    }
};
void frames(Workspace& work) {
    HWND window = CreateWindowW(L"STATIC", L"", WS_POPUP, 0, 0, 1280, 800, nullptr, nullptr, nullptr, nullptr);
    CHECK(window);
    Scene scene{{}, work};
    auto& view = scene.view;
    view.animationsEnabled = true;
    Text error;
    Surface surface(view.measurer());
    auto paint = [&] {
        if (!surface.paint(window, 96, Scene::draw, &scene, error)) testFailure(error.c_str());
    };
    auto cold = Clock::now();
    paint();
    std::printf("Cold build+present ms %.3f incl. Surface %.3f\n", scene.drawUs / 1000, elapsed(cold) / 1000);
    auto handle = view.handle("VT", true);
    CHECK(handle.w > 0);
    const float x = handle.x + handle.w / 2, y = handle.y + handle.h / 2;
    const auto open = target(view, work, ui::Act::open);
    view.down(work, x, y);
    Vector<double> frame, cpu;
    for (int i = 0; i < 200; ++i) {
        if (i == 100) {
            view.key(work, 27, false);
            view.animationsEnabled = false;
        }
        const auto start = Clock::now();
        if (i < 100)
            view.move(work, x + float(i % 25 - 12) * 2, y);
        else
            CHECK(view.hover(i % 2 ? -1.f : open.x + 4, i % 2 ? -1.f : open.y + 4));
        const auto event = elapsed(start);
        paint();
        frame.push_back(elapsed(start));
        cpu.push_back(event + scene.drawUs);
        CHECK(!view.animating());
        if (i == 0) CHECK(StudioTestAccess::layout(view, work).dragMoved);
    }
    report("Drag us", {cpu.begin(), cpu.begin() + 100});
    report("Hover us", {cpu.begin() + 100, cpu.end()});
    report("Interactive event+build+present us", cpu);
    report("Interactive incl. Surface us", frame);
    // Measure easing separately from the reduced-motion crossings above.
    view.animationsEnabled = true;
    cpu.clear();
    for (int i = 0; i < 100; ++i) {
        const auto start = Clock::now();
        view.advanceAnimations(16. * (i + 1));
        if (i % 10 == 0) {
            const bool enter = i % 20 == 0;
            CHECK(view.hover(enter ? open.x + 4 : -1.f, enter ? open.y + 4 : -1.f));
        }
        const auto event = elapsed(start);
        paint();
        cpu.push_back(event + scene.drawUs);
    }
    report("Hover easing us", cpu);
    CHECK(!view.animating());

    view.animationsEnabled = false;
    CHECK(SetWindowPos(window, nullptr, 0, 0, 1080, 800, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
    paint();
    press(view, work, ui::Act::toggleInspector);
    paint();
    CHECK(view.layout.inspector.w > 0);
    const auto plot = StudioTestAccess::layout(view, work).plots.front().frame;
    cpu.clear();
    frame.clear();
    for (int i = 0; i < 100; ++i) {
        const auto start = Clock::now();
        CHECK(view.hover(plot.x + plot.w * (.2f + .001f * i), plot.y + plot.h * .25f));
        const auto event = elapsed(start);
        paint();
        cpu.push_back(event + scene.drawUs);
        frame.push_back(elapsed(start));
    }
    report("Compact readout us", cpu);
    report("Compact incl. Surface us", frame);
    DestroyWindow(window);
}
} // namespace

void benchmark(const fs::path& fixedInput) {
    Fixture fixture(true);
    frames(fixture.work);
    const auto input = fixture.dir / "batch";
    if (fixedInput.empty())
        generate(input);
    else
        fs::copy(fixedInput, input, fs::copy_options::recursive);
    Text error;
    const auto dir = pathText(input);
    auto files = listFiles(dir, error);
    CHECK(error.empty() && files.size() == 100);
    auto parse = [&](std::string_view ext, size_t expected) {
        size_t count = 0;
        for (auto& path : files)
            if (path.ends_with(ext)) {
                auto bytes = readBytes(path, error);
                CHECK(error.empty());
                count += readMeasurement(path, bytes, error).size();
                CHECK(error.empty());
            }
        CHECK(count == expected);
    };
    batch("CSV ms", [&] { parse(".csv", 80); });
    batch("XLSX ms", [&] { parse(".xlsx", 40); });
    batch("Parse 100 ms", [&] { parse("", 120); });
    batch("Parse+extract 100 ms", [&] {
        Workspace work;
        CHECK(work.load({&dir, 1}, error) && work.results.size() == 121);
        CHECK(work.results.back().family == "TLM" && !work.results.back().analysis.tlmGates.empty());
    });
    Workspace work;
    CHECK(work.load({&dir, 1}, error));
    batch("Recompute 120 sweeps ms", [&] {
        work.recompute();
        CHECK(work.results.size() == 121 && !work.results.back().analysis.tlmGates.empty());
    });
    batch("Copy and remove 20 TLM sources ms", [&] {
        Workspace copy = work;
        Studio view;
        view.remove(copy, copy.results.size() - 1, RemovalScope::group);
        CHECK(copy.results.size() == 100 && !copy.results.back().source.empty());
    });
    Text repeated = "SetupTitle,Transfer\nMeasurement.Bias,VDS,20\n";
    for (int i = 0; i < 500; ++i) repeated += "DataName,VG [V],ID [A]\nDataValue,1,1e-8\nDataValue,2,2e-8\n";
    batch("500 same-title sweep blocks ms", [&] {
        auto blocks = readMeasurement("many.csv", repeated, error);
        CHECK(error.empty() && blocks.size() == 500 && blocks.back().name == "Transfer [500]");
    });
    Session session;
    auto& lot = session.cohorts.emplace_back();
    lot.name = "Lot";
    auto& wafer = lot.substrates.emplace_back();
    wafer.name = "Wafer";
    for (int i = 10000; i < 15000; ++i) wafer.devices.emplace_back().name = "Device " + std::to_string(i);
    batch("Write session 5000 devices ms", [&] {
        auto text = writeSession(session, error);
        CHECK(error.empty() && !text.empty());
    });
    const auto sheets = resultTables(work.results);
    batch("Export XLSX ms", [&] {
        auto bytes = writeWorkbook(sheets, error);
        CHECK(error.empty() && !bytes.empty());
    });
    batch("Export CSV ms", [&] {
        for (const auto& sheet : sheets) CHECK(!writeCsv(sheet.rows, error).empty() && error.empty());
    });
    cli(input, fixture.dir / "results");
}
