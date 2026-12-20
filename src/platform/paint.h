#pragma once
#include "core/model.h"
#include <cstdint>
#include <span>
#include <memory>

struct ID2D1RenderTarget;
namespace px {
class DirectWriteMeasurer;
struct GlyphPlacement {
    int16_t x, y;
    uint16_t glyph;
};
// UI coordinates and sizes are DIPs. Colors are opaque RGB or AARRGGBB with A > 0.
enum class Elevation { control, panel, modal };
class Painter {
public:
    explicit Painter(DirectWriteMeasurer&);
    ~Painter();
    const Text& error() const;
    long attach(ID2D1RenderTarget*, bool screen = false);
    bool onePixelPerDip() const;
    bool backdrop(void* scene, uint64_t revision, void (*draw)(Painter&, void*));
    void fill(float x, float y, float w, float h, uint32_t color, float radius = 0);
    void shadow(float x, float y, float w, float h, float radius, uint32_t tint, Elevation);
    void stroke(float x, float y, float w, float h, uint32_t color, float thickness = 1, float radius = 0,
                bool dashed = false);
    void line(float x1, float y1, float x2, float y2, uint32_t color, float thickness = 1);
    void path(std::span<const Point>, uint32_t color, float width, bool dashed);
    // Paths and offsets must be immutable static tables. Placements may change between draws.
    void glyphs(float x, float y, float scale, uint32_t color, std::span<const uint8_t> paths,
                std::span<const uint16_t> offsets, std::span<const GlyphPlacement> placements);
    void dot(float x, float y, float radius, uint32_t color);
    void tftMark(float x, float y, float size, uint32_t ink, uint32_t signal);
    // Inline _{...} and ^{...} set scripts. Alignment is left (0), center (1), or right (2).
    void text(float x, float y, float w, float h, std::string_view value, float size, uint32_t color,
              bool bold = false, int align = 0);
    void verticalText(float x, float y, float w, float h, std::string_view value, float size, uint32_t color,
                      bool bold = false, bool clockwise = false);
    void clip(float x, float y, float w, float h);
    void unclip();

private:
    struct Resources;
    std::unique_ptr<Resources> data;
};
using PaintFn = void (*)(Painter&, float widthDip, float heightDip, void* context);
} // namespace px
