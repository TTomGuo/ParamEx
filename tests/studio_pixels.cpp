#include "studio_fixture.h"
#include "platform/graphics.h"
#include <wincodec.h>
#include <unordered_map>

namespace px::test {
namespace {
using namespace ui;
struct Screen {
    const unsigned dpi;
    const float scale;
    ComPtr<IWICImagingFactory> wic;
    ComPtr<IWICBitmap> bitmap;
    ComPtr<ID2D1Factory> factory;
    ComPtr<ID2D1RenderTarget> target;
    DirectWriteMeasurer fonts;
    Painter painter{fonts};

    explicit Screen(unsigned resolution) : dpi(resolution), scale(dpi / 96.f) {
        const auto width = UINT(1280 * scale), height = UINT(800 * scale);
        CHECK(SUCCEEDED(
            CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))));
        CHECK(SUCCEEDED(
            wic->CreateBitmap(width, height, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bitmap)));
        CHECK(SUCCEEDED(bitmap->SetResolution(dpi, dpi)));
        CHECK(SUCCEEDED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf())));
        auto props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_SOFTWARE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), float(dpi), float(dpi));
        CHECK(SUCCEEDED(factory->CreateWicBitmapRenderTarget(bitmap.Get(), props, &target)));
        CHECK(SUCCEEDED(painter.attach(target.Get(), true)));
    }
    void draw(Studio& view, Workspace& w, Painter& brush, Color clear) {
        target->BeginDraw();
        target->Clear(D2D1::ColorF(clear));
        view.paint(brush, w);
        CHECK(SUCCEEDED(target->EndDraw()) && brush.error().empty());
    }
    void paint(Studio& view, Workspace& w) { draw(view, w, painter, 0xff00ff); }
    void direct(Studio& view, Workspace& w) {
        Painter brush(fonts);
        CHECK(SUCCEEDED(brush.attach(target.Get())));
        draw(view, w, brush, 0x00ff00);
    }
    WICRect bounds(R r) const {
        return {int(scale * r.x), int(scale * r.y), std::max(1, int(scale * r.w)), std::max(1, int(scale * r.h))};
    }
    Vector<Color> pixels(R r) {
        auto rect = bounds(r);
        Vector<Color> data(rect.Width * rect.Height);
        CHECK(SUCCEEDED(bitmap->CopyPixels(&rect, rect.Width * 4, UINT(data.size() * 4),
                                           reinterpret_cast<BYTE*>(data.data()))));
        return data;
    }
    void crop(const fs::path& path, R r) {
        auto rect = bounds(r);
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
        CHECK(SUCCEEDED(frame->SetResolution(dpi, dpi)));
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

// Probe every straight edge and the divider independently of the surrounding focus ring.
bool paneVisible(std::span<const Color> pixels, Color ink, bool right) {
    const int width = pixels.size() == 16 * 16 ? 16 : 32;
    CHECK(size_t(width * width) == pixels.size());
    const int lo = width / 8, hi = width == 16 ? 13 : 28;
    const int divider = right ? (width == 16 ? 9 : 20) : 3 * lo;
    for (int i = 5 * width / 16; i < 11 * width / 16; ++i) {
        for (int edge : {lo, hi})
            if (!nearInk(pixels[i * width + edge], ink) || !nearInk(pixels[edge * width + i], ink)) return false;
        if (!nearInk(pixels[i * width + divider], ink)) return false;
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
    struct Coverage {
        bool rest = false, hover = false, held = false, focus = false;
    } seen[size_t(Act::count)];
    int readings = 0, mutations = 0;
    int states = 0, labels = 0, comparisons = 0;
    double minimum = 100;

    Audit(bool dark, unsigned dpi, const fs::path& previews)
        : screen(dpi), scene(StudioTestAccess::layout(view, w)), dir(previews), theme(dark ? "dark-" : "light-") {
        view.dark = dark;
        view.resize(1280, 800);
    }
    void proof(Text name, R r) {
        if (dir.empty()) return;
        if (screen.dpi != 192) name = std::to_string(screen.dpi) + "-" + name;
        screen.crop(dir / (theme + name + ".png"), r);
    }
    Color ink(R r, Color color, Str name, bool text = true) {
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
        // At 96 DPI a small digit or dash can consist entirely of antialiased pixels.
        // Require two high-contrast samples in the glyph's ink-to-fill blend.
        if (count < 2 && screen.dpi != 192 && text) {
            const auto blended = [&](Color c) {
                if (contrast(c, fill) < 4.5) return false;
                for (int shift : {0, 8, 16}) {
                    const int dst = int(fill >> shift & 255), src = int(color >> shift & 255);
                    const int sample = int(c >> shift & 255);
                    if (std::abs(sample - src) > std::abs(dst - src) * .4 + 2) return false;
                }
                return true;
            };
            count = std::ranges::count_if(pixels, blended);
        }
        const bool visible = count >= 2;
        if (!visible || ratio < 4.5) {
            proof("failure", r);
            std::fprintf(stderr, "%s%s at %.1f,%.1f %.1fx%.1f ink %06x on %06x: %zu pixels, %.3f:1\n",
                         this->theme.c_str(), Text(name).c_str(), r.x, r.y, r.w, r.h, color, fill & 0xffffff,
                         count, ratio);
            CHECK(visible && ratio >= 4.5);
        }
        if (text) {
            ++labels;
            minimum = std::min(minimum, ratio);
        }
        return fill;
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
            const auto backdrop = ink({r.x + 4, r.y + 5, 16, 16}, color, "Compare graph", false);
            // Each of the two polylines has three independent legs.
            for (float dy : {0.f, 3.f})
                for (auto [x, y] : {std::pair{8.f, 12.5f}, {12.f, 11.5f}, {16.f, 10.5f}})
                    CHECK(std::ranges::any_of(screen.pixels({r.x + x - 1, r.y + y + dy - 1, 2, 2}), [&](Color c) {
                        return nearInk(c, color) && (!scene.compareEnabled || contrast(c, backdrop) >= 4.5);
                    }));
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
        auto& covered = seen[size_t(t.act)];
        const auto check = [&](Str state, bool& visited) {
            ++states;
            inspect(r, t.act);
            visited = true;
            if (!name.empty()) {
                R crop = t.act == Act::source ? R{r.x - 98, r.y - 40, 268, scene.stackOpen ? 220.f : 110.f}
                                              : insetRect(r, {-4, -4, -4, -4});
                proof(name + "-" + Text(state), crop);
            }
        };
        rest();
        if (t.act != Act::remove && t.act != Act::removeRecent) check("rest", covered.rest);
        view.hover(r.x + r.w / 2, r.y + r.h / 2);
        screen.paint(view, w);
        check("hover", covered.hover);
        // Many actions execute on down. Inject the held state before dispatch to
        // test feedback without closing menus, editing data or removing a device.
        scene.press.emplace(t.act, t.index);
        view.invalidate();
        screen.paint(view, w);
        check("pressed", covered.held);
        scene.press.reset();
        if (scene.navigable(t)) {
            view.hover(-1, -1);
            scene.focusTarget = t;
            scene.keyboardFocus = 0;
            view.invalidate();
            screen.paint(view, w);
            CHECK(scene.keyboardFocus);
            check("focus", covered.focus);
            if (t.act == Act::toggleInspector) {
                const auto ring = scene.colors[accent];
                auto visible = [&] {
                    for (auto side : {R{r.x + 8, r.y, 12, 2}, R{r.x + 8, r.y + 26, 12, 2}, R{r.x, r.y + 8, 2, 12},
                                      R{r.x + 26, r.y + 8, 2, 12}}) {
                        auto pixels = screen.pixels(side);
                        if (size_t(std::ranges::count_if(pixels, [&](Color c) { return nearInk(c, ring); })) <
                            pixels.size() * 3 / 4)
                            return false;
                    }
                    return true;
                };
                CHECK(visible());
                CHECK(scene.items.back().mark == Mark::highlight && scene.items.back().color == ring);
                auto highlight = scene.items.back();
                scene.items.pop_back();
                screen.paint(view, w);
                CHECK(!visible());
                highlight.color = fade(ring, .2f);
                scene.items.push_back(highlight);
                screen.paint(view, w);
                CHECK(!visible());
                scene.items.back().color = ring;
                screen.paint(view, w);
                CHECK(visible());
                const R glyph = insetRect(r, {6, 6, 6, 6});
                const auto fill = screen.pixels(glyph).front() & 0xffffff;
                screen.target->BeginDraw();
                screen.painter.fill(glyph.x, glyph.y, glyph.w, glyph.h, fill);
                CHECK(SUCCEEDED(screen.target->EndDraw()));
                CHECK(visible());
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
            if (t.act == Act::compare) name = "compare-button";
            exercise(t, name);
        }
        rest();
    }
    void run(const Workspace& fixture);
    void chromeAndPlots();
    void parity(Str name);
    void pickerEnds();
    void fixtureReadings(const Workspace& fixture);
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
    screen.direct(view, w);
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

void Audit::fixtureReadings(const Workspace& fixture) {
    // These are the visible quantities in reading order, independent of the scene's marks.
    struct Field {
        Str key, label, unit;
        double scale = 1;
    };
    constexpr Field outputFields[]{{"gds", "g_{ds}", "µS", 1e6},
                                   {"ro", "r_{o}", "MΩ", 1e-6},
                                   {"VA", "V_{A}", "V"},
                                   {"g_ohmic", "g_{ohmic}", "µS", 1e6},
                                   {"Ron", "R_{on}", "kΩ", 1e-3}};
    constexpr Field tlmFields[]{{"RcW", "R_{c}·W", "Ω·cm"},
                                {"2Rc", "2R_{c}", "Ω"},
                                {"Rsh", "R_{sh}", "Ω/sq"},
                                {"LT", "L_{T}", "µm"},
                                {"mu0", "µ_{0}", "cm²/V·s"}};
    constexpr Field drawerOnly[]{{"Von", "V_{on}", "V"}, {"lambda", "λ", "V⁻¹"}, {"Rc", "R_{c}", "Ω"}};
    w = fixture;
    auto check = [&](size_t row, Str branch, size_t series, size_t mode = 0) {
        const bool linear = mode == 1;
        const auto& result = w.results.at(row);
        const bool tr = result.family == "Transfer", out = result.family == "Output";
        const Field transferFields[]{{"VT", "V_{TH}", "V"},
                                     linear ? Field{"mu_lin", "µ_{lin}", "cm²/V·s"}
                                            : Field{"mu_sat", "µ_{sat}", "cm²/V·s"},
                                     linear ? Field{"r_lin", "r_{lin}", "%"} : Field{"r_sat", "r_{sat}", "%"},
                                     {"SS", "SS", "mV/dec"},
                                     {"Ion/Ioff", "I_{on}/I_{off}", ""},
                                     {"DeltaVT", "ΔV_{TH}", "V"}};
        using Fields = std::span<const Field>;
        const Fields fields = tr ? Fields(transferFields) : out ? Fields(outputFields) : Fields(tlmFields);
        struct Expected {
            Str key;
            Text text;
        };
        Vector<Expected> strip, cells, headings;
        auto reading = [&](Str key, double factor = 1) {
            const auto& metrics = result.analysis.metrics;
            const auto match = std::ranges::find_if(metrics, [&](const Metric& m) {
                return m.key == key && m.branch == (key == "DeltaVT" ? "Pair" : branch);
            });
            CHECK(match != metrics.end());
            return match->value * factor;
        };
        for (auto f : fields) {
            double value = reading(f.key, f.scale);
            strip.push_back({{}, Text(f.label)});
            strip.push_back({f.key, fmt(value, 3, true)});
            if (std::isfinite(value) && !f.unit.empty()) strip.push_back({{}, Text(f.unit)});
        }
        const Str transferCells[]{
            linear ? "mu_lin" : "mu_sat", linear ? "r_lin" : "r_sat", "VT", "Von", "SS", "Ion/Ioff", "DeltaVT"};
        constexpr Str outputCells[]{"Ron", "g_ohmic", "ro", "gds", "VA", "lambda"};
        constexpr Str tlmCells[]{"RcW", "Rsh", "LT", "mu0", "Rc", "2Rc"};
        using Keys = std::span<const Str>;
        for (Str key : tr ? Keys(transferCells) : out ? Keys(outputCells) : Keys(tlmCells)) {
            const auto field = std::ranges::find(fields, key, &Field::key);
            const auto extra = std::ranges::find(drawerOnly, key, &Field::key);
            CHECK(field != fields.end() || extra != std::end(drawerOnly));
            const Field& column = field == fields.end() ? *extra : *field;
            cells.push_back({key, fmt(reading(key, column.scale), 3, true)});
            Text title(column.label);
            if (!column.unit.empty()) title.append(" (").append(column.unit).append(")");
            headings.push_back({column.label, std::move(title)});
        }
        // The fixture supplies exact programmed setpoints. Keep their digits
        // and check the displayed sign independently of the layout formatter.
        auto voltage = [](Str raw, Str prefix) {
            CHECK(raw.starts_with(prefix) && raw.ends_with(" V"));
            raw.remove_prefix(prefix.size());
            return raw.starts_with('-') ? "−" + Text(raw.substr(1)) : Text(raw);
        };
        const auto drain = out ? Text{} : "V_{DS} = " + voltage(result.conditionFor(branch), "VDS=");
        const auto gateLabel = tr ? Text{} : "V_{GS} = " + voltage(branch, "VGS=");
        view.resetWorkspace(w);
        if (tr && series) press(view, w, Act::branch, series);
        if (out) press(view, w, Act::member, row);
        if (!tr && !out) view.key(w, '2', false);
        if (!tr) {
            scene.build(w);
            scene.selectGate(series);
        }
        rest();
        CHECK(view.selected == row);
        const auto stage = view.layout.stage;
        const R stripBox{stage.x, stage.y, stage.w, 34};
        const auto rowBox = target(view, w, Act::row, row, tr ? 0 : series);
        auto inside = [](R box, R item) {
            return item.x >= box.x - .01f && item.y >= box.y - .01f && item.x + item.w <= box.x + box.w + .01f &&
                   item.y + item.h <= box.y + box.h + .01f;
        };
        const auto drawer = view.layout.drawer;
        const R headerBox{drawer.x, drawer.y + 34, drawer.w, 31};
        auto heading = [&](const Item& cell, const Expected& title) {
            return std::ranges::find_if(scene.items, [&](const Item& item) {
                return item.mark == Mark::text && inside(headerBox, item.r) && item.r.x == cell.r.x &&
                       item.r.w == cell.r.w && (item.text == title.key || item.text == title.text);
            });
        };
        auto verify = [&](R region, const Vector<Expected>& required, bool onlyMetrics) {
            size_t index = 0;
            float previous = region.x;
            for (const auto& item : scene.items) {
                if (item.mark != Mark::text || !inside(region, item.r) || (onlyMetrics && item.metric.empty()))
                    continue;
                if (index >= required.size() || item.r.x < previous - .01f || item.text != required[index].text ||
                    (!required[index].key.empty() && item.metric != required[index].key))
                    return false;
                if (onlyMetrics && heading(item, headings.at(index)) == scene.items.end()) return false;
                if (!onlyMetrics && !item.metric.empty() && item.r.x - previous > 5.01f) return false;
                previous = item.r.x + item.r.w;
                ++index;
            }
            return index == required.size();
        };
        CHECK(verify(stripBox, strip, false));
        CHECK(verify(rowBox, cells, true));
        size_t column = 0;
        for (const auto& i : scene.items)
            if (i.mark == Mark::text && (inside(stripBox, i.r) || (!i.metric.empty() && inside(rowBox, i.r)))) {
                ink(i.r, i.color, i.text);
                ++readings;
                if (inside(rowBox, i.r)) {
                    const auto h = heading(i, headings.at(column++));
                    CHECK(h != scene.items.end());
                    ink(h->r, h->color, h->text);
                    ++readings;
                }
            }
        auto label = [&](R region, Str text, bool active) {
            const auto it = std::ranges::find_if(scene.items, [&](const Item& i) {
                return i.mark == Mark::text && i.text == text && inside(region, i.r) && (!active || (i.flags & 1));
            });
            if (it == scene.items.end())
                std::fprintf(stderr, "Missing %s in %s\n", Text(text).c_str(), result.family.c_str());
            CHECK(it != scene.items.end());
            ink(it->r, it->color, text);
            ++readings;
        };
        if (tr || out)
            label(target(view, w, Act::ivView, row), result.family, true);
        else
            label(target(view, w, Act::sweep, 0), "Gate", true);
        if (tr) {
            label(target(view, w, Act::branch, series), branch, true);
            constexpr Str modes[]{"Auto", "Lin", "Sat"};
            label(target(view, w, Act::regime, mode), modes[mode], true);
        } else
            label(target(view, w, Act::gate), gateLabel, true);
        if (!drain.empty()) label(target(view, w, Act::save), drain, false);
        parity(result.family);
        // The drawer still contains the same value. It must not rescue a missing strip value.
        auto value = std::ranges::find_if(
            scene.items, [&](const Item& i) { return i.metric == fields.front().key && inside(stripBox, i.r); });
        CHECK(value != scene.items.end());
        auto removed = *value;
        const auto original = screen.pixels(removed.r);
        const auto index = value - scene.items.begin();
        scene.items.erase(value);
        CHECK(!verify(stripBox, strip, false) && verify(rowBox, cells, true));
        screen.direct(view, w);
        visiblyDifferent(removed.text, original, screen.pixels(removed.r));
        scene.items.insert(scene.items.begin() + index, std::move(removed));
        CHECK(verify(stripBox, strip, false));
        ++mutations;
        // A value can stay in reading order while drifting out of its column.
        auto cell = std::ranges::find_if(
            scene.items, [&](const Item& i) { return i.metric == cells.front().key && inside(rowBox, i.r); });
        CHECK(cell != scene.items.end());
        const auto left = cell->r.x;
        cell->r.x += 2;
        CHECK(!verify(rowBox, cells, true));
        cell->r.x = left;
        CHECK(verify(rowBox, cells, true));
        ++mutations;
    };
    size_t outputCount = 0;
    for (const auto& curve : w.results.at(1).analysis.curves)
        if (curve.key == "Output") check(1, curve.branch, outputCount++);
    CHECK(outputCount == 6);
    const auto& gates = w.results.back().analysis.tlmGates;
    CHECK(gates.size() == 10);
    for (size_t i = 0; i < gates.size(); ++i) check(w.results.size() - 1, gates[i].branch, i);
    Text error;
    for (size_t mode = 0; mode < 3; ++mode) {
        if (mode) CHECK(w.setRegime(0, mode == 1 ? Regime::lin : Regime::sat, error));
        check(0, "Forward", 0, mode);
        check(0, "Backward", 1, mode);
    }
}

void Audit::run(const Workspace& fixture) {
    using enum Act;
    fixtureReadings(fixture);
    if (screen.dpi == 120 || screen.dpi == 144) {
        segments(fixture);
        std::printf("PASS %s%u DPI samples, %d readings, %d mutations, %d cached/direct frames\n",
                    this->theme.c_str(), screen.dpi, readings, mutations, comparisons);
        return;
    }
    w = {};
    view.resetWorkspace(w);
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
    const auto compareButton = target(view, w, compare);
    const auto enabledCompare = screen.pixels(compareButton);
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
    CHECK(!scene.targetAt(compareButton.x + 6, compareButton.y + 6));
    visiblyDifferent("Compare", enabledCompare, screen.pixels(compareButton));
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
        const auto act = Act(j);
        const bool hoverOnly = act == remove || act == removeRecent;
        const bool pointerOnly = hoverOnly || act == legend || act == gatePrevious || act == gateNext;
        const auto& item = seen[j];
        const bool complete = item.hover && item.held && (item.rest || hoverOnly) && (item.focus || pointerOnly);
        if (!complete) std::fprintf(stderr, "Incomplete state coverage for action %zu\n", j);
        CHECK(complete);
    }
    std::printf("PASS %s%u DPI, %d states, %d labels, minimum %.3f:1\n", this->theme.c_str(), screen.dpi, states,
                labels, minimum);
    std::printf(
        "PASS %s%u DPI, %zu actions, %d readings, %d mutations, %d cached/direct frames, 0 differing pixels\n",
        this->theme.c_str(), screen.dpi, std::size(seen) - 1, readings, mutations, comparisons);
}
} // namespace

void checkPixels(const Workspace& fixture, const fs::path& previews) {
    const auto hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    CHECK(SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE);
    for (unsigned dpi : {96u, 192u, 120u, 144u})
        for (bool dark : {false, true}) Audit(dark, dpi, previews).run(fixture);
    if (SUCCEEDED(hr)) CoUninitialize();
}
} // namespace px::test
