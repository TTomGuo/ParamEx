#include "studio_impl.h"

namespace px {
using namespace ui;
namespace {
struct PlotSpec {
    const char *key, *other, *metric, *title, *unit;
    double scale;
};
constexpr PlotSpec specs[]{{"sqrtId", "", "VT", "Threshold & Mobility", "|I_{D}|^{1/2} (µA^{1/2})", 1e3},
                           {"Id", "Ig", "SS", "Subthreshold & Leakage", "|I_{D}| (A)", 1},
                           {"RtotW", "", "Rsh", "Length Fit", "R_{tot}·W (Ω·cm)", 1},
                           {"RcW", "mu0", "", "Gate-Bias Sweep", "R_{c}·W (Ω·cm)", 1},
                           {"Output", "", "gds", "Output Characteristics", "|I_{D}| (µA)", 1e6},
                           {"TlmGateId", "TlmDrainId", "", "Input Sweep", "|I_{D}| (µA)", 1e6},
                           {"Id", "gm", "VT", "Threshold & Mobility", "|I_{D}| (µA)", 1e6}};
constexpr Ink spectra[][6]{{accent, shade, green, red, violet, warnInk},
                           {accent, green, red, warnInk, violet, white}};
double step(Range r, int divisions) {
    double raw = (r.hi - r.lo) / divisions, decade = std::pow(10., std::floor(std::log10(raw))), f = raw / decade;
    return (f <= 1 ? 1 : f <= 2 ? 2 : f <= 5 ? 5 : 10) * decade;
}
} // namespace
void Studio::Impl::inspect(const Result& res, R r) {
    bool tr = res.family == "Transfer", length = res.family == "TLM" && res.source.empty();
    Str branch = branches.empty() ? Str{} : branches[tr ? branchIndex : gate];
    if (res.analysis.curves.empty()) {
        Text reason;
        if (!res.analysis.diagnostics.empty()) reason = diagnosticText(res.analysis.diagnostics.front());
        else {
            for (const auto& m : res.analysis.metrics)
                if (!m.reason.empty() && (branch.empty() || m.branch == branch)) {
                    reason = diagnosticText(m.reason);
                    break;
                }
        }
        if (reason.empty()) reason = "Check the measurement columns and the selected bias.";
        const float w = std::min(r.w, 560.f);
        const float x = r.x + (r.w - w) / 2;
        const R stageNotice = notice({x, r.y + 40, w, r.h / 2 - 10}, reason, errorFill, errorInk, nullptr);
        centerText({x, stageNotice.y - 32, w, 24}, "No valid curve", {Tokens::brand, errorInk, true});
        return;
    }
    const bool dual = tr || length;
    if (dual && zoom < 0) r.w = (r.w - 10) / 2;
    for (int side = 0; side <= int(dual); ++side) {
        if (dual && zoom >= 0 && zoom != side) continue;
        plate(r, surface, edge, Tokens::card);
        R inner = insetRect(r, {12, 8, 12, 7});
        if (dual) {
            R toggle = itemRect(inner, {0, 0, 22, 24}, true);
            if (toggle.contains(pointerX, pointerY)) box(toggle, raised, Tokens::pill);
            add(Mark::zoom, toggle, colors[muted]);
            hit(toggle, Act::zoom, side);
        }
        const Plot kind = tr ? (side ? Plot::log : Plot::threshold)
                        : length ? (side ? Plot::contact : Plot::length)
                        : res.family == "Output" ? Plot::output : Plot::input;
        chart(res, inner, kind, branch);
        r.x += r.w + 10;
    }
}
void Studio::Impl::chart(const Result& res, R r, Plot kind, Str branch) {
    if (kind == Plot::threshold && findMetric(res, "gm_max", branch)) kind = Plot::linear;
    const auto& spec = specs[int(kind)];
    const auto& spectrum = spectra[s.dark];
    bool log = kind == Plot::log, out = kind == Plot::output, length = kind == Plot::length;
    bool secondary = kind == Plot::contact || kind == Plot::linear;
    const double mult = spec.scale;
    auto ordinate = [&](double y) { return log ? (y > 0 ? std::log10(y) : missing) : y * mult; };
    const auto* m = findMetric(res, spec.metric, branch);
    const Curve* measured = nullptr;
    auto visible = [&](const Curve& c) {
        if (c.key != spec.key && c.key != spec.other) return false;
        return out || kind == Plot::contact || kind == Plot::input || c.branch == branch ||
               (both && !length && c.key == spec.key && branches.size() > 1 &&
                c.branch == branches[std::min(branchIndex ^ 1, branches.size() - 1)]);
    };
    Range xr, yr[2];
    bool hasOther = false;
    for (auto& c : res.analysis.curves)
        if (visible(c)) {
            if (!measured || (c.key == spec.key && c.branch == branch)) measured = &c;
            hasOther |= c.key == spec.other;
            auto& range = yr[secondary && c.key == spec.other];
            for (auto p : c.points) {
                xr.add(p.x);
                range.add(ordinate(p.y));
            }
        }
    const char* title = spec.title;
    float titleW = measure.layout(title, 13, true).advance + 1;
    if (!measured) {
        centerText({r.x, r.y, titleW, 24}, title, {Tokens::title, primary, true});
        label({r.x, r.y + 32, r.w, 22}, "No data for this selection.", {12, muted});
        return;
    }
    if (length) {
        xr.add(0);
        if (m) yr[0].add(m->intercept);
    }
    if (m && m->key == "VT" && std::isfinite(m->value)) {
        xr.add(m->value);
        yr[0].add(0);
    }
    xr.finish();
    double left = m && std::isfinite(m->xMin) ? m->xMin : xr.lo;
    double right = m && std::isfinite(m->xMax) ? m->xMax : xr.hi;
    bool editing = m && draft.metric == m->key && draft.branch == m->branch &&
                   dragMoved && dragging == static_cast<int>(bandCount);
    if (editing) {
        left = draft.xMin;
        right = draft.xMax;
    }
    // Include extrapolated Output fit endpoints without letting steep Transfer fits distort log or zero-based scales.
    const Metric* fit = editing ? &preview : m;
    if (out && fit && std::isfinite(fit->value)) {
        auto include = [&](double v) { yr[0].add((fit->slope * std::abs(v) + fit->intercept) * mult); };
        include(xr.lo);
        include(xr.hi);
        if (xr.lo < 0 && xr.hi > 0) include(0);
    }
    constexpr auto unit = " V";
    const auto boundWidth = [&](double v, bool upperBound) {
        return measure.layout(boundValue(v) + (upperBound ? unit : ""), 11, false).advance + 4;
    };
    R chip{};
    float lowerW = 0, upperW = 0, arrowW = 0, qualityW = 0;
    const bool transferPlot = log || kind == Plot::threshold || kind == Plot::linear;
    const float legendGap = transferPlot ? 4.f : 10.f;
    const Str currentLabel = kind == Plot::threshold ? "|I_{D}|^{1/2}" : "|I_{D}|";
    auto legendWidth = [&](Str name, bool active = false) { return 14 + measure.advance(name, Tokens::caption, active); };
    float legendW = transferPlot ? legendWidth(currentLabel) : 0;
    if (transferPlot && hasOther) legendW += legendGap + legendWidth(log ? "|I_{G}|" : "g_{m}");
    if (transferPlot && !log) legendW += legendGap + legendWidth("Fit");
    const float headerEnd = r.x + r.w - (out || kind == Plot::input ? 0 : 26);
    constexpr float resetGap = 4;
    const float resetW = m && m->manual ? measure.advance("Reset", Tokens::small, true) + 10 + resetGap : 0.f;
    float headerRight = headerEnd - resetW, legendY = r.y;
    bool secondLine = false;
    if (m && !length) {
        lowerW = std::max(24.f, boundWidth(left, false));
        upperW = boundWidth(right, true);
        arrowW = measure.layout(" → ", 11, false).advance;
        qualityW = std::max(measure.advance("R² >0.9999", 10),
                            measure.advance(quality(editing ? preview.r2 : m->r2), 10)) + 9;
        chip.w = lowerW + arrowW + upperW + qualityW + 8;
        secondLine = transferPlot && titleW + legendW + chip.w + resetW + 10 > headerEnd - r.x;
        if (secondLine) {
            headerRight = r.x + r.w - resetW;
            titleW = std::min(titleW, headerEnd - r.x - legendW - 8);
        }
        chip.x = headerRight - chip.w;
        chip.y = r.y + (secondLine ? 25 : 0);
        chip.h = 24;
        headerRight = secondLine ? headerEnd : chip.x - 4;
    }
    centerText({r.x, r.y, titleW, 24}, middle(measure, title, titleW, Tokens::title, true), {Tokens::title, primary, true});
    float legendX = r.x + titleW + 5;
    auto legend = [&](Str name, Ink ink, bool dashed, size_t series = Str::npos) {
        const bool active = series != Str::npos && series == gate;
        float labelW = legendWidth(name, active) - 13;
        if (legendX + 13 + labelW > headerRight) {
            legendY += 24;
            legendX = r.x;
            headerRight = r.x + r.w;
        }
        float center = legendY + 12;
        if (series != Str::npos) {
            R target{legendX - 2, legendY + 1, labelW + 17, 21};
            if (target.contains(pointerX, pointerY)) box(target, selectedFill, Tokens::pill);
            hit(target, Act::gateStep, series);
        }
        line(legendX, center, legendX + (dashed ? 4 : 10), center, ink, 1.8f);
        if (dashed) line(legendX + 6, center, legendX + 10, center, ink, 1.8f);
        centerText({legendX + 13, legendY, labelW, 24}, name, {Tokens::caption, muted, active});
        legendX += 13 + labelW + legendGap;
    };
    if (out) {
        // Keep at most two legend rows. Stepping the gate moves to the page containing that series.
        float widest = 1;
        for (auto name : branches) widest = std::max(widest, measure.advance(branchName(name), Tokens::caption, true) + 24);
        const auto pageSize = std::max<size_t>(1, static_cast<size_t>(std::max(0.f, headerRight - legendX) / widest) +
                                                      static_cast<size_t>(r.w / widest));
        const size_t first = gate / pageSize * pageSize;
        for (size_t j = first; j < std::min(first + pageSize, branches.size()); ++j)
            legend(branchName(branches[j]), spectrum[j % std::size(spectrum)], false, j);
    } else if (transferPlot) {
        legend(currentLabel, branch.starts_with("Reverse") ? deep : accent, false);
        if (kind == Plot::linear && hasOther) legend("g_{m}", green, false);
        if (log && hasOther) legend("|I_{G}|", gray, true);
        if (!log) legend("Fit", red, true);
    }
    const Str primaryUnit = log && hasOther ? "|I_{D}|, |I_{G}| (A)" : spec.unit;
    const Str secondaryUnit = kind == Plot::linear ? "g_{m} (µS)" : "µ_{0} (cm²/V·s)";
    constexpr float leftMargin = 68;
    const float frameW = r.w - leftMargin - (secondary ? 64 : 10);
    const float frameRight = r.x + leftMargin + frameW;
    const float frameY = legendY + (secondLine ? 56 : 32);
    R frame{r.x + leftMargin, frameY, frameW, r.y + r.h - 40 - frameY};
    auto x = [&](double v) { return frame.x + float(xr.f(v)) * frame.w; };
    auto y = [&](double v, int axis) { return frame.y + frame.h - float(yr[axis].f(v)) * frame.h; };
    for (int axis = 0; axis <= (secondary ? 1 : 0); ++axis) {
        Range& a = yr[axis];
        a.finish();
        const int divisions = frame.h < 90 ? 2 : 4;
        double dy = log ? std::max(1., std::ceil((a.hi - a.lo) / divisions)) : step(a, divisions);
        a.lo = std::floor(a.lo / dy) * dy;
        a.hi = std::ceil(a.hi / dy) * dy;
        for (int i = 0; i < 10; ++i) {
            double v = a.lo + i * dy;
            if (v > a.hi + dy * .001) break;
            float py = y(v, axis);
            if (!axis) line(frame.x, py, frame.x + frame.w, py, grid);
            auto t = fmt(std::abs(v) < dy * 1e-10 ? 0 : v);
            if (log) t = "10^{" + t + "}";
            const float labelW = measure.advance(t, Tokens::caption);
            const float tickW = axis ? 42.f : 44.f;
            const float tickSize = labelW > tickW - 2 ? Tokens::caption * (tickW - 2) / labelW : Tokens::caption;
            centerText({axis ? frameRight + 3 : r.x + 20, py - 8, tickW, 16}, t,
                       {tickSize, secondary ? (axis ? green : shade) : muted, false, axis ? 0 : 2});
        }
    }
    double dx = step(xr, 5);
    float lastLabelEnd = r.x - 1;
    for (int i = 0; i < 10; ++i) {
        double v = (std::ceil(xr.lo / dx) + i) * dx;
        if (v > xr.hi) break;
        line(x(v), frame.y, x(v), frame.y + frame.h, grid);
        auto t = fmt(v);
        float tw = measure.advance(t, Tokens::caption) + 2;
        float tx = std::clamp(x(v) - tw / 2, r.x, r.x + r.w - tw);
        if (tx >= lastLabelEnd) {
            centerText({tx, frame.y + frame.h + 4, tw, 18}, t, {Tokens::caption, muted, false, 1});
            lastLabelEnd = tx + tw + 3;
        }
    }
    add(Mark::verticalText, {r.x, frame.y, 16, frame.h}, colors[secondary ? shade : muted], Tokens::caption, 0, primaryUnit);
    if (secondary)
        add(Mark::verticalText, {r.x + r.w - 16, frame.y, 16, frame.h}, colors[green], Tokens::caption, 2, secondaryUnit);
    label({frame.x, frame.y + frame.h + 22, frame.w, 18},
          length                                 ? "L (µm)"
          : out || measured->key == "TlmDrainId" ? "V_{DS} (V)"
                                                 : "V_{GS} (V)",
          {11, muted, false, 1});
    border(frame, edge);
    line(frame.x, frame.y, frame.x, frame.y + frame.h, muted, 1.25f);
    line(frame.x, frame.y + frame.h, frameRight, frame.y + frame.h, muted, 1.25f);
    int idx = -1;
    if (m && !length) {
        if (bandCount == bands.size()) bands.emplace_back();
        idx = int(bandCount);
        auto& b = bands[bandCount++];
        b.samples.clear();
        b.samples.reserve(measured->points.size());
        b.frame = frame;
        b.lo = xr.lo;
        b.hi = xr.hi;
        b.left = left;
        b.right = right;
        b.metric = m->key;
        b.branch = m->branch;
        b.slope = !std::isfinite(m->value) ? missing : m->slope;
        b.intercept = m->intercept;
        b.value = m->value;
        b.yLo = yr[0].lo;
        b.yHi = yr[0].hi;
        b.scale = mult;
        b.absX = out;
        for (auto p : measured->points)
            if (std::isfinite(p.x)) b.samples.push_back(p.x);
        if (!std::ranges::is_sorted(b.samples)) std::ranges::sort(b.samples);
        add(Mark::window, frame, std::isfinite(m->xMin) ? colors[accentBg] : 0, 0, idx);
        plate(chip, mat, edge, Tokens::control);
        for (int side = 0; side < 2; ++side) {
            R bound{chip.x + 4 + (side ? lowerW + arrowW : 0), chip.y + 2, side ? upperW : lowerW, chip.h - 4};
            add(Mark::boundText, centeredLine(bound, measure.layout("0", Tokens::small, false)),
                colors[shade], Tokens::small, idx * 2 + side, side ? unit : "");
            hit(bound, Act::bound, idx * 2 + side);
        }
        centerText({chip.x + 4 + lowerW, chip.y, arrowW, chip.h}, "→", {11, shade, false, 1});
        float separator = chip.x + chip.w - qualityW - 3;
        line(separator, chip.y + 4, separator, chip.y + 20, edge);
        R qualityBox{separator + 3, chip.y, qualityW - 5, chip.h};
        add(Mark::fitText, centeredLine(qualityBox, measure.layout("R²", Tokens::caption, false)),
            colors[muted], Tokens::caption, idx, quality(m->r2));
    } else if (m)
        centerText({headerEnd - resetW - 82, r.y, 80, 24}, quality(m->r2), {11, shade, false, 2});
    const auto resetAct = !resetW || s.readOnly ? Act::none : length ? Act::resetLengths : Act::reset;
    const size_t resetIndex = length ? gate : idx >= 0 ? size_t(idx) : 0;
    if (resetW)
        compactButton({(secondLine ? r.x + r.w : headerEnd) - resetW + resetGap, secondLine ? chip.y : r.y, resetW - resetGap, 24}, "Reset", resetAct, resetIndex);
    add(Mark::clip, frame);
    auto nextTrace = [&](size_t count) -> Trace& {
        if (traceCount == traces.size()) traces.emplace_back();
        auto& tr = traces[traceCount++];
        tr.points.clear();
        tr.points.reserve(count);
        return tr;
    };
    size_t j = 0;
    for (auto& c : res.analysis.curves)
        if (visible(c)) {
            bool other = c.key == spec.other;
            auto& tr = nextTrace(c.points.size());
            if (&c == measured) {
                R manual{};
                if (m && m->manual) {
                    const float start = std::max(frame.x, x(left));
                    manual = {start, frame.y, std::min(frameRight, x(right)) - start, frame.h};
                }
                plots.push_back({frame, kind, traceCount - 1, size_t(&c - res.analysis.curves.data()), manual,
                                 resetAct, resetIndex});
            }
            tr.dashed = log && other;
            tr.dots = length || c.points.size() == 1;
            for (auto p : c.points) {
                tr.points.push_back({x(p.x), y(ordinate(p.y), secondary && other)});
            }
            Color ink = colors[out || kind == Plot::input      ? spectrum[j++ % std::size(spectrum)]
                               : length                        ? spectrum[gate % std::size(spectrum)]
                               : tr.dashed                     ? gray
                               : secondary && other            ? green
                               : branch.starts_with("Reverse") ? deep
                                                               : accent];
            if (transferPlot && both && c.branch != branch) ink |= (s.dark ? 88u : 80u) << 24;
            add(Mark::trace, {}, ink, tr.dots ? 3.f : 2.2f, int(traceCount - 1));
            // A lone valid gate beside breaks has no line segment to paint.
            if (kind == Plot::contact && !tr.dots) {
                for (size_t k = 0; k < tr.points.size(); ++k) {
                    const auto p = tr.points[k];
                    if (std::isfinite(p.y) && (k == 0 || !std::isfinite(tr.points[k-1].y)) &&
                        (k+1 == tr.points.size() || !std::isfinite(tr.points[k+1].y)))
                        add(Mark::dot, {float(p.x), float(p.y), 0, 0}, ink, 3);
                }
            }
        }
    if (idx >= 0)
        add(Mark::fit, frame, colors[red], 0, idx);
    else if (length && m && std::isfinite(m->value)) {
        auto& tr = nextTrace(2);
        tr.dots = false;
        tr.dashed = true;
        for (double v : {xr.lo, xr.hi}) tr.points.push_back({x(v), y(m->slope * v + m->intercept, 0)});
        add(Mark::trace, {}, colors[red], 1.6f, int(traceCount - 1));
    }
    add(Mark::endClip, {});
    auto pin = [&](float cx, float cy, Text text, Ink ink) {
        const float w = measure.advance(text, 10, true) + 12;
        if (frame.w < w + 20 || frame.h < 46) return;
        // Try both sides of the marker, keeping the label clear of samples and trim handles.
        const auto& band = bands[idx];
        const auto& points = traces[plots.back().trace].points;
        R best{};
        size_t fewest = Str::npos;
        for (float px : {cx + 8, cx - w - 8}) for (float py : {cy - 24, cy + 6}) {
            if (py < frame.y + 1 || py + 18 >= frame.y + frame.h) continue;
            R tag{std::clamp(px, frame.x + 2, frameRight - w - 2), py, w, 18};
            size_t covered = std::ranges::count_if(points, [&](Point q) { return tag.contains(float(q.x), float(q.y)); });
            for (double endpoint : {band.left, band.right})
                if (tag.contains(band.screenX(endpoint), py)) ++covered;
            if (covered < fewest) {
                best = tag;
                fewest = covered;
            }
        }
        if (best.w) add(Mark::pin, best, colors[ink], 0, idx, text);
    };
    if (idx >= 0 && m->key == "VT") {
        add(Mark::fitDot, {}, colors[red], 3.5f, idx);
        if (auto dot = thresholdIntercept(idx))
            pin(float(dot->x), float(dot->y), "V_{TH} " + fmt(m->value, 3) + " V", red);
    }
    if (log) {
        constexpr float radius = 4, inset = radius + .75f; // Include half the highlight stroke.
        const auto* von = findMetric(res, "Von", branch);
        if (von && std::isfinite(von->value) && frame.w >= 2 * inset && frame.h >= 2 * inset) {
            for (auto p : measured->points) if (p.x == von->value && p.y > 0 && std::isfinite(p.y)) {
                const float cx = std::clamp(x(p.x), frame.x + inset, frameRight - inset);
                const float cy = std::clamp(y(ordinate(p.y), 0), frame.y + inset, frame.y + frame.h - inset);
                R ring{cx - radius, cy - radius, 2 * radius, 2 * radius};
                box(ring, surface, radius);
                add(Mark::highlight, ring, colors[primary], radius);
                if (idx >= 0) pin(cx, cy, "V_{on} " + fmt(von->value, 3) + " V", primary);
                break;
            }
        }
    }
}
// Overlay items live for one presentation. Moving between samples reuses the entire chart.
void Studio::Impl::readout(const Result& res) {
    if (s.guideOpen || s.savePrompt || s.dragHover || menu != Act::none || field != Field::none || scrubbing || splitting) return;
    Text rows[3];
    int count = 0;
    auto value = [&](Str name, double v, Str unit) {
        auto& row = rows[count++];
        row.append(name).append("   ").append(fmt(v, dragging >= 0 ? 4 : 6, dragging >= 0));
        if (std::isfinite(v)) row.append(" ").append(unit);
    };
    R frame;
    float cx, cy;
    std::span<const Point> samples;
    if (dragging >= 0) {
        if (!dragMoved || size_t(dragging) >= bands.size()) return;
        const auto& b = bands[size_t(dragging)];
        frame = b.frame;
        cx = b.screenX(b.right);
        cy = frame.y + frame.h / 2;
        value(metricName(b.metric), preview.value, metricUnit(b.metric));
        if (!previewDerived.key.empty()) value(metricName(previewDerived.key), previewDerived.value, metricUnit(previewDerived.key));
        rows[count++] = previewLabel;
    } else {
        const auto plot = std::ranges::find_if(plots, [&](const PlotArea& a) {
            return a.frame.contains(pointerX, pointerY);
        });
        if (plot == plots.end()) return;
        frame = plot->frame;
        const auto& points = traces[plot->trace].points;
        samples = points;
        // Screen distance respects logarithmic axes, unequal scales and repeated voltages.
        double best = INFINITY;
        size_t sample = Str::npos;
        for (size_t i = 0; i < points.size(); ++i) {
            const double dx = points[i].x - pointerX, dy = points[i].y - pointerY;
            const double distance = dx * dx + dy * dy;
            if (distance < best) {
                best = distance;
                sample = i;
            }
        }
        if (sample == Str::npos) return;
        cx = float(points[sample].x);
        cy = float(points[sample].y);
        add(Mark::line, {frame.x, cy, frame.x + frame.w, cy}, colors[reticle], 1);
        add(Mark::line, {cx, frame.y, cx, frame.y + frame.h}, colors[reticle], 1);
        add(Mark::dot, {cx, cy}, colors[accent], 5);
        add(Mark::dot, {cx, cy}, colors[white], 3.5f);
        add(Mark::dot, {cx, cy}, colors[shade], 2);
        const auto& curve = res.analysis.curves[plot->curve];
        const auto p = curve.points[sample];
        auto related = [&](Str key) {
            for (const auto& c : curvesFor(res, key)) {
                if (c.branch != curve.branch) continue;
                // TLM inserts independent line breaks on the two axes. Transfer samples share indices.
                if (key == "mu0") {
                    for (auto q : c.points) if (q.x == p.x && std::isfinite(q.y)) return q.y;
                } else if (sample < c.points.size() && c.points[sample].x == p.x)
                    return c.points[sample].y;
            }
            return missing;
        };
        if (plot->kind == Plot::length) {
            value("L", p.x, "µm");
            value("R_{tot}·W", p.y, "Ω·cm");
        } else if (plot->kind == Plot::contact) {
            value("V_{GS}", p.x, "V");
            value("R_{c}·W", p.y, "Ω·cm");
            value("µ_{0}", related("mu0"), "cm²/V·s");
        } else {
            value(plot->kind == Plot::output || curve.key == "TlmDrainId" ? "V_{DS}" : "V_{GS}", p.x, "V");
            value("|I_{D}|", plot->kind == Plot::threshold ? related("Id") : p.y, "A");
            if (plot->kind == Plot::linear) value("g_{m}", related("gm"), "S");
            else if (const double ig = related("Ig"); std::isfinite(ig)) value("|I_{G}|", ig, "A");
        }
    }
    float widest = 0;
    for (int i = 0; i < count; ++i) widest = std::max(widest, measure.advance(rows[i], Tokens::small, i == 0));
    const float rowH = frame.h < 70 ? 15.f : 17.f;
    R card{cx + 12, cy + 12, std::min(frame.w - 8, widest + 20), 10.f + rowH * count};
    if (card.w <= 20 || frame.h < card.h + 8) return;
    if (card.x + card.w > frame.x + frame.w - 4) {
        if (dragging >= 0) {
            const auto& b = bands[size_t(dragging)];
            cx = b.screenX(b.left);
        }
        card.x = cx - card.w - 12;
    }
    card.x = std::clamp(card.x, frame.x + 4, frame.x + frame.w - card.w - 4);
    // When both positions fit, keep the side with fewer measured points under the card.
    const float above = cy - card.h - 12;
    if (card.y + card.h > frame.y + frame.h - 4) card.y = above;
    else if (above >= frame.y + 4) {
        int covered = 0;
        for (auto p : samples) {
            if (!(p.x >= card.x && p.x <= card.x + card.w)) continue;
            if (p.y >= card.y && p.y <= card.y + card.h) ++covered;
            if (p.y >= above && p.y <= above + card.h) --covered;
        }
        if (covered > 0) card.y = above;
    }
    card.y = std::clamp(card.y, frame.y + 4, frame.y + frame.h - card.h - 4);
    box({card.x, card.y + 2, card.w, card.h}, shadow, Tokens::control);
    plate(card, surface, accent, Tokens::control);
    const float size = Tokens::small * std::min(1.f, (card.w - 19) / widest);
    const auto lineHeight = measure.layout("M", size, false);
    for (int i = 0; i < count; ++i)
        label(centeredLine({card.x + 9, card.y + 5 + rowH * i, card.w - 18, rowH}, lineHeight),
              rows[i], {size, i ? primary : shade, i == 0});
}
} // namespace px
