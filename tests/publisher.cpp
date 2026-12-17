#include "test.h"
#include "platform/files.h"
#include "core/utf.h"
#include <filesystem>
#include <fstream>
#include "app/entry.h"
#include "ui/workspace.h"
#include "ui/studio_impl.h"
#include "io/session.h"
#include "io/tables.h"
#include <chrono>
#include <cmath>

using namespace px;
namespace fs = std::filesystem;
static px::Text utf8Path(const fs::path& path) {
    auto text = path.generic_u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}
void test_tables() {
    px::Text error;
    px::Vector<Result> results;
    for (double value : {1., 3., 6.}) {
        Result r{"test", "sample", value == 6 ? "B" : "A", "Transfer", "sweep.csv", "", "VDS=10 V", {}};
        for (auto key : {"VT", "Ion", "Ioff"}) {
            Metric m;
            m.key = key;
            m.branch = "Forward";
            m.value = value;
            r.analysis.metrics.push_back(m);
        }
        results.push_back(r);
    }
    auto rejected = results.back();
    rejected.device = "C";
    for (auto& m : rejected.analysis.metrics) m.status = "Err";
    results.push_back(rejected);
    for (auto key : {"direction", "rows"}) {
        auto& m = results.back().analysis.metrics.emplace_back();
        m.key = key;
        m.branch = "Metadata";
        m.value = 1;
    }
    auto sheets = resultTables(results);
    auto bytes = writeWorkbook(sheets, error);
    CHECK(error.empty());
    auto decoded = readWorkbook(bytes, error);
    CHECK(error.empty());
    CHECK(decoded.size() == 3);
    const auto& summary = decoded[1].rows;
    CHECK(summary.size() == 3);
    bool sawGsd = false, sawCov = false;
    for (size_t i = 4; i < summary[0].size(); ++i) {
        auto key = std::get<px::Text>(summary[0][i]);
        auto stat = std::get<px::Text>(summary[1][i]);
        double value = std::get<double>(summary[2][i]);
        CHECK(key != "direction" && key != "rows");
        if (stat == "Mean") CHECK(value == 4);
        if (stat == "n") CHECK(value == 2);
        if (stat == "n_rejected") CHECK(value == 1);
        if (stat == "GSD") {
            CHECK(key.starts_with("Ioff") && std::abs(value - std::exp(std::log(3.) / std::sqrt(2.))) < 1e-12);
            sawGsd = true;
        }
        if (stat == "CoV (%)") {
            CHECK(key.starts_with("Ion") && std::abs(value - std::sqrt(8.) * 25) < 1e-12);
            sawCov = true;
        }
    }
    CHECK(sawGsd && sawCov);
    // Summary columns are ordered by key, not acquisition order; detail keeps even internal metrics.
    CHECK(std::get<Text>(summary[0][4]) == "Ioff (A)" && std::get<Text>(summary[0].back()) == "VT (V)");
    CHECK(std::get<Text>(decoded[0].rows.back()[8]) == "rows");
    // A metric first seen in another cohort still has a column (and zero count) in this one.
    auto& late = results.emplace_back();
    late.cohort = "z";
    late.analysis.metrics.emplace_back().key = "zz";
    const auto sparse = resultTables(results)[1].rows;
    CHECK(sparse.size() == 4 && std::get<Text>(sparse[0].back()) == "zz");
    CHECK(std::get<Text>(sparse[1].back()) == "n_rejected");
    CHECK(std::get<double>(sparse[2].back()) == 0 && std::get<double>(sparse[3].back()) == 1);
    CHECK(resultTables({})[1].rows == Grid({{"Cohort", "Family", "Condition", "Branch"}, {"", "", "", ""}}));
    Result transfer{"test", "sample", "D", "Transfer", "", "", "", {}};
    auto& ss = transfer.analysis.metrics.emplace_back();
    ss.key = "SS";
    ss.branch = "Forward";
    ss.value = 1000;
    auto ssTables = resultTables({&transfer, 1});
    CHECK(ui::metricUnit(ss.key) == "mV/dec" && ui::fmt(ss.value) == "1000");
    const auto& detail = ssTables[0].rows[1];
    const auto& bottom = ssTables[1].rows;
    CHECK(std::get<double>(detail[9]) == ss.value && std::get<px::Text>(detail[10]) == ui::metricUnit(ss.key));
    CHECK(std::get<px::Text>(bottom[0][4]) == "SS (mV/dec)" && std::get<double>(bottom[2][4]) == ss.value);
    CHECK(writeCsv({{px::Text("a,b\"c"), 1.2345678901234567}}, error) == "\"a,b\"\"c\",1.2345678901234567\r\n");
    CHECK(writeCsv({{px::Text("=a,b"), px::Text("+x"), px::Text("-3"), px::Text("@note"), -3.}}, error) ==
          "\"'=a,b\",'+x,'-3,'@note,-3\r\n");
    CHECK(writeCsv({{1.0, missing}}, error).empty() && error == "non-finite number");
}

static void test_paths() {
    Text error;
    CHECK(parentPath(R"(C:\試料\run.csv)") == "C:/試料");
    CHECK(fileName(R"(C:\試料\run.csv)") == "run.csv");
    CHECK(relativePath("C:/Å/試料/run.csv", "c:/å/Archive", error) == "../試料/run.csv");
    CHECK(relativePath("E:/試料/run.csv", "C:/lab", error) == "E:/試料/run.csv");
    CHECK(relativePath("C:/a/b.csv", "E:/x/y", error) == "C:/a/b.csv" && error.empty());
    CHECK(relativePath("//server/data/run.csv", "//SERVER/archive", error) == "//server/data/run.csv");
    CHECK(relativePath("//server/data/run.csv", "//SERVER/Data", error) == "run.csv");
    CHECK(relativePath("C:/lab", "C:/lab", error) == "." && error.empty());
    CHECK(absolutePath("invalid\xff", error).empty() && error == invalidUnicode);
    error.clear();
    CHECK(joinPath("C:/lab", Text("a\0b", 3), error).empty() && error == "Embedded NUL in Windows text");
}
void test_extraction() {
    test_paths();
    px::Text error;
    auto read = [&](const px::Text& path) {
        auto bytes = readBytes(path, error);
        CHECK(error.empty());
        return bytes;
    };
    auto dir = fs::temp_directory_path() /
               ("paramex-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    CHECK(fs::create_directory(dir));
    const auto base = utf8Path(dir);
    const auto first = base + "/試料.csv", second = base + "/測定.csv";
    CHECK(writeBytes(first, "new", error) && writeBytes(second, "existing", error));
    CHECK(!renameFile(first, second, error) && error.starts_with("Cannot rename"));
    error.clear();
    CHECK(read(first) == "new" && read(second) == "existing");
    CHECK(writeBytes(base + "/cap.csv", "VG (V),C (F)\n0,1e-11\n1,2e-11\n2,2e-11\n3,2e-11\n4,2e-11\n", error));
    auto invalidPath = base + "/cap.csv" + '\0' + "suffix";
    CHECK(readBytes(invalidPath, error).empty() && error == "Embedded NUL in Windows text");
    error.clear();
    const auto dataDir = base + "/曲線 café";
    const auto capFile = dataDir + "/+capacité 測定.csv";
    CHECK(makeDirectory(dataDir, error));
    const auto original = read(base + "/cap.csv");
    CHECK(writeBytes(capFile, original, error) && read(capFile) == original);
    CHECK(listFiles(dataDir, error) == Vector<Text>{capFile} && error.empty());
    for (const Text& suffix : {Text("\0suffix", 7), Text("\xc0\xaf"), Text("\xed\xa0\x80"), Text("\xff")}) {
        const auto bad = capFile + suffix;
        const std::string_view reason = suffix.front() == '\0' ? "Embedded NUL in Windows text" : invalidUnicode;
        CHECK(readBytes(bad, error).empty() && error == reason);
        error.clear();
        CHECK(!writeBytes(bad, "must never reach the valid path", error) && error == reason);
        error.clear();
        CHECK(listFiles(bad, error).empty() && error == reason);
        error.clear();
        CHECK(relativePath(bad, base, error).empty() && error == reason);
        error.clear();
        CHECK(relativePath(capFile, bad, error).empty() && error == reason);
        error.clear();
        CHECK(read(capFile) == original);
    }
    Workspace unicode;
    CHECK(unicode.load({&capFile, 1}, error) && unicode.results.size() == 1);
    const auto reviewDir = base + "/séance 保存";
    const auto reviewFile = reviewDir + "/revue 曲線.paramex";
    CHECK(makeDirectory(reviewDir, error) && unicode.save(reviewFile, error));
    const auto unicodeSession = readSession(read(reviewFile), error);
    CHECK(error.empty() && unicodeSession.cohorts.at(0).substrates.at(0).devices.at(0).files.at(0).path ==
                               "../曲線 café/+capacité 測定.csv");
    CHECK(writeBytes(reviewDir + "/" + fileName(capFile), "VG,C\n0,9e-11\n1,9e-11\n2,9e-11\n", error));
    for (const auto& folder : {dataDir, reviewDir}) {
        const auto csv = folder + "/report.csv", xlsx = folder + "/report.xlsx";
        CHECK(unicode.exportTable(csv, error) && unicode.exportTable(xlsx, error));
        const auto report = readWorkbook(read(xlsx), error);
        const auto expected = folder == dataDir ? "./" + fileName(capFile) : "../曲線 café/" + fileName(capFile);
        auto detailRows = resultTables(unicode.results).front().rows;
        for (size_t i = 1; i < detailRows.size(); ++i) {
            detailRows[i][4] = expected;
            CHECK(std::get<Text>(report.front().rows[i][4]) == expected);
        }
        CHECK(read(csv) == writeCsv(detailRows, error));
        CHECK(joinPath(folder, expected, error) == capFile && unicode.matchesSavedSession(reviewFile));
    }
    CHECK(!unicode.exportTable(capFile, error) && error.starts_with("Output would overwrite an input"));
    error.clear();
    Workspace unicodeRestored;
    CHECK(unicodeRestored.load({&reviewFile, 1}, error) && unicodeRestored.results.size() == 1);
    CHECK(joinPath(reviewDir, unicodeRestored.results.front().source, error) == capFile && error.empty());
    CHECK(unicodeRestored.matchesSavedSession(reviewFile));
    px::Text transferCsv = "VDS,-20\nVG,ID,IG\n";
    for (int i = -12; i <= 20; ++i) {
        double t = .5 * i;
        double amps = t < 1 ? 1e-7 * std::pow(10., t - 1) : 1e-7 * t * t;
        transferCsv += number(-t) + "," + number(-amps) + ",1e-12\n";
    }
    CHECK(writeBytes(base + "/transfer.csv", transferCsv, error));
    auto session = readSession(
        R"({"version":2,"cohorts":[{"name":"Film","geometry":{"widthUm":100,"lengthUm":10,"ciSource":"Manual","ci":40},"substrates":[{"name":"S","devices":[{"name":"TFT","files":[{"path":"transfer.csv"}]}]}]}]})",
        error);
    CHECK(error.empty());
    auto& tft = session.cohorts.front().substrates.front().devices.back();
    auto& review = tft.overrides.emplace_back();
    review.source = "transfer.csv";
    review.sweep = "transfer.csv";
    review.metric = "VT";
    review.branch = "Forward";
    review.xMin = -10;
    review.xMax = -6;
    auto project = writeSession(session, error);
    CHECK(error.empty() && writeBytes(base + "/project.paramex", project, error));
    px::Vector<px::Text> inputs = {base + "/project.paramex"};
    Workspace w;
    CHECK(w.load(inputs, error));
    CHECK(w.results.size() == 1 && w.results[0].family == "Transfer");
    for (const double upper : {1., 2., missing, std::numeric_limits<double>::infinity()})
        CHECK(!w.review(0, {"VT", "Forward", 2, upper}, error) && !error.empty());
    CHECK(!w.exportTable(base + "/bad.extension", error) && !error.empty());
    CHECK(w.save(base + "/reviewed.paramex", error));
    Workspace restored;
    px::Vector<px::Text> savedInput = {base + "/reviewed.paramex"};
    CHECK(restored.load(savedInput, error));
    CHECK(!restored.dirty() && restored.matchesSavedSession(savedInput.front()));
    auto alternate = read(savedInput.front());
    const Text width = "\"widthUm\":100";
    auto at = alternate.find(width);
    CHECK(at != Text::npos);
    alternate.replace(at, width.size(), "\"widthUm\":1.00e2");
    CHECK(writeBytes(savedInput.front(), alternate, error) && !restored.matchesSavedSession(savedInput.front()));
    CHECK(restored.hasReview(0, "VT", "Forward"));
    CHECK(restored.review(0, {"VT", "Forward", -9, -5}, error));
    CHECK(restored.dirty() && !restored.matchesSavedSession(savedInput.front()));
    CHECK(!restored.save(savedInput.front(), error) && error.find("changed on disk") != Text::npos);
    error.clear();
    CHECK(restored.dirty() && read(savedInput.front()) == alternate);
    const Text recovered = base + "/recover.paramex";
    CHECK(restored.save(recovered, error) && read(savedInput.front()) == alternate);
    CHECK(makeDirectory(base + "/out", error));
    {
        PublicationLock owner(base + "/out", error);
        CHECK(error.empty());
        CHECK(!w.bundle(base + "/out", error));
        CHECK(error.starts_with("Cannot lock output directory"));
    }
    error.clear();
    CHECK(!fs::exists(dir / "out" / ".paramex-publish.lock"));
    CHECK(extract(inputs, base + "/out", error) == 0);
    auto saved = readSession(read(base + "/out/session.paramex"), error);
    CHECK(error.empty());
    auto& dev = saved.cohorts[0].substrates[0].devices[0];
    CHECK(dev.files[0].sha256.size() == 64);
    CHECK(dev.files[0].path == "../transfer.csv" && saved.cohorts[0].geometry.ciSource == "Manual" &&
          saved.cohorts[0].geometry.ci == 40);
    CHECK(readWorkbook(read(base + "/out/results.xlsx"), error).size() == 3);
    CHECK(listFiles(base + "/out", error).size() == 5);
    auto summaryBefore = read(base + "/out/Summary.csv");
    // Simulate an open results table after earlier output files have already been installed.
    CHECK(writeBytes(base + "/out/Diagnostics.csv", "previous diagnostics", error));
    {
        std::ifstream lock(dir / "out" / "Results.csv", std::ios::binary);
        CHECK(lock.is_open());
        CHECK(!w.bundle(base + "/out", error));
        CHECK(error == "File in use. Close it and retry: Results.csv (Win32 32)");
    }
    error.clear();
    CHECK(read(base + "/out/Diagnostics.csv") == "previous diagnostics");
    CHECK(read(base + "/out/Summary.csv") == summaryBefore);
    inputs = {base + "/out/session.paramex"};
    CHECK(extract(inputs, base + "/nested/verified", error) == 0);
    CHECK(read(base + "/nested/verified/Results.csv").find("Manual,,-10,-6") != px::Text::npos);
    review.sweep = "Removed sheet";
    inputs = {base + "/unmatched.paramex"};
    CHECK(writeBytes(inputs.front(), writeSession(session, error), error));
    CHECK(extract(inputs, base + "/unmatched", error) == 2);
    CHECK(read(base + "/unmatched/Diagnostics.csv")
              .find("Film,S,TFT,,../transfer.csv,,,Warn,VT review not applied") != Text::npos);
    CHECK(read(base + "/unmatched/Results.csv").find("review not applied") == Text::npos);
    CHECK(writeBytes(base + "/transfer.csv", "changed source bytes", error));
    inputs = {base + "/out/session.paramex"};
    CHECK(extract(inputs, base + "/replay", error) == 2);
    auto replay = readSession(read(base + "/replay/session.paramex"), error);
    CHECK(error.empty());
    CHECK(read(base + "/replay/Diagnostics.csv").find("SHA-256 differs") != px::Text::npos);
    CHECK(writeBytes(base + "/out/notes.txt", "user notes", error));
    inputs = {base + "/cap.csv"};
    CHECK(extract(inputs, base + "/out", error) == 2);
    CHECK(read(base + "/out/notes.txt") == "user notes");
    inputs = {base + "/missing.csv", base + "/cap.csv"};
    CHECK(extract(inputs, base + "/bad", error) == 2);
    CHECK(readWorkbook(read(base + "/bad/results.xlsx"), error)[0].rows.size() == 3);
    CHECK(read(base + "/bad/Diagnostics.csv").find("missing.csv") != Text::npos);
    fs::remove(dir / "cap.csv");
    inputs = {base + "/out/session.paramex"};
    CHECK(extract(inputs, base + "/missing-ref", error) == 2);
    CHECK(read(base + "/missing-ref/Diagnostics.csv").find("cap.csv") != Text::npos);
    for (auto bytes : {"{incomplete", R"({"version":99,"cohorts":[]})"}) {
        error.clear();
        inputs = {base + "/invalid.paramex"};
        CHECK(writeBytes(inputs.front(), bytes, error));
        CHECK(extract(inputs, base + "/invalid-output", error) == 1 && !error.empty());
        CHECK(!fs::exists(dir / "invalid-output"));
    }
    inputs.push_back(base + "/transfer.csv");
    CHECK(extract(inputs, base + "/invalid-output", error) == 1 && !fs::exists(dir / "invalid-output"));
    CHECK(extract({}, base, error) == 1 && !error.empty());
    fs::remove_all(dir);
}
