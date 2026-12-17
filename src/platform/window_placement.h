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
// work is the target monitor's rcWork. target is the desired outer minimum in physical pixels.
// Restores scale the saved extent by DPI, then clamp both axes to this work area.
POINT minimumTrack(RECT work, POINT target);
WindowPlacement placeWindow(RECT work, UINT dpi, POINT target, const std::optional<WindowPlacement>& saved);
// An empty path disables persistence. Missing or invalid preferences use the first-launch policy.
std::optional<WindowPlacement> loadPlacement(const Text& file);
void savePlacement(const Text& file, const WindowPlacement& placement);
} // namespace px
