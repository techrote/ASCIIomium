#pragma once
#include <string>
#include <string_view>
#include "render/glyph_atlas.h"

namespace asciiomium {
struct WindowsGlyphAtlas {
  render::GlyphAtlas atlas;
  std::string face;
  int pixel_width=0, pixel_height=0;
};
// Read-only rasterization of installed fixed-pitch ASCII glyphs.
// Fail rather than silently substitute another font.
[[nodiscard]] WindowsGlyphAtlas CaptureWindowsGlyphAtlas(std::string_view face);
}  // namespace asciiomium
