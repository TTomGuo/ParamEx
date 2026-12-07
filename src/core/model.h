#pragma once
#include <limits>
#include <map>
#include "core/types.h"

namespace px {
inline constexpr double missing = std::numeric_limits<double>::quiet_NaN();
enum class Role { VG, VD, ID, IG, IS, C, G, F, Unknown };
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
    bool nameVerified = true; // A lost acquisition identity makes later repeat ordinals uncertain.
    const Vector<double>* get(Role role) const {
        for (auto& column : columns) if (column.role == role) return &column.values;
        return nullptr;
    }
};
struct Geometry {
    double widthUm = missing, lengthUm = missing, ci = missing, areaCm2 = missing;
    double epsilonR = missing, thicknessNm = missing;
    Text ciSource;
};
struct Override {
    Text metric, branch;
    double xMin = missing, xMax = missing;
    Text reason;
    bool hasReason() const { return reason.find_first_not_of(" \t\r\n") != Text::npos; }
};
struct Point { double x, y; };
}
