#pragma once
#include "model.h"
#include <span>
#include <string_view>

namespace px {
inline std::string_view trimWhitespace(std::string_view s) {
    auto space = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!s.empty() && space(s.front())) s.remove_prefix(1);
    while (!s.empty() && space(s.back())) s.remove_suffix(1);
    return s;
}
bool parseNumber(std::string_view text, double& value);
Text number(double value);
void appendNumber(Text& out, double value, Text& error);
enum class NumberStyle { general, padded, fixed };
Text formatNumber(double value, int precision, NumberStyle style = NumberStyle::general);
struct Fit {
    double slope = missing, intercept = missing, r2 = missing, variance = missing;
};
// A sequence of growing prefixes of the same finite run. Preserve the
// one-shot mean's summation order even for large, offset coordinates.
struct RegressionPrefix {
    Fit extend(std::span<const Point> points);
    double extendSlope(std::span<const Point> points);

private:
    bool grow(std::span<const Point> points);
    const Point* data = nullptr;
    Point center{};
    size_t count = 0;
};
Fit regress(std::span<const Point> points, bool origin = false);
double quantile(Vector<double> values, double fraction);
double mean(std::span<const double> values);
double sd(std::span<const double> values);
double gsd(std::span<const double> values);
} // namespace px
