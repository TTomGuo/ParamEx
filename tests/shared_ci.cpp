#include "studio_fixture.h"
#include "platform/files.h"
#include "platform/fingerprint.h"

void test_shared_ci() {
    using namespace px;
    using namespace px::test;
    using ui::Str;
    Fixture fixture;
    Text error;
    const Text doc = pathText(fixture.dir / "shared.paramex"), path = pathText(fixture.dir / "shared.xlsx");
    const Sheet cap{"cap", {{"VG","C [pF]"},{0.,10.},{1.,10.},{2.,10.},{3.,10.}}};
    const Sheet other{"other", {{"VG","C [pF]"},{0.,70.},{1.,70.},{2.,70.},{3.,70.}}};
    const auto bytes = writeWorkbook({other, cap, {"channel", {{"VG","VD","ID"},{1.,.1,1e-5},{2.,.1,2e-5}}}}, error);
    const auto digest = sha256(bytes, error);
    CHECK(fs::create_directory(fixture.dir / "sibling"));
    CHECK(writeBytes(pathText(fixture.dir / "sibling/shared.xlsx"), writeWorkbook({other}, error), error));
    for (bool reverse : {false, true}) for (Str condition : {"verified", "missing", "wrong sheet", "wrong SHA"}) {
        Session seed;
        auto& lot = seed.cohorts.emplace_back();
        lot.name = "Lot";
        lot.geometry.widthUm = 200;
        lot.geometry.lengthUm = 20;
        lot.geometry.areaCm2 = .001;
        for (auto name : {"Left", "Right"}) {
            auto& sub = lot.substrates.emplace_back();
            sub.name = name;
            auto& d = sub.devices.emplace_back();
            d.name = "D";
            d.files.push_back({"shared.xlsx", {}, sub.name == "Left" ? "TLM" : "Transfer", {}});
            if (sub.name == "Left") d.files.push_back({"A01-output.csv", {}, "Output", {}});
            if (reverse) std::ranges::reverse(d.files);
        }
        auto& sub = lot.substrates.back();
        sub.devices.emplace_back().name = "Control";
        sub.devices.back().files.push_back({"sibling/shared.xlsx", {}, "CV", {}});
        sub.devices.emplace_back().name = "Witness";
        sub.devices.back().files.push_back({"A01-transfer.csv", {}, "Transfer", {}});
        if (reverse) std::ranges::reverse(lot.substrates);
        auto mirror = lot;
        mirror.name = "Mirror";
        seed.cohorts.push_back(std::move(mirror));
        CHECK(writeBytes(path, bytes, error) && writeBytes(doc, writeSession(seed, error), error));
        Workspace w;
        auto open = [&] { CHECK(w.load({&doc, 1}, error)); };
        auto row = [&](Str substrate, Str source, Str sweep = {}) {
            auto it = std::ranges::find_if(w.results, [&](const Result& r) {
                return r.cohort == "Lot" && r.substrate == substrate && r.source == source && (sweep.empty() || r.sweep == sweep);
            });
            CHECK(it != w.results.end());
            return size_t(it - w.results.begin());
        };
        open();
        if (condition == "verified") {
            // An unrelated edit is not permission to discard or repair a historic unresolved link.
            auto& g = w.session.cohorts.front().geometry;
            g.ciPath = "absent/shared.xlsx";
            g.ciSweep = "cap";
            w.remove(row("Left", "A01-output.csv"), false);
            CHECK(g.ciPath == "absent/shared.xlsx" && g.ciSweep == "cap" && !std::isfinite(g.ci));
            open();
        }
        CHECK(w.applyCi(row("Right", "shared.xlsx", "cap"), error));
        auto sample = [&](double ci) {
            const auto& g = w.session.cohorts.front().geometry;
            const auto* mu = ui::findMetric(w.results[row("Right", "A01-transfer.csv")], "mu_sat", "Forward");
            CHECK(mu && (std::isfinite(ci) ? std::abs(g.ci-ci) < 1e-8 && std::abs(mu->value-16.6/ci) < 1e-8 :
                                            !std::isfinite(g.ci) && !std::isfinite(mu->value)));
        };
        sample(10);
        // Change the retained assignment's evidence, not the pin. A legacy source need not have a hash.
        auto& retained = w.device(row("Right", "shared.xlsx"))->files.front();
        if (condition == "wrong SHA") retained.sha256 = Text(64, '0');
        if (condition == "wrong sheet") retained.sha256.clear();
        const auto expectedHash = retained.sha256;
        CHECK(w.save(doc, error));
        if (condition == "missing") CHECK(fs::remove(fixture.dir / "shared.xlsx"));
        if (condition == "wrong sheet") CHECK(writeBytes(path, writeWorkbook({other}, error), error));
        open();
        // Source-only leaves the neighbour on Left/D; whole-device must also erase its cached input.
        w.remove(row("Left", "shared.xlsx"), reverse);
        CHECK(std::ranges::count_if(w.results, [](const Result& r) { return r.cohort == "Lot" && r.substrate == "Left"; }) == (reverse ? 0 : 1));
        for (int replay = 0; replay < 3; ++replay) {
            if (replay) { CHECK(w.save(doc, error)); open(); }
            const auto i = row("Right", "shared.xlsx");
            const auto& current = w.session.cohorts.front().geometry;
            CHECK(current.ciPath == "shared.xlsx" && current.ciSweep == "cap" && current.ciSource == "CV");
            CHECK(w.device(i)->files.front().sha256 == expectedHash);
            sample(condition == "verified" ? 10 : missing);
            if (condition != "verified") CHECK(std::ranges::find(w.results[i].analysis.diagnostics,
                "Expected linked capacitance sweep did not supply Ci.") != w.results[i].analysis.diagnostics.end());
        }
        if (condition == "missing" || condition == "wrong sheet") {
            CHECK(writeBytes(path, bytes, error));
            open();
            CHECK(w.device(row("Right", "shared.xlsx"))->files.front().sha256 == digest);
            sample(10);
        }
        // Neither the other lot's exact workbook nor this lot's same-named sibling owns the pin.
        w.remove(row("Right", "shared.xlsx"), !reverse);
        const auto& unpinned = w.session.cohorts.front().geometry;
        CHECK(unpinned.ciPath.empty() && unpinned.ciSweep.empty());
        sample(70);
        w.remove(row("Right", "sibling/shared.xlsx"), false);
        CHECK(unpinned.ciSource.empty());
        sample(missing);
    }
}
