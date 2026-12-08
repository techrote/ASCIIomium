#pragma once
#include <string>
#include <string_view>
#include "render/adaptive_glyphs.h"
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

struct WindowsAdaptiveGlyphAtlas {
  render::AdaptiveGlyphAtlas atlas;
  std::string face;
  int pixel_width = 0, pixel_height = 0;
  unsigned requested_glyphs = 0, missing_glyphs = 0, rejected_width_glyphs = 0;
};
// Only glyphs present in the explicitly selected font with the exact cell
// advance are captured. Omissions are counted, not replaced by ideal masks.
// GDI measurement does not establish identical Windows Terminal rendering.
[[nodiscard]] WindowsAdaptiveGlyphAtlas CaptureWindowsAdaptiveGlyphAtlas(std::string_view face);
}  // namespace asciiomium
