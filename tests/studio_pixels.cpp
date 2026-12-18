#include "studio_fixture.h"
#include "platform/graphics.h"
#include <wincodec.h>
#include <unordered_map>

namespace px::test {
namespace {
using namespace ui;
struct Screen {
    static constexpr unsigned width = 2560, height = 1600;
    ComPtr<IWICImagingFactory> wic;
    ComPtr<IWICBitmap> bitmap;
    ComPtr<ID2D1Factory> factory;
    ComPtr<ID2D1RenderTarget> target;
    DirectWriteMeasurer fonts;
    Painter painter{fonts};

    Screen() {
        CHECK(SUCCEEDED(
            CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))));
        CHECK(SUCCEEDED(
            wic->CreateBitmap(width, height, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bitmap)));
        CHECK(SUCCEEDED(bitmap->SetResolution(192, 192)));
        CHECK(SUCCEEDED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf())));
        auto props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_SOFTWARE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 192, 192);
        CHECK(SUCCEEDED(factory->CreateWicBitmapRenderTarget(bitmap.Get(), props, &target)));
        CHECK(SUCCEEDED(painter.attach(target.Get(), true)));
    }
    void paint(Studio& view, Workspace& w) {
        target->BeginDraw();
        target->Clear(D2D1::ColorF(0xff00ff));
        view.paint(painter, w);
        CHECK(SUCCEEDED(target->EndDraw()) && painter.error().empty());
    }
    Vector<Color> pixels(R r) {
        WICRect rect{int(2 * r.x), int(2 * r.y), int(2 * r.w), int(2 * r.h)};
        Vector<Color> data(rect.Width * rect.Height);
        CHECK(SUCCEEDED(bitmap->CopyPixels(&rect, rect.Width * 4, UINT(data.size() * 4),
                                           reinterpret_cast<BYTE*>(data.data()))));
        return data;
    }
    void crop(const fs::path& path, R r) {
        WICRect rect{int(2 * r.x), int(2 * r.y), int(2 * r.w), int(2 * r.h)};
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapEncoder> encoder;
        ComPtr<IWICBitmapFrameEncode> frame;
        CHECK(SUCCEEDED(wic->CreateStream(&stream)));
        CHECK(SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)));
        CHECK(SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)));
        CHECK(SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)));
        CHECK(SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)));
        CHECK(SUCCEEDED(frame->Initialize(nullptr)));
        CHECK(SUCCEEDED(frame->SetSize(rect.Width, rect.Height)));
        CHECK(SUCCEEDED(frame->SetResolution(192, 192)));
        WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
        CHECK(SUCCEEDED(frame->SetPixelFormat(&format)));
        CHECK(SUCCEEDED(frame->WriteSource(bitmap.Get(), &rect)));
        CHECK(SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit()));
    }
};

bool nearInk(Color pixel, Color ink) {
    for (int shift : {0, 8, 16})
        if (std::abs(int(pixel >> shift & 255) - int(ink >> shift & 255)) > 24) return false;
    return true;
}

// At 192 DPI the central 16 DIP square contains a 24 px frame and a
// vertical divider. Sample the straight spans clear of the rounded corners.
bool paneVisible(std::span<const Color> pixels, Color ink, bool right) {
    CHECK(pixels.size() == 32 * 32);
    for (int i = 10; i < 22; ++i) {
        for (int edge : {4, 28})
            if (!nearInk(pixels[i * 32 + edge], ink) || !nearInk(pixels[edge * 32 + i], ink)) return false;
        if (!nearInk(pixels[i * 32 + (right ? 20 : 12)], ink)) return false;
    }
    return true;
}

void visiblyDifferent(Str label, const Vector<Color>& a, const Vector<Color>& b) {
    CHECK(a.size() == b.size());
    size_t changed = 0;
    for (size_t i = 0; i < a.size(); ++i)
        if (!nearInk(a[i], b[i])) ++changed;
    if (changed < 10) std::fprintf(stderr, "%s: only %zu distinct pixels\n", Text(label).c_str(), changed);
    CHECK(changed >= 10);
}

// Inspect the glyph rectangle itself. A border, focus ring or adjacent caption cannot
// stand in for foreground ink. Sample the dominant rendered fill, including hover tint.
struct Audit {
    Screen screen;
    Studio view;
    Workspace w;
    Studio::Impl& scene;
    fs::path dir;
    Text theme;
    bool seen[size_t(Act::bound) + 1]{};
    int states = 0, labels = 0, comparisons = 0;
    double minimum = 100;

    Audit(bool dark, const fs::path& previews)
        : scene(StudioTestAccess::layout(view, w)), dir(previews), theme(dark ? "dark-" : "light-") {
        view.dark = dark;
        view.resize(1280, 800);
    }
    void proof(Text name, R r) {
        if (!dir.empty()) screen.crop(dir / (theme + name + ".png"), r);
    }
    void ink(R r, Color color, Str name, bool text = true) {
        auto pixels = screen.pixels(r);
        size_t count = 0;
        Color fill = 0;
        std::unordered_map<Color, unsigned> frequency;
        unsigned most = 0;
        for (auto c : pixels) {
            if (auto n = ++frequency[c]; n > most) {
                fill = c;
                most = n;
            }
            count += nearInk(c, color);
        }
        const auto ratio = contrast(color, fill);
        if (count < 2 || ratio < 4.5) {
            std::fprintf(stderr, "%s%s at %.1f,%.1f %.1fx%.1f ink %06x on %06x: %zu pixels, %.3f:1\n",
                         this->theme.c_str(), Text(name).c_str(), r.x, r.y, r.w, r.h, color, fill & 0xffffff,
                         count, ratio);
            CHECK(count >= 2 && ratio >= 4.5);
        }
        if (text) {
            ++labels;
            minimum = std::min(minimum, ratio);
        }
    }
    void inspect(R r, Act act = Act::none) {
        int words = 0, icons = 0;
        for (const auto& i : scene.items | std::views::reverse) {
            const auto a = i.r;
            // An opaque popup or floating inspector supersedes earlier content.
            if (i.mark == Mark::fill && !(i.color >> 24) && a.contains(r.x + r.w / 2, r.y + r.h / 2) &&
                a.w >= r.w && a.h >= r.h)
                break;
            if (!r.contains(a.x + a.w / 2, a.y + a.h / 2)) continue;
            if (i.mark == Mark::text || i.mark == Mark::boundText || i.mark == Mark::fitText) {
                ink(a, i.color, i.text.empty() ? "bound" : Str(i.text));
                ++words;
            } else if (i.mark == Mark::pane) {
                const R glyph = insetRect(a, {6, 6, 6, 6});
                ink(glyph, i.color, "pane", false);
                CHECK(paneVisible(screen.pixels(glyph), i.color, act == Act::toggleInspector));
                ++icons;
            } else if (i.mark == Mark::theme || i.mark == Mark::search || i.mark == Mark::zoom ||
                       i.mark == Mark::close || i.mark == Mark::leftChevron || i.mark == Mark::rightChevron ||
                       i.mark == Mark::downChevron || i.mark == Mark::folder || i.mark == Mark::document) {
                ink(a, i.mark == Mark::theme ? scene.colors[primary] : i.color, "icon", false);
                ++icons;
            }
        }
        if (act == Act::check) {
            // Unchecked boxes have only an outline, checked boxes a tick.
            const auto checked = std::ranges::any_of(scene.items, [&](const Item& i) {
                return i.mark == Mark::line && i.color == scene.colors[checkInk] && r.contains(i.r.x, i.r.y);
            });
            const auto pixels = screen.pixels(insetRect(r, {3, 3, 3, 3}));
            CHECK(std::ranges::count_if(pixels, [&](Color c) {
                      return (c & 0xffffff) == scene.colors[checked ? checkInk : muted];
                  }) >= 3);
            return;
        }
        const bool iconOnly = act == Act::toggleRail || act == Act::toggleInspector || act == Act::theme ||
                              act == Act::clearSearch || act == Act::removeRecent || act == Act::remove ||
                              act == Act::removeLayer || act == Act::fold || act == Act::zoom ||
                              act == Act::gateNext || act == Act::gatePrevious ||
                              (act == Act::choice && r.w == 28) || (act == Act::open && r.w < 40);
        if (!(iconOnly ? icons : words))
            std::fprintf(stderr, "Missing control %d at %.1f,%.1f\n", int(act), r.x, r.y);
        CHECK(iconOnly ? icons : words);
        if (act == Act::compare) {
            const auto color = scene.colors[scene.compareEnabled ? shade : muted];
            ink({r.x + 4, r.y + 5, 16, 16}, color, "Compare graph", false);
            // Each of the two polylines has three independent legs.
            for (float dy : {0.f, 3.f})
                for (auto [x, y] : {std::pair{8.f, 12.5f}, {12.f, 11.5f}, {16.f, 10.5f}})
                    CHECK(std::ranges::any_of(screen.pixels({r.x + x - 1, r.y + y + dy - 1, 2, 2}),
                                              [&](Color c) { return nearInk(c, color); }));
        }
        if (act == Act::source) {
            CHECK(words == 2);
            if (!scene.keyboardFocus) {
                const auto edgePixels = screen.pixels({r.x + 8, r.y, r.w - 16, .5f});
                int gaps = 0;
                for (size_t i = 1; i < edgePixels.size(); ++i) gaps += edgePixels[i] != edgePixels[i - 1];
                CHECK(gaps > 12);
            }
        }
    }
    void rest() {
        scene.press.reset();
        scene.keyboardFocus.reset();
        view.hover(-1, -1);
        view.invalidate();
        screen.paint(view, w);
    }
    void exercise(Target t, Text name = {}) {
        const auto r = t.r;
        seen[size_t(t.act)] = true;
        const auto check = [&](Str state) {
            ++states;
            inspect(r, t.act);
            if (!name.empty()) {
                R crop = t.act == Act::source ? R{r.x - 98, r.y - 40, 268, scene.stackOpen ? 220.f : 110.f}
                                              : insetRect(r, {-4, -4, -4, -4});
                proof(name + "-" + Text(state), crop);
            }
        };
        rest();
        if (t.act != Act::remove && t.act != Act::removeRecent) check("rest");
        view.hover(r.x + r.w / 2, r.y + r.h / 2);
        screen.paint(view, w);
        check("hover");
        // Many actions execute on down. Inject the held state before dispatch to
        // test feedback without closing menus, editing data or removing a device.
        scene.press.emplace(t.act, t.index);
        view.invalidate();
        screen.paint(view, w);
        check("pressed");
        scene.press.reset();
        if (scene.navigable(t)) {
            view.hover(-1, -1);
            scene.focusTarget = t;
            scene.keyboardFocus = 0;
            view.invalidate();
            screen.paint(view, w);
            CHECK(scene.keyboardFocus);
            check("focus");
            if (t.act == Act::toggleInspector) {
                const R glyph = insetRect(r, {6, 6, 6, 6});
                const auto fill = screen.pixels(glyph).front() & 0xffffff;
                screen.target->BeginDraw();
                screen.painter.fill(glyph.x, glyph.y, glyph.w, glyph.h, fill);
                CHECK(SUCCEEDED(screen.target->EndDraw()));
                const auto ring = scene.colors[accent];
                CHECK(std::ranges::count_if(screen.pixels(r), [&](Color c) { return nearInk(c, ring); }) > 100);
                CHECK(!paneVisible(screen.pixels(glyph), scene.colors[shade], true));
            }
            scene.keyboardFocus.reset();
        }
    }
    void controls(std::initializer_list<Act> only = {}) {
        rest();
        auto targets = scene.targets;
        for (auto t : targets) {
            if (only.size() && std::ranges::find(only, t.act) == only.end()) continue;
            if (!scene.accepts(t.act, t.r.x, t.r.y)) continue;
            Text name;
            if (t.act == Act::source) name = scene.stackOpen ? "dielectric-expanded" : "dielectric";
            if (t.act == Act::choice && t.index == size_t(StudioAction::clear)) name = "clear-lot";
            if (t.act == Act::device && t.index == 2) name = "device";
            if (t.act == Act::openRecent && t.index == 0) name = "recent";
            if (t.act == Act::toggleInspector) name = "inspector-toggle";
            exercise(t, name);
        }
        rest();
    }
    void run(const Workspace& fixture);
    void chromeAndPlots();
    void parity(Str name);
    void pickerEnds();
    void segments(const Workspace& fixture);
};

void Audit::parity(Str name) {
    const R frame{0, 0, scene.width, scene.height};
    const auto cached = screen.pixels(frame);
    // A lookup of Studio's exact settled key must hit. A bypass or fallback
    // would have to draw the background here, even on a cache-capable target.
    screen.target->BeginDraw();
    CHECK(screen.painter.backdrop(&scene, 2 * scene.revision, [](Painter&, void*) { CHECK(false); }));
    CHECK(SUCCEEDED(screen.target->EndDraw()));
    Painter direct(screen.fonts);
    CHECK(SUCCEEDED(direct.attach(screen.target.Get())));
    screen.target->BeginDraw();
    screen.target->Clear(D2D1::ColorF(0x00ff00));
    view.paint(direct, w);
    CHECK(SUCCEEDED(screen.target->EndDraw()) && direct.error().empty());
    const auto reference = screen.pixels(frame);
    if (cached != reference) {
        const auto at = std::ranges::mismatch(cached, reference).in1 - cached.begin();
        std::fprintf(stderr, "%s%s cached vs direct at pixel %zu: %08x vs %08x\n", theme.c_str(),
                     Text(name).c_str(), size_t(at), cached[at], reference[at]);
        CHECK(false);
    }
    ++comparisons;
}

void Audit::pickerEnds() {
    CHECK(scene.branches.size() > 2);
    for (bool right : {false, true}) {
        scene.selectGate(right ? scene.branches.size() - 1 : 0);
        rest();
        const auto p = scene.picker;
        const auto act = right ? Act::gateNext : Act::gatePrevious;
        const auto mark = right ? Mark::rightChevron : Mark::leftChevron;
        const R part{right ? p.x + p.w - 28 : p.x, p.y, 28, 28};
        const auto glyph = insetRect(part, {7, 7, 7, 7});
        auto arrow = [&](bool enabled) {
            CHECK((std::ranges::find(scene.targets, act, &Target::act) != scene.targets.end()) == enabled);
            const auto color = scene.colors[enabled ? primary : muted];
            CHECK(std::ranges::any_of(scene.items, [&](const Item& i) {
                return i.mark == mark && i.r.x == part.x && i.r.y == part.y && i.color == color;
            }));
            ink(glyph, color, "picker end", false);
            return screen.pixels(glyph);
        };
        const auto disabled = arrow(false);
        proof((view.tlm ? "tlm-" : "output-") + Text(right ? "last" : "first"), insetRect(p, {-4, -4, -4, -4}));
        scene.selectGate(1);
        rest();
        visiblyDifferent(right ? "next gate" : "previous gate", disabled, arrow(true));
    }
}

void Audit::segments(const Workspace& fixture) {
    for (bool compact : {false, true}) {
        w = fixture;
        view.resetWorkspace(w);
        view.resize(compact ? 1024.f : 1280.f, 800);
        rest();
        struct Tab {
            Str label;
            Act action;
            size_t index;
            R slot;
            Vector<Color> idle;
        };
        Vector<Tab> tabs{{compact ? "Bwd" : "Backward", Act::branch, 1, {}, {}},
                         {"Dual", Act::branch, 2, {}, {}},
                         {"Output", Act::ivView, 1, {}, {}}};
        if (!compact) tabs.push_back({"Lin", Act::regime, 1, {}, {}});
        auto sample = [&](const Tab& t) {
            const auto i = std::ranges::find_if(scene.items, [&](const Item& item) {
                return item.mark == Mark::text && item.text == t.label &&
                       t.slot.contains(item.r.x + item.r.w / 2, item.r.y + item.r.h / 2);
            });
            CHECK(i != scene.items.end());
            ink(i->r, i->color, t.label);
            return screen.pixels(i->r);
        };
        const Text suffix = compact ? "compact-directions" : "directions";
        const R crop{compact ? 230.f : 350.f, 0, 500, 44};
        proof("enabled-" + suffix, crop);
        for (auto& t : tabs) {
            t.slot = target(view, w, t.action, t.index);
            t.idle = sample(t);
            view.hover(t.slot.x + 5, t.slot.y + 5);
            screen.paint(view, w);
            visiblyDifferent(t.label, t.idle, sample(t));
            rest();
        }
        view.readOnly = true;
        std::erase_if(w.results, [](const Result& row) { return row.family == "Output"; });
        std::erase_if(w.results[0].analysis.curves, [](const Curve& c) { return c.branch != "Forward"; });
        rest();
        CHECK(scene.branches.size() == 1);
        for (const auto& t : tabs) {
            CHECK(!scene.targetAt(t.slot.x + 5, t.slot.y + 5));
            visiblyDifferent(t.label, t.idle, sample(t));
        }
        proof("disabled-" + suffix, crop);
        view.readOnly = false;
    }
    view.resize(1280, 800);
}

void Audit::chromeAndPlots() {
    for (auto button :
         {CaptionButton::none, CaptionButton::minimize, CaptionButton::maximize, CaptionButton::close}) {
        view.captionHover = button;
        view.maximized = button == CaptionButton::maximize;
        screen.paint(view, w);
        for (int k = 0; k < 3; ++k) {
            const bool close = k == 2 && button == CaptionButton::close;
            ink({1142.f + k * 46, 0, 46, 44}, scene.colors[close ? white : primary], "caption", false);
        }
    }
    view.captionHover = CaptionButton::none;
    const auto grip = view.layout.split;
    const float x = grip.x + grip.w / 2;
    for (int phase = 0; phase < 3; ++phase) {
        if (phase == 1) view.hover(x, grip.y + 5);
        if (phase == 2) view.down(w, x, grip.y + 5);
        screen.paint(view, w);
        CHECK(scene.splitting == (phase == 2));
        ink({x - 22, grip.y, 44, grip.h}, scene.colors[scene.splitting ? accent : muted], "splitter", false);
        if (!phase) proof("splitter", {x - 80, grip.y - 16, 160, 44});
    }
    view.cancelPress();
    rest();
    for (auto metric : {"VT", "SS"})
        for (bool high : {false, true}) {
            const auto handle = view.handle(metric, high);
            CHECK(handle.h > 0);
            const float cx = handle.x + 6, cy = handle.y + handle.h / 2;
            for (int phase = 0; phase < 3; ++phase) {
                if (phase == 1) view.hover(cx, handle.y + 8);
                if (phase == 2) view.down(w, cx, handle.y + 8);
                screen.paint(view, w);
                CHECK((scene.dragging >= 0) == (phase == 2));
                const auto pixels = screen.pixels({cx - 5, cy - 14, 10, 28});
                CHECK(std::ranges::count_if(
                          pixels, [&](Color c) { return nearInk(c, scene.colors[phase ? shade : accent]); }) > 20);
            }
            view.cancelPress();
            rest();
        }
    const auto frame = scene.bands.front().frame;
    view.hover(frame.x + frame.w / 2, frame.y + frame.h / 2);
    screen.paint(view, w);
    const auto count = scene.items.size();
    scene.readout(w.results[view.selected]);
    CHECK(scene.items.size() > count);
    for (const auto& i : std::span(scene.items).subspan(count))
        if (i.mark == Mark::text) ink(i.r, i.color, i.text);
    scene.items.resize(count);
    rest();
}

void Audit::run(const Workspace& fixture) {
    using enum Act;
    view.recentSessions = {"E:/Measurements/Lot.paramex", "D:/Contact/Device.paramex"};
    controls();
    w = fixture;
    view.resetWorkspace(w);
    auto& curves = w.results.front().analysis.curves;
    const auto first = curves;
    for (auto c : first) {
        c.branch += " 2";
        curves.push_back(std::move(c));
    }
    for (auto& m : w.results.front().analysis.metrics)
        if (m.key == "VT") m.manual = true;
    controls();
    const auto r = target(view, w, source);
    CHECK(!scene.inspectorMax);
    parity("Transfer");
    const auto revision = scene.revision;
    const auto idle = screen.pixels(r);
    // Put a static mark beside the button, clear of its live opaque fill.
    // Only reusing the backdrop and replaying Layer::live keeps it invisible.
    scene.add(Mark::fill, {r.x - 10, r.y, 8, r.h}, 0xff00ff);
    CHECK(view.hover(r.x + 12, r.y + 12));
    screen.paint(view, w);
    CHECK(scene.revision == revision && scene.items.back().color == 0xff00ff);
    scene.items.pop_back();
    CHECK(screen.pixels(r) != idle);
    parity("disclosure hover");
    rest();
    inspect({view.layout.stage.x, 44, view.layout.stage.w, 34});
    inspect({view.layout.drawer.x, 768, view.layout.drawer.w, 32});
    chromeAndPlots();
    const auto zoomButton = target(view, w, zoom);
    press(view, w, zoom);
    controls({zoom, bound});
    press(view, w, zoom);
    CHECK(target(view, w, zoom).x == zoomButton.x);
    auto rowRect = target(view, w, device, 2);
    view.hover(rowRect.x + 40, rowRect.y + 15);
    scene.build(w);
    auto removeTarget = std::ranges::find(scene.targets, remove, &Target::act);
    CHECK(removeTarget != scene.targets.end());
    exercise(*removeTarget, "remove");
    rest();
    view.key(w, 'F', true);
    CHECK(view.type("A0"));
    controls({search, clearSearch});
    press(view, w, clearSearch);
    view.key(w, 27, false);
    for (auto menu : {open, save, exports}) {
        press(view, w, menu);
        controls({choice});
        view.dismissMenu();
    }
    press(view, w, compare);
    controls({compare, legend, check});
    proof("compare", {0, 180, 244, 400});
    press(view, w, compare);
    view.animationsEnabled = true;
    view.down(w, r.x + 12, r.y + 12);
    for (double time : {0., 16., 40., 80., 160., 180.}) {
        view.advanceAnimations(time);
        screen.paint(view, w);
        CHECK(scene.stackOpen && view.hasPress());
        inspect(r, source);
    }
    proof("dielectric-down", {1012, r.y - 40, 268, 170});
    view.up(w, r.x + 12, r.y + 12);
    view.animationsEnabled = false;
    rest();
    inspect(r, source);
    w.device(0)->geometry.layers = {{3.9, 100, "SiO2"}, {20, 20, "HfO2"}};
    w.recompute();
    controls({source, edit, addLayer, removeLayer});
    parity("expanded Inspector");
    view.readOnly = true;
    rest();
    inspect(r, source);
    inspect({1012, 44, 268, 400});
    proof("read-only", {1012, 44, 268, 400});
    press(view, w, source);
    rest();
    inspect(r, source);
    press(view, w, source);
    view.readOnly = false;
    w.device(0)->geometry.layers.resize(4);
    w.recompute();
    view.resize(1280, 482);
    rest();
    CHECK(scene.inspectorMax > 0);
    scene.scrollInspector(36);
    rest();
    inspect(target(view, w, source), source);
    parity("scrolled Inspector");
    proof("scrolled", {1012, 44, 268, 390});
    view.resize(1280, 800);
    press(view, w, source);
    view.resize(1024, 680);
    press(view, w, toggleInspector);
    rest();
    parity("compact Inspector");
    inspect(target(view, w, source), source);
    proof("compact-inspector", {756, 44, 268, 290});
    view.resize(1280, 800);
    view.key(w, 'X', false);
    controls({exclude});
    CHECK(!scene.compareEnabled);
    const auto label = std::ranges::find(scene.items, "Compare", &Item::text);
    CHECK(label != scene.items.end());
    inspect({label->r.x - 23, 8, 80, 28}, compare);
    proof("disabled-compare", {label->r.x - 26, 4, 88, 36});
    view.key(w, 'X', false);
    press(view, w, toggleTable);
    controls({toggleTable, copy});
    press(view, w, toggleTable);
    press(view, w, toggleRail);
    controls({toggleRail, open});
    press(view, w, toggleRail);
    press(view, w, member, 1);
    rest();
    parity("Output");
    inspect(scene.picker);
    proof("picker", {scene.picker.x - 4, 4, scene.picker.w + 8, 36});
    pickerEnds();
    controls({gate, gatePrevious, gateNext, gateStep, bound});
    press(view, w, gate);
    controls({choice});
    view.dismissMenu();
    view.key(w, '2', false);
    for (auto& m : w.results[view.selected].analysis.metrics) m.manual = true;
    controls({sweep, gate, gateNext, group, fold, member, row, edit, resetLengths});
    parity("TLM");
    pickerEnds();
    CHECK(scene.railNotice.box.h);
    inspect(scene.railNotice.box);
    proof("tlm-warning", scene.railNotice.box);
    press(view, w, gate);
    controls({choice});
    view.dismissMenu();
    press(view, w, guide);
    controls({guideTab, checkUpdate});
    for (bool over : {false, true}) {
        const auto close = scene.guideClose();
        if (over) view.hover(close.x + 10, close.y + 10);
        screen.paint(view, w);
        inspect(close, remove);
    }
    view.updateVersion = "3.0.0";
    controls({restartUpdate});
    view.updateVersion.clear();
    view.updateState = UpdateView::checking;
    rest();
    inspect({1088, 761, 164, 30});
    proof("guide-update", {1076, 752, 204, 48});
    view.cancel();
    segments(fixture);
    view.savePrompt = true;
    controls({confirm});
    for (size_t j = 1; j < std::size(seen); ++j) {
        if (!seen[j]) std::fprintf(stderr, "Uncovered action %zu\n", j);
        CHECK(seen[j]);
    }
    std::printf("PASS %s192 DPI, %d states, %d labels, minimum %.3f:1\n", this->theme.c_str(), states, labels,
                minimum);
    std::printf("PASS %s%d cached/direct frames, 0 differing pixels\n", this->theme.c_str(), comparisons);
}
} // namespace

void checkPixels(const Workspace& fixture, const fs::path& previews) {
    const auto hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    CHECK(SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE);
    for (bool dark : {false, true}) Audit(dark, previews).run(fixture);
    if (SUCCEEDED(hr)) CoUninitialize();
}
} // namespace px::test
