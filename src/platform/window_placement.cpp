#include "window_placement.h"
#include "core/json.h"
#include "files.h"
#include <algorithm>
#include <cmath>

namespace px {
POINT minimumTrack(RECT work, POINT target) {
    return {std::min(target.x, work.right - work.left), std::min(target.y, work.bottom - work.top)};
}

WindowPlacement placeWindow(RECT work, UINT dpi, POINT target, const std::optional<WindowPlacement>& saved) {
    const auto minimum = minimumTrack(work, target);
    const long width = work.right - work.left, height = work.bottom - work.top;
    const double scale = dpi / 96.;
    RECT bounds{};
    auto axis = [&](long start, long extent, long low, long cap, long& a, long& b) {
        const double desired = saved ? (double(b) - a) * dpi / saved->dpi : std::min(.8 * extent, cap * scale);
        const long size = std::lround(std::clamp(desired, double(low), double(extent)));
        a = saved ? std::clamp(a, start, start + extent - size) : start + (extent - size) / 2;
        b = a + size;
    };
    if (saved) bounds = saved->normal;
    axis(work.left, width, minimum.x, 1600, bounds.left, bounds.right);
    axis(work.top, height, minimum.y, 980, bounds.top, bounds.bottom);
    return {bounds, dpi, saved ? saved->maximized : width < 1120 * scale || height < 720 * scale};
}

std::optional<WindowPlacement> loadPlacement(const Text& file) {
    if (file.empty()) return {};
    Text error;
    const auto bytes = readBytes(file, error);
    if (!error.empty() || bytes.size() > 1024) return {};
    const auto root = parseJson(bytes, error);
    const auto* maximized = root.find("maximized");
    if (!error.empty() || !maximized || (maximized->kind != Json::True && maximized->kind != Json::False))
        return {};
    auto integer = [&](const char* key, long& value) {
        const auto* n = root.find(key);
        if (!n || n->kind != Json::Number || std::abs(n->scalar) > 10000000 || n->scalar != std::trunc(n->scalar))
            return false;
        value = long(n->scalar);
        return true;
    };
    RECT r{};
    long dpi = 0;
    if (!integer("left", r.left) || !integer("top", r.top) || !integer("right", r.right) ||
        !integer("bottom", r.bottom) || r.right <= r.left || r.bottom <= r.top || !integer("dpi", dpi) ||
        dpi < 48 || dpi > 960)
        return {};
    return WindowPlacement{r, UINT(dpi), maximized->kind == Json::True};
}

void savePlacement(const Text& file, const WindowPlacement& placement) {
    if (file.empty()) return;
    Text error;
    if (!makeDirectories(parentPath(file), error)) return;
    const auto& r = placement.normal;
    const Text json = "{\"left\":" + std::to_string(r.left) + ",\"top\":" + std::to_string(r.top) +
                      ",\"right\":" + std::to_string(r.right) + ",\"bottom\":" + std::to_string(r.bottom) +
                      ",\"dpi\":" + std::to_string(placement.dpi) +
                      ",\"maximized\":" + (placement.maximized ? "true}" : "false}");
    writeBytes(file, json, error);
}
} // namespace px
