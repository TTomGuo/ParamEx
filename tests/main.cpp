#include <cstdio>
#include <filesystem>
#include <string_view>
void benchmark(const std::filesystem::path&);
void test_core();
void test_updater();
void test_session();
void test_io();
void test_physics();
void test_tables();
void test_extraction();
void test_studio();
void test_tlm_group();
void test_resilience();
void render_previews(const std::filesystem::path&);
void checkExplorerIcon(const wchar_t* executable);

int wmain(int argc, wchar_t** argv) {
    if ((argc == 2 || argc == 3) && std::wstring_view(argv[1]) == L"--bench") {
        benchmark(argc == 3 ? argv[2] : L"");
        return 0;
    }
    if (argc == 3 && std::wstring_view(argv[1]) == L"--render-previews") {
        render_previews(argv[2]);
        std::puts("PASS Studio previews at 96, 144 and 192 DPI");
        return 0;
    }
    if (argc == 3 && std::wstring_view(argv[1]) == L"--check-explorer-icon") {
        checkExplorerIcon(argv[2]);
        std::puts("PASS Explorer 256x256 icon with visible bounds [2,2..253,253]");
        return 0;
    }
    if (argc != 1) return 1;
    struct Group {
        const char* name;
        void (*run)();
    };
    Group groups[] = {
        {"Core numerics, Unicode, JSON and SHA-256", test_core},
        {"Release versions, offline verification and executable replacement", test_updater},
        {"Session hierarchy, geometry and review round-trip", test_session},
        {"B1500A, delimited text, DEFLATE ZIP and XLSX ingestion", test_io},
        {"Transfer Lin/Sat/SS, Output, TLM and statistics", test_physics},
        {"Cohort numeric CSV and XLSX results", test_tables},
        {"Headless extraction, session replay and diagnostics", test_extraction},
        {"Studio layout, keyboard, fit handles and reviewed provenance", test_studio},
        {"TLM group review, geometry and source removal", test_tlm_group},
        {"Deterministic input mutations, publication faults and Studio geometry", test_resilience},
    };
    for (auto g : groups) {
        g.run();
        std::printf("PASS %s\n", g.name);
    }
    std::printf("%zu groups, 0 failures\n", sizeof groups / sizeof *groups);
    return 0;
}
