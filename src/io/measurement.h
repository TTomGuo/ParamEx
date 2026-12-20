#pragma once
#include "../core/model.h"
#include <string_view>

namespace px {
// Canonical extension shared by folder discovery and the measurement decoder. Empty means unsupported.
std::string_view measurementExtension(std::string_view filename);
double channelLengthFromPath(std::string_view path, bool allowNumericParent = false);
// On a fatal record error, only independently closed blocks can accompany the diagnostic.
Vector<Sweep> readMeasurement(std::string_view filename, std::string_view bytes, Text& error);
} // namespace px
