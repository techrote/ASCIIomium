#include "render/halfblock_renderer.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <vector>

namespace asciiomium::render {
namespace {

[[nodiscard]] Rgba8 ReadPixel(ImageView image, int x, int y) noexcept {
  const auto* pixel = image.data +
                      static_cast<std::size_t>(y) * image.stride_bytes +
                      static_cast<std::size_t>(x) * 4u;
  if (image.format == PixelFormat::BGRA8) {
    return Rgba8{pixel[2], pixel[1], pixel[0], pixel[3]};
  }
  return Rgba8{pixel[0], pixel[1], pixel[2], pixel[3]};
}

[[nodiscard]] std::uint8_t CompositeChannel(std::uint8_t source,
                                             std::uint8_t alpha,
                                             std::uint8_t background) noexcept {
  const unsigned a = alpha;
  const unsigned inverse = 255u - a;
  const unsigned value = static_cast<unsigned>(source) * a +
                         static_cast<unsigned>(background) * inverse;
  return static_cast<std::uint8_t>((value + 127u) / 255u);
}

[[nodiscard]] Rgb8 Composite(Rgba8 source, Rgb8 background) noexcept {
  if (source.a == 255) {
    return Rgb8{source.r, source.g, source.b};
  }
  if (source.a == 0) {
    return background;
  }
  return Rgb8{CompositeChannel(source.r, source.a, background.r),
              CompositeChannel(source.g, source.a, background.g),
              CompositeChannel(source.b, source.a, background.b)};
}

[[nodiscard]] Rgb8 NearestSample(
    ImageView source,
    const asciiomium::geometry::RectD& content,
    int sample_x,
    int sample_y,
    Rgb8 background) noexcept {
  const double x = static_cast<double>(sample_x) + 0.5;
  const double y = static_cast<double>(sample_y) + 0.5;
  if (!content.Contains(x, y)) {
    return background;
  }

  const double u = (x - content.x) / content.width;
  const double v = (y - content.y) / content.height;
  const int source_x = std::clamp(
      static_cast<int>(std::floor(u * static_cast<double>(source.width))),
      0, source.width - 1);
  const int source_y = std::clamp(
      static_cast<int>(std::floor(v * static_cast<double>(source.height))),
      0, source.height - 1);
  return Composite(ReadPixel(source, source_x, source_y), background);
}

const std::array<double, 256>& LinearTable() {
  static const auto table = [] {
    std::array<double, 256> v{};
    for (std::size_t i = 0; i < v.size(); ++i) {
      const double s = static_cast<double>(i) / 255.0;
      v[i] = s <= 0.04045 ? s / 12.92 : std::pow((s + 0.055) / 1.055, 2.4);
    }
    return v;
  }();
  return table;
}
std::uint8_t EncodeLinear(double value) noexcept {
  const double v = std::clamp(value, 0.0, 1.0);
  const double s = v <= 0.0031308 ? 12.92 * v : 1.055 * std::pow(v, 1.0 / 2.4) - 0.055;
  return static_cast<std::uint8_t>(std::clamp(std::lround(s * 255.0), 0l, 255l));
}

[[nodiscard]] Rgb8 BoxSample(
    ImageView source,
    const asciiomium::geometry::RectD& content,
    int sample_x,
    int sample_y,
    Rgb8 background, bool linear = false) noexcept {
  const double output_x0 = static_cast<double>(sample_x);
  const double output_y0 = static_cast<double>(sample_y);
  const double output_x1 = output_x0 + 1.0;
  const double output_y1 = output_y0 + 1.0;

  const double ix0 = std::max(output_x0, content.x);
  const double iy0 = std::max(output_y0, content.y);
  const double ix1 = std::min(output_x1, content.x + content.width);
  const double iy1 = std::min(output_y1, content.y + content.height);
  if (ix1 <= ix0 || iy1 <= iy0) {
    return background;
  }

  const double image_fraction =
      std::clamp((ix1 - ix0) * (iy1 - iy0), 0.0, 1.0);

  const double sx0 =
      ((ix0 - content.x) / content.width) * static_cast<double>(source.width);
  const double sy0 =
      ((iy0 - content.y) / content.height) * static_cast<double>(source.height);
  const double sx1 =
      ((ix1 - content.x) / content.width) * static_cast<double>(source.width);
  const double sy1 =
      ((iy1 - content.y) / content.height) * static_cast<double>(source.height);

  const int first_x = std::clamp(static_cast<int>(std::floor(sx0)), 0,
                                 source.width - 1);
  const int last_x = std::clamp(static_cast<int>(std::ceil(sx1)) - 1, 0,
                                source.width - 1);
  const int first_y = std::clamp(static_cast<int>(std::floor(sy0)), 0,
                                 source.height - 1);
  const int last_y = std::clamp(static_cast<int>(std::ceil(sy1)) - 1, 0,
                                source.height - 1);

  double red = 0.0;
  double green = 0.0;
  double blue = 0.0;
  double total_weight = 0.0;

  for (int y = first_y; y <= last_y; ++y) {
    const double overlap_y =
        std::max(0.0, std::min(sy1, static_cast<double>(y + 1)) -
                          std::max(sy0, static_cast<double>(y)));
    for (int x = first_x; x <= last_x; ++x) {
      const double overlap_x =
          std::max(0.0, std::min(sx1, static_cast<double>(x + 1)) -
                            std::max(sx0, static_cast<double>(x)));
      const double weight = overlap_x * overlap_y;
      if (weight <= 0.0) {
        continue;
      }

      const auto raw = ReadPixel(source, x, y);
      if (linear) {
        const auto& lut = LinearTable();
        const double a = raw.a / 255.0;
        red += (lut[raw.r]*a + lut[background.r]*(1-a)) * weight;
        green += (lut[raw.g]*a + lut[background.g]*(1-a)) * weight;
        blue += (lut[raw.b]*a + lut[background.b]*(1-a)) * weight;
      } else {
        const Rgb8 pixel = Composite(raw, background);
        red += static_cast<double>(pixel.r) * weight;
        green += static_cast<double>(pixel.g) * weight;
        blue += static_cast<double>(pixel.b) * weight;
      }
      total_weight += weight;
    }
  }

  if (total_weight <= 0.0) {
    return background;
  }

  const double image_red = red / total_weight;
  const double image_green = green / total_weight;
  const double image_blue = blue / total_weight;
  const double background_fraction = 1.0 - image_fraction;
  if (linear) {
    const auto& lut = LinearTable();
    return {EncodeLinear(image_red*image_fraction + lut[background.r]*background_fraction),
            EncodeLinear(image_green*image_fraction + lut[background.g]*background_fraction),
            EncodeLinear(image_blue*image_fraction + lut[background.b]*background_fraction)};
  }

  const auto channel = [image_fraction, background_fraction](double image,
                                                              std::uint8_t bg) {
    return static_cast<std::uint8_t>(std::clamp(
        std::lround(image * image_fraction +
                    static_cast<double>(bg) * background_fraction),
        0l, 255l));
  };

  return Rgb8{channel(image_red, background.r),
              channel(image_green, background.g),
              channel(image_blue, background.b)};
}

[[nodiscard]] Rgb8 Sample(
    ImageView source,
    const asciiomium::geometry::RectD& content,
    int sample_x,
    int sample_y,
    const RenderConfig& config) noexcept {
  auto value = config.filter == SamplingFilter::Nearest
      ? NearestSample(source, content, sample_x, sample_y, config.alpha_background)
      : BoxSample(source, content, sample_x, sample_y, config.alpha_background,
                  config.filter == SamplingFilter::LinearBox);
  // Fixed spatial Bayer pattern; no random or frame-dependent state.
  // Apply only inside the content and only when colour is quantised.
  if (config.dither_strength && config.quantizer &&
      config.quantizer->mode() != ColorMode::TrueColor &&
      content.Contains(sample_x + 0.5, sample_y + 0.5)) {
    constexpr int bayer[4][4]{{0,8,2,10},{12,4,14,6},{3,11,1,9},{15,7,13,5}};
    const int offset = (2*bayer[sample_y & 3][sample_x & 3] - 15) *
                       static_cast<int>(std::min(config.dither_strength, 32u)) / 15;
    const auto shift = [offset](std::uint8_t v) {
      return static_cast<std::uint8_t>(std::clamp(int(v) + offset, 0, 255));
    };
    value = {shift(value.r), shift(value.g), shift(value.b)};
  }
  return value;
}

[[nodiscard]] std::size_t CheckedCellCount(RenderTarget target) {
  const auto columns = static_cast<std::size_t>(target.columns);
  const auto rows = static_cast<std::size_t>(target.rows);
  if (rows != 0 && columns > std::numeric_limits<std::size_t>::max() / rows) {
    throw std::overflow_error("terminal target dimensions overflow cell count");
  }
  return columns * rows;
}

}  // namespace

TerminalFrame RenderHalfBlock(ImageView source,
                              RenderTarget target,
                              const RenderConfig& config) {
  if (!source.valid()) {
    throw std::invalid_argument("RenderHalfBlock requires a valid image view");
  }

  asciiomium::geometry::ViewportConfig viewport_config;
  viewport_config.terminal_columns = target.columns;
  viewport_config.terminal_rows = target.rows;
  viewport_config.browser_width = source.width;
  viewport_config.browser_height = source.height;
  viewport_config.cell_aspect = config.cell_aspect;
  viewport_config.fit_mode = config.fit_mode;
  const auto transform =
      asciiomium::geometry::ViewportTransform::Create(viewport_config);
  return RenderHalfBlock(source, transform, config);
}

TerminalFrame RenderHalfBlock(
    ImageView source,
    const asciiomium::geometry::ViewportTransform& transform,
    const RenderConfig& config) {
  if (!source.valid()) {
    throw std::invalid_argument("RenderHalfBlock requires a valid image view");
  }
  if (source.width != transform.browser_width() ||
      source.height != transform.browser_height()) {
    throw std::invalid_argument(
        "source dimensions do not match authoritative browser viewport");
  }

  const RenderTarget target{transform.terminal_columns(),
                            transform.terminal_rows()};
  const auto& content = transform.content_sample_rect();

  static const ModeQuantizer kTrueColor(ColorMode::TrueColor);
  const ColorQuantizer& quantizer =
      config.quantizer == nullptr ? static_cast<const ColorQuantizer&>(kTrueColor)
                                  : *config.quantizer;
  const TerminalColor empty_upper = quantizer.Quantize(config.alpha_background);
  const TerminalColor empty_lower = quantizer.Quantize(config.alpha_background);

  std::vector<TerminalCell> cells;
  cells.reserve(CheckedCellCount(target));

  for (int row = 0; row < target.rows; ++row) {
    if (row < transform.reserved_rows()) {
      for (int column = 0; column < target.columns; ++column) {
        cells.push_back(
            TerminalCell{kUpperHalfBlock, empty_upper, empty_lower});
      }
      continue;
    }

    const int content_row = row - transform.reserved_rows();
    const int upper_sample_y = content_row * 2;
    const int lower_sample_y = upper_sample_y + 1;
    for (int column = 0; column < target.columns; ++column) {
      const TerminalColor upper = quantizer.Quantize(
          Sample(source, content, column, upper_sample_y, config));
      const TerminalColor lower = quantizer.Quantize(
          Sample(source, content, column, lower_sample_y, config));
      cells.push_back(TerminalCell{kUpperHalfBlock, upper, lower});
    }
  }

  return TerminalFrame(target.columns, target.rows, std::move(cells));
}

namespace {

// Unicode quadrant block masks use row-major bit order TL, TR, BL, BR.
// Braille's Unicode dots use a different bit order.
constexpr std::array<char32_t, 16> kQuadrantGlyphs{
    U' ', U'\u2598', U'\u259D', U'\u2580',
    U'\u2596', U'\u258C', U'\u259E', U'\u259B',
    U'\u2597', U'\u259A', U'\u2590', U'\u259C',
    U'\u2584', U'\u2599', U'\u259F', U'\u2588'};
constexpr std::array<unsigned, 8> kBrailleBits{1, 8, 2, 16, 4, 32, 64, 128};

char32_t EncodeSpatialGlyph(unsigned mask, GlyphMode mode) noexcept {
  if (mask == 0) return U' ';
  if (mode == GlyphMode::Quadrant) return kQuadrantGlyphs[mask];
  unsigned dots = 0;
  for (unsigned i = 0; i < kBrailleBits.size(); ++i) {
    if (mask & (1u << i)) dots |= kBrailleBits[i];
  }
  return static_cast<char32_t>(0x2800u + dots);
}

struct Sum {
  unsigned r = 0, g = 0, b = 0, count = 0;
  void Add(Rgb8 p) noexcept { r += p.r; g += p.g; b += p.b; ++count; }
  void Remove(Rgb8 p) noexcept { r -= p.r; g -= p.g; b -= p.b; --count; }
  Rgb8 Mean() const noexcept {
    if (!count) return {};
    return {static_cast<std::uint8_t>((r + count / 2) / count),
            static_cast<std::uint8_t>((g + count / 2) / count),
            static_cast<std::uint8_t>((b + count / 2) / count)};
  }
};

unsigned Error(Rgb8 a, Rgb8 b) noexcept {
  const int r = int(a.r) - int(b.r);
  const int g = int(a.g) - int(b.g);
  const int blue = int(a.b) - int(b.b);
  // Cheap contrast-weighted encoded-RGB proxy, not a calibrated Delta E.
  return static_cast<unsigned>(2 * r * r + 4 * g * g + blue * blue);
}

// Expand sum(w * (sample - centre)^2). The total sample-square term
// is constant across partitions; each group needs only count and RGB sums.
// All signed intermediates are below 8*7*255*255*2 on the 2x4 lattice.
int CenterCost(const Sum& s, Rgb8 center) noexcept {
  const int r = center.r, g = center.g, b = center.b;
  return int(s.count) * (2*r*r + 4*g*g + b*b) -
         2 * (2*r*int(s.r) + 4*g*int(s.g) + b*int(s.b));
}

TerminalCell FitSpatial(const std::array<Rgb8, 8>& samples, unsigned n,
                        GlyphMode mode, const ColorQuantizer& quantizer) {
  const unsigned full = (1u << n) - 1u;
  Sum total;
  unsigned square_sum = 0;
  for (unsigned i = 0; i < n; ++i) {
    total.Add(samples[i]);
    square_sum += Error(samples[i], {});
  }
  Rgb8 bg = total.Mean(), fg = bg;
  unsigned best = 0;
  unsigned best_cost = static_cast<unsigned>(int(square_sum) + CenterCost(total, bg));

  // Exhaustive complementary binary partitions (8 or 128 incl. flat).
  // Evaluate unquantised rounded centroids; quantise only the selected pair.
  // Fixed iteration order resolves ties; no frame-history dependence.
  if (best_cost != 0) {
    Sum a;
    for (unsigned mask = 1; mask <= (full >> 1); ++mask) {
      // Binary carry updates only the bits which changed since the preceding
      // numerical mask. The former exact objective/tie order is unchanged.
      for (unsigned bits = mask ^ (mask - 1); bits; bits &= bits - 1) {
        const unsigned i = std::countr_zero(bits);
        if (mask & (1u << i)) a.Add(samples[i]);
        else a.Remove(samples[i]);
      }
      const Sum b{total.r - a.r, total.g - a.g, total.b - a.b,
                  total.count - a.count};
      const auto p = a.Mean(), q = b.Mean();
      const unsigned cost = static_cast<unsigned>(int(square_sum) +
          CenterCost(a, p) + CenterCost(b, q));
      if (cost < best_cost) {
        best_cost = cost;
        best = mask;
        fg = p;
        bg = q;
        if (cost == 0) break;
      }
    }
  }

  // Prefer the smaller foreground mask: particularly useful for sparse
  // Braille dots, whose real ink coverage is font-dependent.
  if (std::popcount(best) > static_cast<int>(n / 2)) {
    best ^= full;
    std::swap(fg, bg);
  }
  const auto qfg = quantizer.Quantize(fg);
  const auto qbg = quantizer.Quantize(bg);
  if (best == 0 || qfg == qbg) return {U' ', qbg, qbg};
  return {EncodeSpatialGlyph(best, mode), qfg, qbg};
}

TerminalCell AtlasCell(ImageView source,const asciiomium::geometry::RectD& content,
                       int col,int row,const RenderConfig& config,
                       const ColorQuantizer& quantizer) {
  std::array<Rgb8,kAtlasSamples> samples{};
  for(int y=0;y<kAtlasRows;++y) for(int x=0;x<kAtlasColumns;++x)
    samples[static_cast<std::size_t>(y*kAtlasColumns+x)]=Sample(source,content,
        col*kAtlasColumns+x,row*kAtlasRows+y,config);
  return config.atlas->Fit(samples,quantizer);
}
TerminalCell AdaptiveCell(ImageView source,
                          const asciiomium::geometry::RectD& content,
                          int col, int row, GlyphMode mode,
                          const RenderConfig& config,
                          const ColorQuantizer& quantizer) {
  std::array<Rgb8, kAtlasSamples> samples{};
  if (mode == GlyphMode::AdaptiveMotion && config.adaptive_quality < 2) {
    // Explicit motion quality contract: eight area samples expanded to the
    // fitting lattice. It reduces sampling, without inventing dot masks or
    // carrying stale source information across frames.
    const asciiomium::geometry::RectD coarse{
        content.x * 0.5, content.y * 0.5, content.width * 0.5, content.height * 0.5};
    for (int y = 0; y < 4; ++y) for (int x = 0; x < 2; ++x) {
      const auto sample = Sample(source, coarse, col * 2 + x, row * 4 + y, config);
      for (int dy = 0; dy < 2; ++dy) for (int dx = 0; dx < 2; ++dx)
        samples[static_cast<std::size_t>((y * 2 + dy) * kAtlasColumns + x * 2 + dx)] = sample;
    }
  } else {
    for (int y = 0; y < kAtlasRows; ++y) for (int x = 0; x < kAtlasColumns; ++x)
      samples[static_cast<std::size_t>(y * kAtlasColumns + x)] =
          Sample(source, content, col * kAtlasColumns + x, row * kAtlasRows + y, config);
  }
  const auto& atlas = config.adaptive_atlas ? *config.adaptive_atlas : AdaptiveFallbackAtlas();
  return config.adaptive_reference
      ? atlas.FitReference(samples, quantizer, AdaptiveStyleForMode(mode), config.adaptive_quality)
      : atlas.Fit(samples, quantizer, AdaptiveStyleForMode(mode), config.adaptive_quality);
}
TerminalCell SpatialCell(ImageView source, const asciiomium::geometry::RectD& content,
                         int col, int content_row, int subrows,
                         GlyphMode mode, const RenderConfig& config,
                         const ColorQuantizer& quantizer) {
  std::array<Rgb8, 8> samples{};
  for (int y = 0; y < subrows; ++y)
    for (int x = 0; x < 2; ++x)
      samples[static_cast<unsigned>(2 * y + x)] = Sample(
          source, content, col * 2 + x, content_row * subrows + y, config);
  return FitSpatial(samples, static_cast<unsigned>(2 * subrows), mode, quantizer);
}

}  // namespace

std::string_view GlyphModeName(GlyphMode mode) noexcept {
  switch (mode) {
    case GlyphMode::HalfBlock: return "halfblock-u2580";
    case GlyphMode::Quadrant: return "quadrant-2x2";
    case GlyphMode::Braille: return "braille-2x4";
    case GlyphMode::Atlas: return "font-atlas-4x8";
    case GlyphMode::AdaptiveUi: return "adaptive-ui-v1";
    case GlyphMode::AdaptiveDetail: return "adaptive-detail-v1";
    case GlyphMode::AdaptiveMotion: return "adaptive-motion-v1";
  }
  return "unknown";
}

bool TryParseGlyphMode(std::string_view text, GlyphMode* mode) noexcept {
  if (!mode) return false;
  if (text == "halfblock") *mode = GlyphMode::HalfBlock;
  else if (text == "quadrant") *mode = GlyphMode::Quadrant;
  else if (text == "braille") *mode = GlyphMode::Braille;
  else if (text == "atlas") *mode = GlyphMode::Atlas;
  else if (text == "adaptive-ui") *mode = GlyphMode::AdaptiveUi;
  else if (text == "adaptive-detail") *mode = GlyphMode::AdaptiveDetail;
  else if (text == "adaptive-motion") *mode = GlyphMode::AdaptiveMotion;
  else return false;
  return true;
}

bool IsAdaptiveGlyphMode(GlyphMode mode) noexcept {
  return mode == GlyphMode::AdaptiveUi || mode == GlyphMode::AdaptiveDetail || mode == GlyphMode::AdaptiveMotion;
}
AdaptiveStyle AdaptiveStyleForMode(GlyphMode mode) noexcept {
  if (mode == GlyphMode::AdaptiveDetail) return AdaptiveStyle::Detail;
  if (mode == GlyphMode::AdaptiveMotion) return AdaptiveStyle::Motion;
  return AdaptiveStyle::Ui;
}

int DecodeSpatialGlyph(char32_t glyph, GlyphMode mode) noexcept {
  if (glyph == U' ') return 0;
  if (mode == GlyphMode::Quadrant) {
    for (unsigned i = 0; i < kQuadrantGlyphs.size(); ++i) {
      if (kQuadrantGlyphs[i] == glyph) return static_cast<int>(i);
    }
  } else if (mode == GlyphMode::Braille && glyph >= 0x2800 && glyph <= 0x28ff) {
    const auto dots = static_cast<unsigned>(glyph - 0x2800);
    unsigned mask = 0;
    for (unsigned i = 0; i < kBrailleBits.size(); ++i) {
      if (dots & kBrailleBits[i]) mask |= 1u << i;
    }
    return static_cast<int>(mask);
  } else if (mode == GlyphMode::HalfBlock && glyph == kUpperHalfBlock) {
    return 3;
  }
  return -1;
}

TerminalFrame RenderGlyphs(
    ImageView source, const asciiomium::geometry::ViewportTransform& transform,
    GlyphMode mode, const RenderConfig& config) {
  if (mode == GlyphMode::HalfBlock) return RenderHalfBlock(source, transform, config);
  const bool adaptive = IsAdaptiveGlyphMode(mode);
  if (mode != GlyphMode::Quadrant && mode != GlyphMode::Braille && mode != GlyphMode::Atlas && !adaptive)
    throw std::invalid_argument("invalid glyph mode");
  if (mode == GlyphMode::Atlas && !config.atlas) throw std::invalid_argument("atlas mode requires measured masks");
  if (adaptive && config.adaptive_quality > 2) throw std::invalid_argument("adaptive quality must be 0..2");
  if (!source.valid() || source.width != transform.browser_width() ||
      source.height != transform.browser_height())
    throw std::invalid_argument("source does not match authoritative viewport");

  const int subrows = (mode == GlyphMode::Atlas || adaptive) ? kAtlasRows : (mode == GlyphMode::Braille ? 4 : 2);
  const int subcols = (mode == GlyphMode::Atlas || adaptive) ? kAtlasColumns : 2;
  const double ys = subrows / 2.0;
  const auto& old = transform.content_sample_rect();
  const asciiomium::geometry::RectD content{
      old.x * subcols, old.y * ys, old.width * subcols, old.height * ys};
  const RenderTarget target{transform.terminal_columns(), transform.terminal_rows()};
  static const ModeQuantizer truecolor(ColorMode::TrueColor);
  const ColorQuantizer& quantizer = config.quantizer ? *config.quantizer : truecolor;
  const auto blank = quantizer.Quantize(config.alpha_background);
  std::vector<TerminalCell> cells;
  cells.reserve(CheckedCellCount(target));
  for (int row = 0; row < target.rows; ++row) {
    for (int col = 0; col < target.columns; ++col) {
      if (row < transform.reserved_rows()) {
        cells.push_back({U' ', blank, blank});
        continue;
      }
      cells.push_back(adaptive
          ? AdaptiveCell(source,content,col,row-transform.reserved_rows(),mode,config,quantizer)
          : mode == GlyphMode::Atlas
          ? AtlasCell(source,content,col,row-transform.reserved_rows(),config,quantizer)
          : SpatialCell(source, content, col,
              row - transform.reserved_rows(), subrows, mode, config, quantizer));
    }
  }
  return TerminalFrame(target.columns, target.rows, std::move(cells));
}

void IncrementalGlyphRenderer::Reset() noexcept {
  transform_.reset();
  // Release rather than retain arbitrarily large old geometry after fallback.
  std::vector<std::uint8_t>().swap(previous_source_);
  previous_frame_ = TerminalFrame{};
  atlas_masks_.clear();
  adaptive_masks_.clear();
  stats_ = {};
}

TerminalFrame IncrementalGlyphRenderer::Render(
    ImageView source, const asciiomium::geometry::ViewportTransform& transform,
    GlyphMode mode, const RenderConfig& config) {
  if (!source.valid() || source.width != transform.browser_width() ||
      source.height != transform.browser_height())
    throw std::invalid_argument("source does not match authoritative viewport");
  const bool adaptive = IsAdaptiveGlyphMode(mode);
  if (mode != GlyphMode::HalfBlock && mode != GlyphMode::Quadrant && mode != GlyphMode::Braille && mode != GlyphMode::Atlas && !adaptive)
    throw std::invalid_argument("invalid glyph mode");
  if (mode == GlyphMode::Atlas && !config.atlas) throw std::invalid_argument("atlas mode requires measured masks");
  if (adaptive && config.adaptive_quality > 2) throw std::invalid_argument("adaptive quality must be 0..2");

  const int cols = transform.terminal_columns(), rows = transform.terminal_rows();
  const auto count = static_cast<std::size_t>(cols) * rows;
  const auto row_bytes = static_cast<std::size_t>(source.width) * 4u;
  const auto bytes = row_bytes * source.height;
  // Only the immutable, built-in quantisers have a stable mode identity.
  const auto* builtin = dynamic_cast<const ModeQuantizer*>(config.quantizer);
  const auto* perceptual = dynamic_cast<const OklabQuantizer*>(config.quantizer);
  const ColorMode colors = config.quantizer ? config.quantizer->mode() : ColorMode::TrueColor;
  if ((config.quantizer && !builtin && !perceptual) || bytes > kMaxSourceBytes ||
      count > kMaxCachedCells) {
    Reset();
    auto frame = RenderGlyphs(source, transform, mode, config);
    stats_.full_render = true;
    stats_.sampled_cells = frame.size();
    return frame;
  }

  const bool compatible = transform_ && *transform_ == transform &&
      format_ == source.format && mode_ == mode && colors_ == colors &&
      filter_ == config.filter && background_ == config.alpha_background &&
      perceptual_ == (perceptual != nullptr) && dither_strength_ == config.dither_strength &&
      (mode != GlyphMode::Atlas || atlas_masks_ == config.atlas->masks()) &&
      (!adaptive || (adaptive_quality_ == config.adaptive_quality &&
          adaptive_reference_ == config.adaptive_reference &&
          (config.adaptive_atlas ? adaptive_masks_ == config.adaptive_atlas->masks() : adaptive_masks_.empty()))) &&
      previous_source_.size() == bytes && previous_frame_.size() == count;
  IncrementalRenderStats next{};
  std::vector<std::uint8_t> dirty;
  if (compatible) {
    dirty.resize(count);
    constexpr int tile = 32;
    const auto& rect = transform.content_terminal_rect();
    // Conservative projection in terminal coordinates. Expand by one cell
    // on each side to cover sample support and floating-point boundaries.
    for (int y = 0; y < source.height; y += tile) {
      const int y1 = std::min(y + tile, source.height);
      for (int x = 0; x < source.width; x += tile) {
        const int x1 = std::min(x + tile, source.width);
        ++next.inspected_tiles;
        bool changed = false;
        const auto offset = static_cast<std::size_t>(x) * 4u;
        const auto length = static_cast<std::size_t>(x1 - x) * 4u;
        for (int sy = y; sy < y1; ++sy) {
          if (std::memcmp(source.data + static_cast<std::size_t>(sy) * source.stride_bytes + offset,
                          previous_source_.data() + static_cast<std::size_t>(sy) * row_bytes + offset,
                          length) != 0) { changed = true; break; }
        }
        if (!changed) continue;
        ++next.changed_tiles;
        const int x0 = std::clamp(static_cast<int>(std::floor(rect.x + rect.width * x / source.width)) - 1, 0, cols);
        const int x2 = std::clamp(static_cast<int>(std::ceil(rect.x + rect.width * x1 / source.width)) + 1, 0, cols);
        const int y0 = std::clamp(static_cast<int>(std::floor(rect.y + rect.height * y / source.height)) - 1, transform.reserved_rows(), rows);
        const int y2 = std::clamp(static_cast<int>(std::ceil(rect.y + rect.height * y1 / source.height)) + 1, transform.reserved_rows(), rows);
        for (int r = y0; r < y2; ++r)
          std::fill(dirty.begin() + static_cast<std::size_t>(r) * cols + x0,
                    dirty.begin() + static_cast<std::size_t>(r) * cols + x2, std::uint8_t{1});
      }
    }
    next.sampled_cells = static_cast<std::uint64_t>(std::count(dirty.begin(), dirty.end(), std::uint8_t{1}));
  }

  TerminalFrame frame;
  if (!compatible || next.sampled_cells * 4u >= count * 3u) {
    frame = RenderGlyphs(source, transform, mode, config);
    next.full_render = true;
    next.sampled_cells = count;
  } else {
    auto cells = previous_frame_.cells();
    static const ModeQuantizer truecolor(ColorMode::TrueColor);
    const ColorQuantizer& quantizer = config.quantizer ? *config.quantizer : truecolor;
    const int subrows = (mode == GlyphMode::Atlas || adaptive) ? kAtlasRows : (mode == GlyphMode::Braille ? 4 : 2);
    const int subcols = (mode == GlyphMode::Atlas || adaptive) ? kAtlasColumns : 2;
    const auto& old = transform.content_sample_rect();
    const double ys = subrows / 2.0;
    const asciiomium::geometry::RectD spatial{old.x * subcols, old.y * ys, old.width * subcols, old.height * ys};
    for (int r = transform.reserved_rows(); r < rows; ++r) {
      for (int col = 0; col < cols; ++col) {
        const auto i = static_cast<std::size_t>(r) * cols + col;
        if (!dirty[i]) continue;
        const int cr = r - transform.reserved_rows();
        if (mode == GlyphMode::HalfBlock) {
          // Identical sampling/quantisation/order to the untouched reference.
          const auto upper = quantizer.Quantize(Sample(source, old, col, cr * 2, config));
          const auto lower = quantizer.Quantize(Sample(source, old, col, cr * 2 + 1, config));
          cells[i] = {kUpperHalfBlock, upper, lower};
        } else if (adaptive) {
          cells[i] = AdaptiveCell(source,spatial,col,cr,mode,config,quantizer);
        } else if (mode == GlyphMode::Atlas) {
          cells[i] = AtlasCell(source,spatial,col,cr,config,quantizer);
        } else {
          cells[i] = SpatialCell(source, spatial, col, cr, subrows, mode, config, quantizer);
        }
      }
    }
    frame = TerminalFrame(cols, rows, std::move(cells));
    next.reused_cells = count - next.sampled_cells;
  }

  // A cache publication must not leave compatible metadata attached to stale
  // source/frame state if an allocation fails. Prepare both owning copies first.
  auto committed_frame = frame;
  auto committed_masks = mode == GlyphMode::Atlas ? config.atlas->masks() : std::vector<GlyphMask>{};
  auto committed_adaptive_masks = adaptive && config.adaptive_atlas
      ? config.adaptive_atlas->masks() : std::vector<GlyphMask>{};
  // Reuse allocation after a stable geometry; resize may throw before any
  // source bytes are modified. The following row copies cannot throw.
  previous_source_.resize(bytes);
  for (int y = 0; y < source.height; ++y)
    std::memcpy(previous_source_.data() + static_cast<std::size_t>(y) * row_bytes,
                source.data + static_cast<std::size_t>(y) * source.stride_bytes, row_bytes);
  previous_frame_ = std::move(committed_frame);
  transform_ = transform;
  format_ = source.format;
  mode_ = mode;
  colors_ = colors;
  filter_ = config.filter;
  background_ = config.alpha_background;
  perceptual_ = perceptual != nullptr;
  dither_strength_ = config.dither_strength;
  adaptive_quality_ = config.adaptive_quality;
  adaptive_reference_ = config.adaptive_reference;
  atlas_masks_ = std::move(committed_masks);
  adaptive_masks_ = std::move(committed_adaptive_masks);
  stats_ = next;
  return frame;
}

}  // namespace asciiomium::render
