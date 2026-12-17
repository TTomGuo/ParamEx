#include "detail.h"

namespace px {
using namespace detail;

double stackCi(std::span<const DielectricLayer> layers) {
    // eps0 = 8.8541878128e-14 F/cm; nm to cm, F to nF.
    double invC = 0;
    for (const auto& layer : layers) {
        if (!std::isfinite(layer.epsilonR) && !std::isfinite(layer.thicknessNm)) continue;
        if (!positive(layer.epsilonR) || !positive(layer.thicknessNm)) return noMetric;
        invC += layer.thicknessNm / (885.41878128 * layer.epsilonR);
    }
    return invC > 0 ? 1.0 / invC : noMetric;
}

double resolvedCi(const Geometry& g) {
    if (g.ciSource == "stack" || g.ciSource == "Stack" || (!positive(g.ci) && g.ciSource.empty()))
        return stackCi(g.layers);
    return positive(g.ci) ? g.ci : noMetric;
}

Spread spreadFor(std::string_view key) {
    if (key == "Ioff" || key == "Ion/Ioff") return Spread::gsd;
    const std::string_view ratio[] = {"mu_sat", "mu_lin", "mu0", "SS", "K", "Ion", "RcW", "Rsh"};
    return std::find(std::begin(ratio), std::end(ratio), key) != std::end(ratio) ? Spread::cov : Spread::none;
}
Summary summarize(std::string_view key, std::span<const double> values) {
    Summary s;
    const bool logSpread = spreadFor(key) == Spread::gsd;
    const bool ratioSpread = spreadFor(key) == Spread::cov;
    Vector<double> good;
    for (double v : values) {
        if (std::isfinite(v))
            good.push_back(v);
        else
            ++s.rejected;
    }
    s.n = good.size();
    if (!s.n) return s;
    s.mean = mean(good);
    if (s.n >= 2) {
        s.sd = sd(good);
        if (logSpread) s.gsd = gsd(good);
        if (ratioSpread && s.mean > 0) s.cov = 100 * s.sd / s.mean;
    }
    return s;
}
} // namespace px
