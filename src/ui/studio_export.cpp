#include "studio_impl.h"
#include "platform/files.h"
#include "platform/surface.h"
#include <cstdio>

namespace px {
using namespace ui;
bool Studio::exportView(Workspace& w, StudioAction action, const Text& path, Text& error) {
    if (exists(path, error)) error = "File already exists: " + path;
    if (!error.empty()) return false;
    if (action == StudioAction::session) return w.save(path, error);
    if (action == StudioAction::csv) return w.exportTable(path, error);
    impl->build(w);
    if (selected >= w.results.size()) {
        error = "Select a measurement first.";
        return false;
    }
    if (action == StudioAction::tsv) return writeBytes(path, resultsTsv(w), error);
    if (impl->plots.empty()) {
        error = "No plot to export.";
        return false;
    }
    // Compose only the analytical figure. Preserve on-screen positions and hit targets.
    Impl page(*this);
    page.exporting = true;
    page.colors = Impl::themeColors[dark];
    page.branches = impl->branches;
    page.branchIndex = impl->branchIndex;
    page.gate = impl->gate;
    page.both = impl->both;
    page.zoom = impl->zoom;
    page.overlay = impl->overlay;
    page.width = impl->plots.size() > 1 ? 1100.f : 740.f;
    page.height = 520;
    page.box({0, 0, page.width, page.height}, surface);
    page.inspect(w.results[selected], {0, 0, page.width, page.height});
    if (action == StudioAction::png)
        return writePreviewPng(
            path, unsigned(page.width), unsigned(page.height), 300,
            [](Painter& p, float, float, void* data) { static_cast<Impl*>(data)->present(p); }, &page, error);
    const auto bytes = page.svg(error);
    return error.empty() && writeBytes(path, bytes, error);
}

Text Studio::Impl::svg(Text& error) const {
    auto n = [](double value) { return formatNumber(value, 7); };
    Text out = "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 " + n(width) + " " + n(height) +
               "\" font-family=\"Segoe UI,sans-serif\">\n";
    int clip = 0;
    for (const auto& i : items) {
        const auto r = i.r;
        char rgb[10];
        std::snprintf(rgb, sizeof(rgb), "#%06x", i.color & 0xffffff);
        Text color = rgb;
        if (i.color >> 24) color += "\" opacity=\"" + n((i.color >> 24) / 255.);
        auto rect = [&] {
            return "<rect x=\"" + n(r.x) + "\" y=\"" + n(r.y) + "\" width=\"" + n(r.w) + "\" height=\"" + n(r.h) +
                   "\"";
        };
        auto dot = [&](Point p, float radius) {
            out += "<circle cx=\"" + n(p.x) + "\" cy=\"" + n(p.y) + "\" r=\"" + n(radius) + "\" fill=\"" + color +
                   "\"/>\n";
        };
        auto path = [&](std::span<const Point> points, float thickness, bool dashed) {
            out += "<path fill=\"none\" stroke=\"" + color + "\" stroke-width=\"" + n(thickness) + "\"";
            if (dashed) out += " stroke-dasharray=\"5 4\"";
            out += " d=\"";
            bool start = true;
            for (auto p : points) {
                if (!std::isfinite(p.x) || !std::isfinite(p.y)) {
                    start = true;
                    continue;
                }
                out += (start ? "M" : "L") + n(p.x) + " " + n(p.y);
                start = false;
            }
            out += "\"/>\n";
        };
        switch (i.mark) {
        case Mark::fill:
            out += rect() + " rx=\"" + n(i.size) + "\" fill=\"" + color + "\"/>\n";
            break;
        case Mark::clip: {
            const auto id = "plot" + std::to_string(++clip);
            out += "<clipPath id=\"" + id + "\">" + rect() + "/></clipPath><g clip-path=\"url(#" + id + ")\">\n";
            break;
        }
        case Mark::endClip:
            out += "</g>\n";
            break;
        case Mark::dot:
            dot({r.x, r.y}, i.size);
            break;
        case Mark::line: {
            Point pts[]{{r.x, r.y}, {r.w, r.h}};
            path(pts, i.size, false);
            break;
        }
        case Mark::trace: {
            const auto& tr = traces[i.flags];
            if (tr.dots) {
                for (auto p : tr.points)
                    if (std::isfinite(p.x) && std::isfinite(p.y)) dot(p, i.size);
            } else
                path(tr.points, i.size, tr.dashed);
            break;
        }
        case Mark::fit: {
            Point pts[3];
            if (auto count = fitPath(i.flags, pts)) path({pts, count}, 1.6f, true);
            break;
        }
        case Mark::verticalText:
        case Mark::boundText:
        case Mark::fitText:
        case Mark::text: {
            const bool vertical = i.mark == Mark::verticalText;
            const bool bound = i.mark == Mark::boundText;
            const int align = vertical                  ? 1
                              : bound                   ? (i.flags & 1 ? 0 : 2)
                              : i.mark == Mark::fitText ? 2
                                                        : i.flags >> 2;
            const auto x = n(r.x + align * r.w / 2), y = n(r.y + r.h / 2);
            out += "<text x=\"" + x + "\" y=\"" + y + "\" dominant-baseline=\"central\" fill=\"" + color +
                   "\" font-size=\"" + n(i.size) + "\" text-anchor=\"" +
                   (align == 1 ? "middle"
                    : align    ? "end"
                               : "start") +
                   "\"";
            if (vertical) out += " transform=\"rotate(" + Text(i.flags & 2 ? "90 " : "-90 ") + x + " " + y + ")\"";
            out += ">";
            if (bound) {
                const auto& b = bands[i.flags / 2];
                out += boundValue(i.flags & 1 ? b.right : b.left);
            }
            textRuns(i.text, [&](Str part, char script) {
                if (script)
                    out += Text("<tspan font-size=\"75%\" baseline-shift=\"") + (script == '_' ? "sub" : "super") +
                           "\">";
                out += escapeXml(part, error);
                if (script) out += "</tspan>";
            });
            out += "</text>\n";
            break;
        }
        default:
            break; // Editor handles and interactive glyphs are screen-only.
        }
    }
    return out + "</svg>\n";
}
} // namespace px
