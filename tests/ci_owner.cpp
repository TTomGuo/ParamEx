#include "studio_fixture.h"
#include "platform/files.h"

void test_ci_owner() {
    using namespace px;
    using namespace px::test;
    Fixture f;
    Text error;
    const auto doc = pathText(f.dir / "pin.paramex"), copy = pathText(f.dir / "sub/copy.paramex");
    CHECK(fs::create_directory(f.dir / "sub"));
    const auto book = writeWorkbook({{"cap", {{"VG","C [pF]"},{0.,10.},{1.,10.},{2.,10.},{3.,10.}}}}, error);
    CHECK(writeBytes(pathText(f.dir / "shared.xlsx"), book, error));
    const Text base = pathText(f.dir);
    fs::create_hard_link(f.dir / "shared.xlsx", f.dir / "linked.xlsx");
    Vector<Text> aliases{"shared.xlsx", "linked.xlsx"};
    if (fs::exists(f.dir / "SHARED.xlsx")) aliases.emplace_back("sub/../SHARED.xlsx");
    else { // A case-sensitive fixture: same bytes, distinct files.
        CHECK(writeBytes(base + "/SHARED.xlsx", book, error));
        CHECK(matchSource(base, "shared.xlsx", "SHARED.xlsx") == SourceMatch::different);
    }
    CHECK(writeBytes(base + "/sub/SHARED.xlsx", book, error));
    CHECK(matchSource(base, "shared.xlsx", "sub/SHARED.xlsx") == SourceMatch::different);
    CHECK(relativePath(base + "/sub/SHARED.xlsx", base + "/Sub", error, true) == "../sub/SHARED.xlsx");
    for (const Text& spelling : aliases)
    for (bool reverse : {false,true}) for (const Text choice : {"D","Twin","legacy equal","legacy conflict","legacy partial"}) {
        Session seed;
        auto& lot = seed.cohorts.emplace_back();
        lot.name = "Lot";
        auto& g = lot.geometry;
        g.areaCm2 = .001;
        g.widthUm = 200;
        g.lengthUm = 20;
        auto add = [](Substrate& sub, Text name, Text file) -> Device& {
            auto& d = sub.devices.emplace_back();
            d.name = name;
            d.files.push_back({file,{},{},{}});
            return d;
        };
        auto& left = lot.substrates.emplace_back();
        left.name = "Left";
        add(left,"D","shared.xlsx");
        auto& right = lot.substrates.emplace_back();
        right.name = "Right";
        add(right,"D","shared.xlsx");
        auto& twin = add(right,"Twin",spelling);
        if (choice != "legacy equal") twin.geometry.areaCm2 = .002;
        if (choice == "legacy partial") twin.files.front().sha256.assign(64, '0');
        add(right,"Witness","A01-transfer.csv");
        if (reverse) {
            std::ranges::reverse(right.devices);
            std::ranges::reverse(lot.substrates);
        }
        const bool legacy = choice.starts_with("legacy");
        if (legacy) { g.ciSource = "CV"; g.ciPath = "shared.xlsx"; g.ciSweep = "cap"; }
        auto mirror = lot;
        mirror.name = "Other lot";
        seed.cohorts.push_back(std::move(mirror));
        Text bytes = writeSession(seed,error);
        if (legacy) bytes.replace(bytes.find("\"version\":3"), 11, "\"version\":2");
        CHECK(writeBytes(doc,bytes,error));
        Workspace w;
        CHECK(w.load({&doc,1},error));
        auto row = [&](const Text& sub, const Text& device) {
            const auto it = std::ranges::find_if(w.results,[&](const Result& r){
                return r.cohort == "Lot" && r.substrate == sub && r.device == device;
            });
            CHECK(it != w.results.end());
            return size_t(it-w.results.begin());
        };
        auto check = [&](double ci, const char* diagnostic = nullptr) {
            const auto& settings = w.session.cohorts.front().geometry;
            for (const auto& r : w.results) if (r.cohort == "Lot" && r.family == "CV")
                CHECK(r.contributesLotCi == (!diagnostic && settings.acceptsOwner(r.substrate, r.device)));
            const auto i = row("Right","Witness");
            const auto* mu = ui::findMetric(w.results[i],"mu_sat","Forward");
            CHECK(mu);
            if (diagnostic) {
                CHECK(!std::isfinite(settings.ci) && !std::isfinite(mu->value) && mu->status == "Err");
                const auto& why = w.results[i].analysis.diagnostics;
                CHECK(!why.empty() && why.front().find(diagnostic) != Text::npos);
                Studio view;
                view.resize(1500,1000);
                view.selected = i;
                const auto& scene = StudioTestAccess::layout(view,w);
                CHECK(std::ranges::any_of(scene.items, [](const ui::Item& item){ return item.text.find("Reselect lot C-V") != Text::npos; }));
            } else CHECK(std::abs(settings.ci-ci) < 1e-8 && std::abs(mu->value-16.6/ci) < 1e-8);
        };
        const bool ambiguous = legacy && choice != "legacy equal";
        const double ci = choice == "Twin" ? 5 : 10;
        if (spelling == "linked.xlsx" && choice == "legacy equal") {
            CHECK(fs::remove(f.dir / "linked.xlsx") && w.load({&doc,1},error));
            check(missing,"file identity is unverified");
            CHECK(w.device(row("Right","Twin"))->files.front().sha256.empty());
            CHECK(w.save(copy,error) && w.load({&copy,1},error));
            check(missing,"file identity is unverified");
            fs::create_hard_link(f.dir / "shared.xlsx", f.dir / "linked.xlsx");
            CHECK(w.load({&copy,1},error));
        }
        if (!legacy) CHECK(w.applyCi(row("Right",choice),error));
        check(ci, ambiguous ? "disagree or are unverified" : nullptr);
        w.remove(row("Left","D"),reverse);
        for (auto dest : {doc,copy,copy}) {
            CHECK(w.save(dest,error));
            w = Workspace{}; // New document base, including Save As to another directory.
            CHECK(w.load({&dest,1},error));
            const auto& owner = w.session.cohorts.front().geometry.ciOwner;
            CHECK(legacy ? !owner : owner && owner->substrate == "Right" && owner->device == choice);
            check(ci, ambiguous ? "disagree or are unverified" : nullptr);
        }
        const Text selected = choice == "Twin" ? "Twin" : "D";
        if (legacy) CHECK(w.applyCi(row("Right",selected),error));
        check(ci);
        auto i = row("Right",selected);
        w.device(i)->geometry.areaCm2 = .004;
        w.recompute();
        check(2.5); // Refit the selected assignment, not a cached Ci.
        if (spelling == "linked.xlsx" && selected == "D") {
            // A missing hard-link name is not evidence that the remaining assignment is unrelated.
            CHECK(fs::remove(f.dir / "linked.xlsx"));
        }
        w.remove(i,!reverse);
        check(missing,"assignment is absent");
        CHECK(w.save(copy,error) && w.load({&copy,1},error));
        check(missing,"assignment is absent");
        auto& manual = w.device(row("Right","Witness"))->geometry;
        manual.ciSource = "Manual";
        manual.ci = 20;
        w.recompute();
        const auto* mu = ui::findMetric(w.results[row("Right","Witness")],"mu_sat","Forward");
        CHECK(mu && std::abs(mu->value-.83) < 1e-8 && !std::isfinite(w.session.cohorts.front().geometry.ci));
        if (!fs::exists(f.dir / "linked.xlsx")) fs::create_hard_link(f.dir / "shared.xlsx", f.dir / "linked.xlsx");
        w.remove(row("Right",selected == "D" ? "Twin" : "D"),reverse);
        const auto& cleared = w.session.cohorts.front().geometry;
        CHECK(!cleared.ciOwner && cleared.ciPath.empty() && cleared.ciSweep.empty());
    }
    for (const Text owner : {"null", "{}", R"({"device":"D"})", R"({"substrate":1,"device":"D"})",
                             R"({"substrate":"S","device":" "})"}) {
        readSession(R"({"cohorts":[{"name":"Lot","geometry":{"ciSource":"CV","ciPath":"book","ciSweep":"cap","ciOwner":)"
                    + owner + R"(},"substrates":[]}]})",error);
        CHECK(!error.empty()); // Never downgrade malformed ownership to a usable legacy pin.
    }
}
