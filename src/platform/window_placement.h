#pragma once
#include "core/types.h"
#include <windows.h>
#include <optional>

namespace px {
// Outer bounds in physical screen pixels, including the resize frame.
struct WindowPlacement {
    RECT normal;
    UINT dpi;
    bool maximized;
};
POINT minimumTrack(RECT work, POINT target);
WindowPlacement placeWindow(RECT work, UINT dpi, POINT target, const std::optional<WindowPlacement>& saved);
std::optional<WindowPlacement> loadPlacement(const Text& file);
void savePlacement(const Text& file, const WindowPlacement& placement);
} // namespace px
