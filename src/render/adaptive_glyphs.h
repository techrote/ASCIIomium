#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "render/glyph_atlas.h"

namespace asciiomium::render {

// Versioned, opt-in cell-local encoders, without a neighbour or frame-history
// dependency. Scrolling cannot carry ink from an earlier terminal cell.
enum class AdaptiveStyle { Ui, Detail, Motion };
enum class AdaptiveGlyphFamily { Unsupported, Flat, Block, Braille, Printable };
inline constexpr std::size_t kMaxAdaptiveGlyphs = 384;
inline constexpr std::size_t kMaxAdaptiveCandidates = 128;

struct AdaptiveCandidateBudget {
  unsigned blocks = 0, braille = 0, printable = 0;
  [[nodiscard]] constexpr unsigned total() const noexcept { return blocks + braille + printable; }
};
// Quality is 0..2. The detached matcher clamps larger values to 2; public
// renderer configuration rejects them before any cache publication.
[[nodiscard]] AdaptiveCandidateBudget AdaptiveBudget(AdaptiveStyle style, unsigned quality) noexcept;
[[nodiscard]] AdaptiveGlyphFamily AdaptiveFamily(char32_t glyph) noexcept;
[[nodiscard]] bool IsAdaptiveSingleCellGlyph(char32_t glyph) noexcept;

struct AdaptiveFitStats {
  unsigned candidate_masks = 0, scored_masks = 0;
  unsigned block_candidates = 0, braille_candidates = 0, printable_candidates = 0;
  unsigned lower_bound_rejections = 0;
  bool flat_early_out = false;
};

// Detached immutable grayscale calibration, not a presumed terminal font.
// Only ASCII, explicit geometric blocks and Braille are admitted. Font/width
// checks belong to capture. Fit allocates nothing and retains no history.
class AdaptiveGlyphAtlas {
 public:
  explicit AdaptiveGlyphAtlas(std::vector<GlyphMask> masks);
  [[nodiscard]] const std::vector<GlyphMask>& masks() const noexcept { return masks_; }
  [[nodiscard]] const GlyphMask* Find(char32_t glyph) const noexcept;
  [[nodiscard]] std::uint64_t fingerprint() const noexcept;
  [[nodiscard]] TerminalCell Fit(const std::array<Rgb8, kAtlasSamples>& samples,
      const ColorQuantizer& quantizer, AdaptiveStyle style, unsigned quality = 1,
      AdaptiveFitStats* stats = nullptr) const noexcept;
  // Full per-pixel scoring oracle with no lower-bound pruning or score-prefix
  // exits. Candidate order, quality and original endpoint enumeration match.
  [[nodiscard]] TerminalCell FitReference(const std::array<Rgb8, kAtlasSamples>& samples,
      const ColorQuantizer& quantizer, AdaptiveStyle style, unsigned quality = 1,
      AdaptiveFitStats* stats = nullptr) const noexcept;
 private:
  struct MaskStats {
    std::array<double, kAtlasSamples> alpha{};
    std::array<double, 8> coarse{};
    double sum = 0, square = 0, coarse_variance = 0;
    unsigned transitions = 0;
  };
  [[nodiscard]] std::size_t Index(char32_t glyph) const noexcept;
  [[nodiscard]] TerminalCell FitImpl(const std::array<Rgb8, kAtlasSamples>& samples,
      const ColorQuantizer& quantizer, AdaptiveStyle style, unsigned quality,
      AdaptiveFitStats* stats, bool optimized) const noexcept;
  std::vector<GlyphMask> masks_;
  std::vector<MaskStats> stats_;
  std::array<std::int16_t, 383> indices_{}; // 95 ASCII + 32 block + 256 Braille
  std::vector<std::size_t> printable_;
};

// Explicit font-unknown fallback: geometric fractional/quadrant blocks only.
// It contains neither invented ASCII masks nor solid "Braille subpixels".
[[nodiscard]] const AdaptiveGlyphAtlas& AdaptiveFallbackAtlas();

}  // namespace asciiomium::render
