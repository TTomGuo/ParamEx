#include "studio_fixture.h"
#include "platform/files.h"

void test_tlm_group() {
    using namespace px;
    using namespace px::test;
    using namespace px::ui;
    Fixture fixture;
    Text error;
    const auto packed = pathText(fixture.dir / "packed.xlsx");
    const auto bytes = writeWorkbook({{"TLM", {{"VG", "ID"}, {1., 1e-5}, {2., 2e-5}}},
                                      {"Repeat", {{"VG", "ID [pA]"}, {0., 5.}, {1., 5.}, {2., 5.}}}},
                                     error);
    CHECK(error.empty() && writeBytes(packed, bytes, error));
    const auto path = pathText(fixture.dir / "groups.paramex");
    for (bool rejectedOnly : {false, true})
        for (size_t shift : {0u, 1u}) {
            Session seed;
            auto add = [](Substrate& sub, Text device, Text file, Text family, double width) -> Device& {
                auto& d = sub.devices.emplace_back();
                d.name = device;
                d.geometry.widthUm = width;
                d.files.push_back({file, {}, family, {}});
                return d;
            };
            for (size_t c : {0u, 1u}) {
                auto& lot = seed.cohorts.emplace_back();
                lot.name = c ? "Lot B" : "Lot A";
                lot.geometry.ci = 20;
                for (size_t s : {0u, 1u}) {
                    auto& sub = lot.substrates.emplace_back();
                    sub.name = s ? "Right" : "Left";
                    if (c != shift || s != shift) {
                        add(sub, "D", "packed.xlsx", "TLM", 500);
                        continue;
                    }
                    auto& first = add(sub, "D", rejectedOnly ? "absent.csv" : "packed.xlsx", "TLM", 200);
                    auto& legacy = first.overrides.emplace_back();
                    static_cast<Override&>(legacy) = {"Rsh", "VGS=1 V", 5, 80, "legacy note"};
                    if (!rejectedOnly) add(sub, "L20", "L20.csv", "TLM", 200);
                    add(sub, "Lost", "missing.csv", "TLM", 200);
                    add(sub, "Bad TFT", "A04-transfer.xlsx", "Transfer", 500);
                    add(sub, "TFT", "A01-transfer.csv", "Transfer", 500);
                }
                lot.substrates.emplace_back().name = "Empty";
            }
            CHECK(writeBytes(path, writeSession(seed, error), error));
            Workspace w;
            CHECK(w.load({&path, 1}, error));
            const auto& lot = seed.cohorts[shift];
            const auto& sub = lot.substrates[shift];
            auto head = std::ranges::find_if(w.results, [&](const Result& r) {
                return r.cohort == lot.name && r.substrate == sub.name &&
                       (rejectedOnly ? r.source == "absent.csv" : r.source.empty());
            });
            CHECK(head != w.results.end());
            const auto row = size_t(head - w.results.begin());
            Studio view;
            view.resize(1600, 1800);
            view.key(w, '2', false);
            press(view, w, Act::group, row);
            CHECK(view.selected == row && w.hasReview(row, "TLM", "VGS=1 V"));
            CHECK(press(view, w, Act::edit, size_t(Field::width)) == StudioAction::edit);
            CHECK(view.editValue == "200" && view.commit(w, "240", error));
            CHECK(w.review(row, {"TLM", "VGS=1 V", 10, 60, {}}, error));
            CHECK(w.review(row, {"TLM", "VGS=2 V", 10, 60, {}}, error));
            for (size_t i = 0; i < w.results.size(); ++i) {
                const auto& r = w.results[i];
                if (r.source.empty()) continue;
                const bool here = r.cohort == lot.name && r.substrate == sub.name;
                // Rejected-only headers select the first raw row, not a synthesized fit.
                const bool edited =
                    here && (r.device == "D" || (!rejectedOnly && (r.device == "L20" || r.device == "Lost")));
                CHECK(w.device(i)->geometry.widthUm == (edited ? 240 : here && r.device == "Lost" ? 200 : 500));
                CHECK(w.hasReview(i, "Rsh", "VGS=2 V") == edited);
            }
            const auto& overrides = w.session.cohorts[shift].substrates[shift].devices.front().overrides;
            CHECK(std::ranges::any_of(overrides, [&](const Review& note) {
                return note.metric == "TLM" && note.branch == "VGS=1 V" && note.reason == "legacy note";
            }));
            w.reset(row, "Rsh", "VGS=1 V");
            CHECK(!w.hasReview(row, "TLM", "VGS=1 V") && w.hasReview(row, "TLM", "VGS=2 V"));
            auto survivors = w.session;
            auto& devices = survivors.cohorts[shift].substrates[shift].devices;
            devices.erase(devices.begin(), devices.end() - 2); // Only the two freestanding TFTs remain here.
            const auto expected = writeSession(survivors, error);
            const auto group = target(view, w, Act::group, row);
            const auto context = view.contextAt(w, group.x + 5, group.y + 10);
            CHECK(context && context->scope == RemovalScope::group && context->row == row &&
                  context->path.empty());
            view.hover(group.x + group.w - 15, group.y + 13);
            CHECK(press(view, w, Act::remove) == StudioAction::none);
            CHECK(writeSession(w.session, error) == expected);
            CHECK(w.save(path, error) && w.load({&path, 1}, error));
            CHECK(writeSession(w.session, error) == expected && readBytes(packed, error) == bytes);
        }
    // Multi-sheet sources on both sides of a surviving file must not invalidate its input offset.
    Session mixed;
    auto& lot = mixed.cohorts.emplace_back();
    lot.name = "Lot";
    auto& sub = lot.substrates.emplace_back();
    sub.name = "Array";
    auto& paired = sub.devices.emplace_back();
    paired.name = "Paired";
    paired.files = {{"packed.xlsx", {}, "TLM"}, {"A01-transfer.csv", {}, "Transfer"}, {"L20.csv", {}, "TLM"}};
    auto& excluded = sub.devices.emplace_back();
    excluded.name = "Excluded";
    excluded.excluded = true;
    excluded.files.push_back({"L40.csv", {}, "TLM"});
    CHECK(writeBytes(path, writeSession(mixed, error), error));
    Workspace w;
    CHECK(w.load({&path, 1}, error) && w.results.size() == 6);
    auto copy = w;
    copy.remove(0, RemovalScope::group);
    CHECK(copy.results.size() == 2 && copy.results[0].source == "A01-transfer.csv");
    CHECK(copy.device(0)->files.size() == 1 && copy.device(1)->excluded);
    CHECK(copy.results[1].source == "L40.csv" && !copy.results[0].analysis.curves.empty());
    CHECK(w.device(0)->files.size() == 3 && w.results.size() == 6);
}
