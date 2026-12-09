#pragma once

#include <optional>
#include <string_view>

#include "geometry/viewport_transform.h"
#include "render/adaptive_glyphs.h"
#include "render/color_quantizer.h"
#include "render/glyph_atlas.h"
#include "render/render_types.h"

namespace asciiomium::render {

inline constexpr char32_t kUpperHalfBlock = U'\u2580';

enum class SamplingFilter {
  Nearest,
  BoxAverage,
  LinearBox,
};

// Compatibility alias: geometry owns fit policy so rendering and later input
// consume the same definition rather than inventing parallel viewport models.
using FitMode = asciiomium::geometry::FitMode;

struct RenderTarget {
  int columns = 0;
  int rows = 0;
};

struct RenderConfig {
  SamplingFilter filter = SamplingFilter::BoxAverage;
  FitMode fit_mode = FitMode::Stretch;
  Rgb8 alpha_background{0, 0, 0};

  // Terminal cell width / cell height. The convenience RenderTarget overload
  // uses this to construct a ViewportTransform. The authoritative-transform
  // overload uses geometry already frozen in the supplied transform.
  double cell_aspect = 0.5;

  // Null means identity/true-colour. Indexed modes keep their palette index in
  // TerminalColor while 512/1024 remain quantised RGB values.
  const ColorQuantizer* quantizer = nullptr;
  const GlyphAtlas* atlas = nullptr;  // required only by GlyphMode::Atlas
  unsigned dither_strength = 0;      // 0..32, ordered encoded-RGB offset
  // Null selects the explicitly uncalibrated geometric-block fallback.
  const AdaptiveGlyphAtlas* adaptive_atlas = nullptr;
  unsigned adaptive_quality = 1;     // 0..2, bounded candidate search
  // Internal qualification seam, not a production UI/profile option. Uses
  // the same candidates with full per-pixel scoring and no pruning shortcut.
  bool adaptive_reference = false;
};

// Optional pixel-derived glyph encoders. HalfBlock always delegates to the
// existing reference renderer. Quadrant and Braille use ideal binary coverage
// masks, not an assumed Windows Terminal font atlas.
enum class GlyphMode {
  HalfBlock, Quadrant, Braille, Atlas,
  AdaptiveUi, AdaptiveDetail, AdaptiveMotion,
};

[[nodiscard]] std::string_view GlyphModeName(GlyphMode mode) noexcept;
[[nodiscard]] bool TryParseGlyphMode(std::string_view text, GlyphMode* mode) noexcept;
[[nodiscard]] bool IsAdaptiveGlyphMode(GlyphMode mode) noexcept;
[[nodiscard]] AdaptiveStyle AdaptiveStyleForMode(GlyphMode mode) noexcept;

// Row-major mask of foreground subregions in an ideal 2x2 or 2x4 lattice.
// Returns -1 for a glyph not represented by this lattice.
[[nodiscard]] int DecodeSpatialGlyph(char32_t glyph, GlyphMode mode) noexcept;

[[nodiscard]] TerminalFrame RenderGlyphs(
    ImageView source, const asciiomium::geometry::ViewportTransform& transform,
    GlyphMode mode, const RenderConfig& config = {});

// Detached, opt-in exact source-difference renderer. Compare the *composited*
// source snapshot with the last rendered snapshot, not the most recent CEF
// dirty rectangle list: intermediate paints can be coalesced. Cache the pure
// renderer output only, never a terminal overlay or presumed console state.
struct IncrementalRenderStats {
  std::uint64_t sampled_cells = 0;
  std::uint64_t reused_cells = 0;
  std::uint64_t inspected_tiles = 0;
  std::uint64_t changed_tiles = 0;
  bool full_render = false;
};

class IncrementalGlyphRenderer {
 public:
  static constexpr std::size_t kMaxSourceBytes = 32u * 1024u * 1024u;
  static constexpr std::size_t kMaxCachedCells = 250'000;
  [[nodiscard]] TerminalFrame Render(
      ImageView source, const asciiomium::geometry::ViewportTransform& transform,
      GlyphMode mode, const RenderConfig& config = {});
  [[nodiscard]] const IncrementalRenderStats& stats() const noexcept { return stats_; }
  void Reset() noexcept;

 private:
  std::vector<std::uint8_t> previous_source_;
  TerminalFrame previous_frame_;
  std::optional<asciiomium::geometry::ViewportTransform> transform_;
  PixelFormat format_ = PixelFormat::RGBA8;
  GlyphMode mode_ = GlyphMode::HalfBlock;
  ColorMode colors_ = ColorMode::TrueColor;
  SamplingFilter filter_ = SamplingFilter::BoxAverage;
  Rgb8 background_{};
  unsigned dither_strength_ = 0;
  unsigned adaptive_quality_ = 1;
  bool adaptive_reference_ = false;
  bool perceptual_ = false;
  std::vector<GlyphMask> atlas_masks_;
  std::vector<GlyphMask> adaptive_masks_;
  IncrementalRenderStats stats_{};
};

// Convenience/reference path used by offline tools and older tests. Geometry is
// still computed by the shared ViewportTransform implementation.
[[nodiscard]] TerminalFrame RenderHalfBlock(ImageView source,
                                            RenderTarget target,
                                            const RenderConfig& config = {});

// Authoritative live/input-aligned path. The transform fixes terminal geometry,
// browser viewport, fit policy and cell aspect for the whole frame.
[[nodiscard]] TerminalFrame RenderHalfBlock(
    ImageView source,
    const asciiomium::geometry::ViewportTransform& transform,
    const RenderConfig& config = {});

}  // namespace asciiomium::render
