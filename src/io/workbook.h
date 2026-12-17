#pragma once
#include "core/types.h"
#include <string_view>
#include <variant>

namespace px {
using Cell = std::variant<std::monostate, Text, double>;
using Grid = Vector<Vector<Cell>>;
template <class T> struct Worksheet {
    Text name;
    Vector<Vector<T>> rows;
};
using Sheet = Worksheet<Cell>;
Vector<Sheet> readWorkbook(std::string_view bytes, Text& error);
// Measurement headers and SETUP units determine how to interpret each stored decimal.
Vector<Worksheet<Text>> readMeasurementRows(std::string_view bytes, Text& error);
Text escapeXml(std::string_view text, Text& error);
Text writeCsv(const Grid& rows, Text& error);
Text writeWorkbook(const Vector<Sheet>& sheets, Text& error);
} // namespace px
