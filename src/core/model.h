#pragma once
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include "core/types.h"

namespace px {
inline constexpr double missing = std::numeric_limits<double>::quiet_NaN();
enum class Role { VG, VD, ID, IG, IS, Unknown };
struct Column {
    Role role = Role::Unknown;
    Text label;
    Vector<double> values;
};
struct Sweep {
    // Present, but not a usable setpoint. Unlike an absent key this blocks fallback.
    static constexpr char conflictingBias[] = "Conflicting declarations";
    Text name;
    Vector<Column> columns;
    std::map<Text, Text> meta;
    Vector<Text> diagnostics;
    const Vector<double>* get(Role role) const {
        for (auto& column : columns)
            if (column.role == role) return &column.values;
        return nullptr;
    }
};
struct DielectricLayer {
    double epsilonR = missing, thicknessNm = missing;
    Text label{};
    bool blank() const { return !std::isfinite(epsilonR) && !std::isfinite(thicknessNm) && label.empty(); }
};
enum class Regime : uint8_t { auto_, sat, lin };
struct Geometry {
    double widthUm = missing, lengthUm = missing, ci = missing;
    Vector<DielectricLayer> layers;
    Text ciSource;
    Regime regime = Regime::auto_;
};
struct Override {
    Text metric, branch;
    double xMin = missing, xMax = missing;
    bool validBounds() const { return std::isfinite(xMin) && std::isfinite(xMax) && xMin < xMax; }
    bool valid() const {
        const bool fit =
            metric == "VT" || metric == "SS" || metric == "gds" || metric == "g_ohmic" || metric == "TLM";
        return fit && branch.find_first_not_of(" \t\r\n") != Text::npos && validBounds();
    }
};
struct Point {
    double x, y;
};
} // namespace px
