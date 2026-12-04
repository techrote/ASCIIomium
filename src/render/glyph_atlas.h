#pragma once
#include <array>
#include <cstdint>
#include <vector>
#include "render/color_quantizer.h"

namespace asciiomium::render {
inline constexpr int kAtlasColumns = 4;
inline constexpr int kAtlasRows = 8;
inline constexpr int kAtlasSamples = kAtlasColumns * kAtlasRows;
inline constexpr std::size_t kMaxAtlasGlyphs = 128;

struct GlyphMask {
  char32_t glyph = U' ';
  std::array<std::uint8_t, kAtlasSamples> coverage{};
  friend bool operator==(const GlyphMask&, const GlyphMask&) = default;
};

// Detached font-coverage matcher; no OS, CEF, terminal, or font file dependency.
// Inputs are immutable sampled grayscale coverage masks. Only safe ASCII
// single-cell glyphs are admitted here; terminal font match is external.
class GlyphAtlas {
 public:
  explicit GlyphAtlas(std::vector<GlyphMask> masks);
  [[nodiscard]] const std::vector<GlyphMask>& masks() const noexcept { return masks_; }
  [[nodiscard]] const GlyphMask* Find(char32_t glyph) const noexcept;
  [[nodiscard]] std::uint64_t fingerprint() const noexcept;
  [[nodiscard]] TerminalCell Fit(const std::array<Rgb8, kAtlasSamples>& samples,
                                 const ColorQuantizer& quantizer) const noexcept;
 private:
  struct Stats { double mean = 0, variance = 0; };
  std::vector<GlyphMask> masks_;
  std::vector<Stats> stats_;
};

[[nodiscard]] Rgb8 BlendCoverage(Rgb8 fg, Rgb8 bg, std::uint8_t mask) noexcept;
}  // namespace asciiomium::render
