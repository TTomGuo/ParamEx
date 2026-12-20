#include "numeric.h"
#include <algorithm>
#include <charconv>
#include <clocale>
#include <cmath>
#include <cstdio>

namespace px {
bool parseNumber(std::string_view text, double& value) {
    text = trimWhitespace(text);
    if (text.empty()) return false;
    if (text.front() == '+') {
        text.remove_prefix(1);
        if (text.empty() || (text.front() != '.' && (text.front() < '0' || text.front() > '9'))) return false;
    }
    double parsed;
    auto end = text.data() + text.size();
    auto result = std::from_chars(text.data(), end, parsed);
    if (result.ec != std::errc{} || result.ptr != end || !std::isfinite(parsed)) return false;
    value = parsed;
    return true;
}

namespace {
// The inbox UCRT owns the precision tables. Pin its decimal separator even
// when a host changes LC_NUMERIC, without changing the caller's locale.
static const _locale_t decimalLocale = _create_locale(LC_NUMERIC, "C");

bool canShorten(std::string_view text, double value) {
    if (std::fpclassify(value) == FP_SUBNORMAL) return true;
    if (text.size() < 16) return false;
    int count = 0, tail = 0;
    for (char c : text) {
        if (c == 'e') break;
        if (c == '-' || c == '.' || (!count && c == '0')) continue;
        if (++count > 15) tail = 10 * tail + (c - '0');
    }
    // Half an ulp of a normal double is at most 2^-53 relative. At 17
    // digits that allows at most 12 last-place units around a 15-digit value.
    if (count == 16) tail *= 10;
    return count > 15 && (tail <= 12 || tail >= 88);
}
} // namespace

Text formatNumber(double value, int precision, NumberStyle style) {
    if (!std::isfinite(value)) return {};
    char buf[336]; // Fixed format can require 309 integer digits plus sign and fraction.
    if (!decimalLocale) return {};
    const char* format = style == NumberStyle::fixed ? "%.*f" : style == NumberStyle::padded ? "%#.*g" : "%.*g";
    int n = _snprintf_s_l(buf, sizeof buf, _TRUNCATE, format, decimalLocale, precision, value);
    if (n <= 0) return {};
    if (buf[n - 1] == '.') --n;
    return Text(buf, size_t(n));
}

Text number(double value) {
    // Counts, indices, integer voltages and geometry round-trip directly.
    if (std::abs(value) < 1e15 && value == std::trunc(value))
        return value == 0 && std::signbit(value) ? "-0" : std::to_string(static_cast<long long>(value));
    auto text = formatNumber(value, 17);
    if (!canShorten(text, value)) return text;
    auto shorter = formatNumber(value, 15);
    double parsed;
    if (parseNumber(shorter, parsed) && parsed == value) return shorter;
    return text;
}

void appendNumber(Text& out, double value, Text& error) {
    if (!error.empty()) return;
    const auto text = number(value);
    if (text.empty())
        error = std::isfinite(value) ? "number conversion failed" : "non-finite number";
    else
        out += text;
}

namespace {
double centeredSlope(std::span<const Point> points, Point center) {
    const auto [x0, y0] = center;
    double xx = 0, xy = 0;
    for (auto [x, y] : points) {
        xx += (x - x0) * (x - x0);
        xy += (x - x0) * (y - y0);
    }
    return xx > 0 ? xy / xx : missing;
}

Fit centeredFit(std::span<const Point> points, Point center, bool origin) {
    Fit fit;
    const auto [x0, y0] = center;
    fit.slope = centeredSlope(points, center);
    if (std::isnan(fit.slope)) return fit;
    fit.intercept = y0 - fit.slope * x0;
    double yy = 0, rss = 0;
    for (auto [x, y] : points) {
        yy += (y - y0) * (y - y0);
        double residual = (y - y0) - fit.slope * (x - x0);
        rss += residual * residual;
    }
    if (yy > 0) fit.r2 = 1 - rss / yy;
    auto parameters = origin ? 1u : 2u;
    if (points.size() > parameters) fit.variance = rss / (points.size() - parameters);
    return fit;
}
} // namespace

bool RegressionPrefix::grow(std::span<const Point> points) {
    if (!data) data = points.data();
    if (points.data() != data || points.size() < count) return false;
    for (auto [x, y] : points.subspan(count)) {
        if (!std::isfinite(x) || !std::isfinite(y)) return false;
        ++count;
        center.x += (x - center.x) / count;
        center.y += (y - center.y) / count;
    }
    return count >= 2;
}

Fit RegressionPrefix::extend(std::span<const Point> points) {
    return grow(points) ? centeredFit(points, center, false) : Fit{};
}

double RegressionPrefix::extendSlope(std::span<const Point> points) {
    return grow(points) ? centeredSlope(points, center) : missing;
}

Fit regress(std::span<const Point> points, bool origin) {
    if (!origin) return RegressionPrefix{}.extend(points);
    if (points.size() < 2) return {};
    for (auto [x, y] : points)
        if (!std::isfinite(x) || !std::isfinite(y)) return {};
    return centeredFit(points, {}, true);
}

double quantile(Vector<double> values, double fraction) {
    if (values.empty() || !(fraction >= 0 && fraction <= 1)) return missing;
    for (double value : values)
        if (!std::isfinite(value)) return missing;
    std::ranges::sort(values);
    double idx = fraction * (values.size() - 1);
    size_t i = static_cast<size_t>(idx);
    return std::lerp(values[i], values[static_cast<size_t>(std::ceil(idx))], idx - i);
}

double mean(std::span<const double> values) {
    double average = 0;
    size_t n = 0;
    for (double value : values) average += (value - average) / ++n;
    return n ? average : missing;
}
double sd(std::span<const double> values) {
    if (values.size() < 2) return missing;
    double average = mean(values), sum = 0;
    for (double value : values) sum += (value - average) * (value - average);
    return std::sqrt(sum / (values.size() - 1));
}
double gsd(std::span<const double> values) {
    Vector<double> logs;
    for (double value : values) {
        if (!(value > 0)) return missing;
        logs.push_back(std::log(value));
    }
    return std::exp(sd(logs));
}
} // namespace px
