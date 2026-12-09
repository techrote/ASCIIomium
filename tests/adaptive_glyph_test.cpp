#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "render/halfblock_renderer.h"

namespace {
using namespace asciiomium::render;
using asciiomium::geometry::ViewportTransform;
unsigned checks = 0;
std::uint64_t equality_frames = 0;
std::uint64_t fitter_equalities = 0, lower_bound_rejections = 0;
std::uint64_t endpoint_rounding_equalities = 0;
unsigned legacy_jitter_switches = 0, adaptive_jitter_switches = 0;
std::uint64_t structured_noise_reference_equalities = 0;
std::string structured_noise_diagnostics;

void Expect(bool condition, const std::string& message) {
  ++checks;
  if (!condition) throw std::runtime_error(message);
}

// Independent reconstruction: do not use BlendCoverage or a renderer decoder.
Rgb8 Reconstruct(const TerminalCell& cell, const GlyphMask& mask, std::size_t i) {
  const auto blend = [&](unsigned a, unsigned b) {
    return static_cast<std::uint8_t>((a * unsigned(mask.coverage[i]) +
        b * (255u - unsigned(mask.coverage[i])) + 127u) / 255u);
  };
  return {blend(cell.foreground.rgb.r, cell.background.rgb.r),
          blend(cell.foreground.rgb.g, cell.background.rgb.g),
          blend(cell.foreground.rgb.b, cell.background.rgb.b)};
}

std::array<Rgb8, kAtlasSamples> Painted(const GlyphMask& mask,
                                       Rgb8 fg = {241, 209, 173},
                                       Rgb8 bg = {11, 31, 57}) {
  std::array<Rgb8, kAtlasSamples> result{};
  const TerminalCell cell{mask.glyph, TerminalColor::Rgb(fg), TerminalColor::Rgb(bg)};
  for (std::size_t i = 0; i < result.size(); ++i) result[i] = Reconstruct(cell, mask, i);
  return result;
}

std::uint64_t ReconstructionError(const std::array<Rgb8, kAtlasSamples>& samples,
                                  const TerminalCell& cell, const AdaptiveGlyphAtlas& atlas) {
  const auto* mask = atlas.Find(cell.glyph);
  Expect(mask != nullptr, "every emitted glyph has a reconstruction mask");
  std::uint64_t error = 0;
  for (std::size_t i = 0; i < samples.size(); ++i) {
    const auto p = Reconstruct(cell, *mask, i);
    const int r = int(p.r) - samples[i].r, g = int(p.g) - samples[i].g, b = int(p.b) - samples[i].b;
    error += static_cast<unsigned>(r*r + g*g + b*b);
  }
  return error;
}

ImageBuffer Image(const std::array<Rgb8, kAtlasSamples>& samples) {
  std::vector<std::uint8_t> bytes;
  for (auto p : samples) bytes.insert(bytes.end(), {p.r, p.g, p.b, 255});
  return ImageBuffer(kAtlasColumns, kAtlasRows, std::move(bytes));
}

// These are synthetic test calibration masks, not claimed installed-font data.
// Fractional ink deliberately differs from ideal block/Braille rectangles.
AdaptiveGlyphAtlas TestAtlas() {
  auto masks = AdaptiveFallbackAtlas().masks();
  GlyphMask slash, backslash, bar, hash;
  slash.glyph = U'/'; backslash.glyph = U'\\'; bar.glyph = U'|'; hash.glyph = U'#';
  for (int y = 0; y < 8; ++y) {
    const int diagonal = 3 - y / 2;
    slash.coverage[static_cast<std::size_t>(y * 4 + diagonal)] = 220;
    backslash.coverage[static_cast<std::size_t>(y * 4 + 3 - diagonal)] = 220;
    bar.coverage[static_cast<std::size_t>(y * 4 + 1)] = 210;
    bar.coverage[static_cast<std::size_t>(y * 4 + 2)] = 35;
    for (int x = 0; x < 4; ++x)
      hash.coverage[static_cast<std::size_t>(y * 4 + x)] = ((y + x) & 1) ? 30 : 225;
  }
  masks.insert(masks.end(), {slash, backslash, bar, hash});
  constexpr std::array<unsigned, 8> unicode_bits{1, 8, 2, 16, 4, 32, 64, 128};
  for (unsigned bits = 1; bits <= 255; ++bits) {
    GlyphMask braille;
    braille.glyph = static_cast<char32_t>(0x2800 + bits);
    for (unsigned dot = 0; dot < 8; ++dot) if (bits & unicode_bits[dot]) {
      const unsigned x = (dot & 1u) * 2, y = (dot >> 1u) * 2;
      braille.coverage[y * 4 + x] = 180;
      braille.coverage[y * 4 + x + 1] = 240;
      braille.coverage[(y + 1) * 4 + x] = 95;
      braille.coverage[(y + 1) * 4 + x + 1] = 165;
    }
    masks.push_back(braille);
  }
  return AdaptiveGlyphAtlas(std::move(masks));
}

void TestModeAndWidthContracts() {
  GlyphMode mode = GlyphMode::HalfBlock;
  for (const auto name : {"adaptive-ui", "adaptive-detail", "adaptive-motion"}) {
    Expect(TryParseGlyphMode(name, &mode) && IsAdaptiveGlyphMode(mode), "adaptive mode parser");
    Expect(GlyphModeName(mode).ends_with("-v1"), "changed semantics have versioned identity");
  }
  Expect(!TryParseGlyphMode("adaptive-mystery", &mode) && mode == GlyphMode::AdaptiveMotion,
         "invalid parser preserves existing mode");
  const auto& fallback = AdaptiveFallbackAtlas();
  Expect(fallback.masks().size() == 30, "explicit geometric fallback mask count");
  for (const auto& mask : fallback.masks())
    Expect(AdaptiveFamily(mask.glyph) == AdaptiveGlyphFamily::Flat ||
           AdaptiveFamily(mask.glyph) == AdaptiveGlyphFamily::Block, "unknown-font fallback is blocks only");
  Expect(fallback.Find(U'/') == nullptr && fallback.Find(0x2801) == nullptr,
         "no guessed printable or Braille font masks");
  for (char32_t bad : {char32_t{0}, char32_t{9}, char32_t{27}, char32_t{127},
                      char32_t{0x301}, char32_t{0x4e00}, char32_t{0x1f600}, char32_t{0x110000}}) {
    auto masks = std::vector<GlyphMask>{*fallback.Find(U' '), *fallback.Find(0x2580)};
    masks[1].glyph = bad;
    bool rejected = false;
    try { const AdaptiveGlyphAtlas invalid(std::move(masks)); }
    catch (const std::invalid_argument&) { rejected = true; }
    Expect(rejected, "controls, combining, wide, emoji and invalid scalars rejected");
  }
  auto masks = fallback.masks();
  std::reverse(masks.begin(), masks.end());
  const AdaptiveGlyphAtlas reordered(masks);
  Expect(reordered.fingerprint() == fallback.fingerprint(), "calibration input ordering is canonical");
  masks[1].coverage[0] ^= 1;
  const AdaptiveGlyphAtlas altered(masks);
  Expect(altered.fingerprint() != fallback.fingerprint(), "coverage change alters calibration identity");
  masks = fallback.masks(); masks.push_back(masks.back());
  bool rejected = false;
  try { const AdaptiveGlyphAtlas duplicate(std::move(masks)); }
  catch (const std::invalid_argument&) { rejected = true; }
  Expect(rejected, "duplicate glyph calibration rejected");
}

void TestGeometricMaskOracle() {
  const auto& atlas = AdaptiveFallbackAtlas();
  // Explicit independent Unicode quadrant occupancy oracle.
  constexpr std::array<char32_t, 16> glyphs{
      U' ', 0x2598, 0x259d, 0x2580, 0x2596, 0x258c, 0x259e, 0x259b,
      0x2597, 0x259a, 0x2590, 0x259c, 0x2584, 0x2599, 0x259f, 0x2588};
  for (unsigned occupancy = 0; occupancy < glyphs.size(); ++occupancy) {
    const auto* mask = atlas.Find(glyphs[occupancy]);
    Expect(mask != nullptr, "every quadrant is present in geometric fallback");
    for (unsigned y = 0; y < 8; ++y) for (unsigned x = 0; x < 4; ++x) {
      const unsigned q = (y / 4) * 2 + x / 2;
      Expect(mask->coverage[y * 4 + x] == ((occupancy & (1u << q)) ? 255 : 0),
             "geometric quadrant agrees with independent occupancy oracle");
    }
  }
  ModeQuantizer colors(ColorMode::TrueColor);
  for (const auto& mask : atlas.masks()) {
    const auto source = Painted(mask);
    const auto cell = atlas.Fit(source, colors, AdaptiveStyle::Detail, 2);
    Expect(ReconstructionError(source, cell, atlas) <= 32,
           "fractional and quadrant block sources reconstruct within one code value");
  }
}

void TestMeasuredFamiliesAndBudgets() {
  const auto atlas = TestAtlas();
  ModeQuantizer colors(ColorMode::TrueColor);
  for (const auto glyph : {U'/', U'\\', U'|', U'#', char32_t{0x2801}, char32_t{0x28b6}}) {
    const auto source = Painted(*atlas.Find(glyph));
    const auto cell = atlas.Fit(source, colors, AdaptiveStyle::Detail, 2);
    const auto calibrated_error = ReconstructionError(source, cell, atlas);
    const auto fallback_cell = AdaptiveFallbackAtlas().Fit(source, colors, AdaptiveStyle::Detail, 2);
    const auto fallback_error = ReconstructionError(source, fallback_cell, AdaptiveFallbackAtlas());
    Expect(cell.glyph == glyph, "measured printable/Braille structure chosen from pixels");
    Expect(calibrated_error < 100 && calibrated_error * 20 < fallback_error,
           "actual calibrated coverage improves matched thin-stroke reconstruction");
  }
  std::uint32_t random = 0x839d621bu;
  for (auto style : {AdaptiveStyle::Ui, AdaptiveStyle::Detail, AdaptiveStyle::Motion}) {
    for (unsigned quality = 0; quality <= 2; ++quality) {
      for (int trial = 0; trial < 24; ++trial) {
        std::array<Rgb8, kAtlasSamples> samples{};
        for (auto& p : samples) {
          const auto next = [&] { random = random * 1664525u + 1013904223u; return static_cast<std::uint8_t>(random >> 24); };
          p = {next(), next(), next()};
        }
        AdaptiveFitStats stats;
        const auto cell = atlas.Fit(samples, colors, style, quality, &stats);
        const auto budget = AdaptiveBudget(style, quality);
        Expect(stats.block_candidates <= budget.blocks && stats.braille_candidates <= budget.braille &&
               stats.printable_candidates <= budget.printable && stats.candidate_masks <= budget.total() &&
               stats.candidate_masks <= kMaxAdaptiveCandidates && stats.scored_masks == stats.candidate_masks,
               "each adaptive family obeys its bounded candidate budget");
        Expect(atlas.Find(cell.glyph) && IsAdaptiveSingleCellGlyph(cell.glyph), "emitted glyph belongs to calibrated one-cell set");
        Expect(cell == atlas.Fit(samples, colors, style, quality), "candidate selection deterministic");
      }
    }
  }
}

void TestSaturatedEndpointFit() {
  GlyphMask blank, soft;
  soft.glyph = U'/';
  std::array<Rgb8, kAtlasSamples> samples{};
  for (int y = 0; y < 8; ++y) for (int x = 0; x < 4; ++x) {
    const auto i = static_cast<std::size_t>(y * 4 + x);
    soft.coverage[i] = static_cast<std::uint8_t>(y * 16);
    const auto value = static_cast<std::uint8_t>(std::lround(40 + 320.0 * soft.coverage[i] / 255.0));
    samples[i] = {value, value, value};
  }
  const AdaptiveGlyphAtlas atlas({blank, soft});
  ModeQuantizer colors(ColorMode::TrueColor);
  const auto cell = atlas.Fit(samples, colors, AdaptiveStyle::Detail, 2);
  const TerminalCell naive{U'/', TerminalColor::Rgb({255, 255, 255}), TerminalColor::Rgb({40, 40, 40})};
  Expect(cell.glyph == U'/', "soft mask fit remains structural");
  Expect(cell.background.rgb.r > 40 && cell.foreground.rgb.r == 255, "boundary optimum adjusts the unsaturated endpoint");
  Expect(ReconstructionError(samples, cell, atlas) * 2 < ReconstructionError(samples, naive, atlas),
         "constrained endpoint fit improves over independently clipped regression");
}

void TestEndpointRoundingIdentity() {
  ModeQuantizer colors(ColorMode::TrueColor);
  const auto check_case = [&](unsigned coverage, unsigned occupied, unsigned changed,
                              bool require_structure) {
    GlyphMask blank, almost_uniform; almost_uniform.glyph = U'/';
    std::array<Rgb8, kAtlasSamples> source{};
    for (unsigned i = 0; i < kAtlasSamples; ++i) {
      const auto alpha = static_cast<std::uint8_t>(i < occupied ? coverage : (coverage < 128 ? 0u : 255u));
      almost_uniform.coverage[i] = alpha;
      const auto red = static_cast<std::uint8_t>(coverage < 128 ? (i < changed ? 1u : 0u)
                                                              : (i < changed ? 254u : 255u));
      source[i] = {red, alpha, alpha};
    }
    const AdaptiveGlyphAtlas atlas({blank, almost_uniform});
    const auto actual = atlas.Fit(source, colors, AdaptiveStyle::Detail, 2);
    const auto reference = atlas.FitReference(source, colors, AdaptiveStyle::Detail, 2);
    Expect(actual == reference, "half-code endpoint rounding must preserve original boundary enumeration");
    const auto image = Image(source);
    const auto transform = ViewportTransform::Create({1, 1, 0, 4, 8, 0.5, FitMode::Stretch});
    RenderConfig config; config.filter = SamplingFilter::Nearest;
    config.quantizer = &colors; config.adaptive_atlas = &atlas; config.adaptive_quality = 2;
    const auto frame = RenderGlyphs(image.view(), transform, GlyphMode::AdaptiveDetail, config);
    config.adaptive_reference = true;
    Expect(frame.at(0, 0) == actual &&
           frame == RenderGlyphs(image.view(), transform, GlyphMode::AdaptiveDetail, config),
           "endpoint-rounding source preserves complete rendered frame against unpruned oracle");
    endpoint_rounding_equalities += 2;
    if (require_structure)
      Expect(reference.glyph == U'/', "endpoint-rounding control exercises an emitted structured cell");
  };
  // Independent scalar arithmetic exposed fg=255/bg=229.49999999999426
  // versus the original boundary bg=229.5 here. Do not hard-code that scalar
  // result across compilers: assert exact cell equality against the original
  // endpoint enumeration, and ensure flat early-out cannot hide this case.
  check_case(253, 15, 3, true);
  for (unsigned coverage : {1u, 2u, 253u, 254u})
    for (unsigned occupied : {3u, 15u, 30u})
      for (unsigned changed : {1u, occupied / 2, occupied - 1})
        check_case(coverage, occupied, changed, false);
}

void TestConservativeRoundingBound() {
  std::uint32_t random = 0x753ac19bu;
  const auto next = [&] { random = random * 1664525u + 1013904223u; return unsigned(random >> 24); };
  unsigned negative_controls = 0;
  for (unsigned trial = 0; trial < 512; ++trial) {
    const std::array<unsigned, 3> fg{next(), next(), next()}, bg{next(), next(), next()};
    constexpr std::array<unsigned, 3> weights{2, 4, 1};
    std::uint64_t exact_unrounded_numerator = 0, rounded_error = 0;
    for (unsigned sample = 0; sample < 32; ++sample) {
      const unsigned coverage = next();
      for (unsigned channel = 0; channel < 3; ++channel) {
        const int source = static_cast<int>(next());
        const unsigned mixture = fg[channel] * coverage + bg[channel] * (255u - coverage);
        const auto residual = static_cast<std::int64_t>(source * 255) - mixture;
        exact_unrounded_numerator += weights[channel] * static_cast<std::uint64_t>(residual * residual);
        const int rounded = static_cast<int>((mixture + 127u) / 255u);
        const int delta = source - rounded;
        rounded_error += weights[channel] * static_cast<unsigned>(delta * delta);
      }
    }
    // The independent oracle sums exact integer numerators, rather than the
    // implementation's expanded floating-point sufficient statistics.
    const double error = static_cast<double>(exact_unrounded_numerator) / (255.0 * 255.0);
    const double bound = 4 * std::max(0.0, error - std::sqrt(224.0 * error)) - 64.0;
    Expect(bound <= 4.0 * static_cast<double>(rounded_error), "rounded-color pruning bound must be conservative");
    if (error > static_cast<double>(rounded_error)) ++negative_controls;
  }
  Expect(negative_controls > 0, "unadjusted continuous error would reject some rounded reconstructions incorrectly");
}

void TestUnprunedFitterOracle() {
  const auto atlas = TestAtlas();
  ModeQuantizer truecolor(ColorMode::TrueColor), rgb(ColorMode::Rgb1024), indexed(ColorMode::Indexed16);
  OklabQuantizer perceptual(ColorMode::Indexed16);
  const std::array<const ColorQuantizer*, 4> quantizers{&truecolor, &rgb, &indexed, &perceptual};
  std::uint32_t random = 0x3f27cd91u;
  const auto next = [&] { random = random * 1664525u + 1013904223u; return static_cast<std::uint8_t>(random >> 24); };
  for (unsigned trial = 0; trial < 96; ++trial) {
    std::array<Rgb8, kAtlasSamples> samples{};
    if (trial % 3 == 0) {
      const auto& mask = atlas.masks()[1 + (trial * 13) % (atlas.masks().size() - 1)];
      samples = Painted(mask, {next(), next(), next()}, {next(), next(), next()});
    } else {
      for (auto& p : samples) p = {next(), next(), next()};
    }
    for (auto style : {AdaptiveStyle::Ui, AdaptiveStyle::Detail, AdaptiveStyle::Motion}) {
      for (unsigned quality = 0; quality <= 2; ++quality) {
        for (const auto* quantizer : quantizers) {
          AdaptiveFitStats stats;
          const auto actual = atlas.Fit(samples, *quantizer, style, quality, &stats);
          const auto reference = atlas.FitReference(samples, *quantizer, style, quality);
          Expect(actual == reference, "optimized fitting differs from full unpruned oracle at trial " + std::to_string(trial));
          ++fitter_equalities;
          lower_bound_rejections += stats.lower_bound_rejections;
        }
      }
    }
  }
  Expect(lower_bound_rejections > 0, "oracle matrix exercises conservative candidate pruning");
}

void TestIndependentSourceCellMapping() {
  const auto atlas = TestAtlas();
  constexpr int width = 12, height = 16;
  std::vector<std::uint8_t> bytes(static_cast<std::size_t>(width * height * 4));
  constexpr std::array<char32_t, 6> glyphs{U'/', 0x2580, 0x2801, 0x2582, U'\\', 0x259a};
  std::array<std::array<Rgb8, kAtlasSamples>, 6> sources{};
  for (int row = 0; row < 2; ++row) for (int col = 0; col < 3; ++col) {
    const int c = row * 3 + col;
    sources[c] = Painted(*atlas.Find(glyphs[c]));
    for (int y = 0; y < 8; ++y) for (int x = 0; x < 4; ++x) {
      const auto p = sources[c][static_cast<std::size_t>(y * 4 + x)];
      const auto i = static_cast<std::size_t>(((row * 8 + y) * width + col * 4 + x) * 4);
      bytes[i] = p.r; bytes[i + 1] = p.g; bytes[i + 2] = p.b; bytes[i + 3] = 255;
    }
  }
  const ImageBuffer image(width, height, std::move(bytes));
  const auto transform = ViewportTransform::Create({3, 3, 1, width, height, 0.5, FitMode::Stretch});
  RenderConfig config;
  config.filter = SamplingFilter::Nearest;
  config.adaptive_atlas = &atlas;
  config.adaptive_quality = 2;
  ModeQuantizer colors(ColorMode::TrueColor);
  for (auto mode : {GlyphMode::AdaptiveUi, GlyphMode::AdaptiveDetail, GlyphMode::AdaptiveMotion}) {
    const auto frame = RenderGlyphs(image.view(), transform, mode, config);
    for (int col = 0; col < 3; ++col) Expect(frame.at(col, 0).glyph == U' ', "reserved row remains background");
    for (int row = 0; row < 2; ++row) for (int col = 0; col < 3; ++col)
      Expect(frame.at(col, row + 1) == atlas.Fit(sources[row * 3 + col], colors, AdaptiveStyleForMode(mode), 2),
             "authoritative viewport sampling agrees with independently sliced source cells");
  }
}

void TestJitterAndNoHistory() {
  ModeQuantizer colors(ColorMode::TrueColor);
  const auto transform = ViewportTransform::Create({1, 1, 0, 4, 8, 0.5, FitMode::Stretch});
  char32_t previous_legacy = 0, previous_adaptive = 0;
  std::uint32_t random = 0x84d3571au;
  for (int frame = 0; frame < 32; ++frame) {
    std::array<Rgb8, kAtlasSamples> samples{};
    for (auto& p : samples) {
      random = random * 1664525u + 1013904223u;
      const auto v = static_cast<std::uint8_t>(127u + ((random >> 24) % 3u));
      p = {v, v, v};
    }
    const auto image = Image(samples);
    const auto legacy = RenderGlyphs(image.view(), transform, GlyphMode::Braille).at(0, 0);
    const auto adaptive = AdaptiveFallbackAtlas().Fit(samples, colors, AdaptiveStyle::Motion);
    if (frame) {
      legacy_jitter_switches += legacy.glyph != previous_legacy;
      adaptive_jitter_switches += adaptive.glyph != previous_adaptive;
    }
    previous_legacy = legacy.glyph; previous_adaptive = adaptive.glyph;
    Expect(adaptive.glyph == U' ', "bounded one-LSB flat noise cannot introduce motion glyphs");
  }
  Expect(legacy_jitter_switches > 0 && adaptive_jitter_switches == 0, "jitter fixture measures fewer switches without smoothing");

  const auto atlas = TestAtlas();
  auto pixels = Painted(*atlas.Find(U'/'));
  const auto before = atlas.Fit(pixels, colors, AdaptiveStyle::Ui);
  for (int i = 0; i < 16; ++i) {
    auto unrelated = pixels;
    std::rotate(unrelated.begin(), unrelated.begin() + (i + 1), unrelated.end());
    (void)atlas.Fit(unrelated, colors, AdaptiveStyle::Ui);
  }
  Expect(atlas.Fit(pixels, colors, AdaptiveStyle::Ui) == before, "intervening motion cannot smear or alter later source identity");
}


void TestStructuredNoiseAndScrolling() {
  const auto atlas = TestAtlas();
  ModeQuantizer colors(ColorMode::TrueColor);
  const auto transform = ViewportTransform::Create({1, 1, 0, 4, 8, 0.5, FitMode::Stretch});
  constexpr std::array<const char*, 4> names{
      "thin-stroke-noise", "low-contrast-weave-noise", "balanced-diagonal-noise",
      "scrolling-thin-stroke-noise"};
  constexpr std::array<GlyphMode, 3> modes{
      GlyphMode::AdaptiveUi, GlyphMode::AdaptiveDetail, GlyphMode::AdaptiveMotion};
  constexpr unsigned frames = 64;
  const auto slash = Painted(*atlas.Find(U'/'));
  std::ostringstream diagnostics;
  diagnostics << "{\"calibration\":\"synthetic-unit-masks-not-installed-font\","
              << "\"sampling\":\"same-4x8-nearest-lattice-quality2\","
              << "\"purpose\":\"switch-counts-retain-negative-cases-no-universal-jitter-claim\",\"cases\":[";
  bool comma = false;
  for (unsigned fixture = 0; fixture < names.size(); ++fixture) {
    for (const auto mode : modes) {
      const auto style = AdaptiveStyleForMode(mode);
      const auto budget = AdaptiveBudget(style, 2);
      RenderConfig config;
      config.filter = SamplingFilter::Nearest; config.quantizer = &colors;
      config.adaptive_atlas = &atlas; config.adaptive_quality = 2;
      IncrementalGlyphRenderer cache;
      TerminalCell previous{};
      std::array<Rgb8, kAtlasSamples> previous_source{};
      std::uint32_t random = 0x19d64c2bu + fixture * 101u;
      std::uint64_t source_fingerprint = 14695981039346656037ull;
      std::uint64_t glyph_switches = 0, colour_switches = 0, cell_switches = 0;
      std::uint64_t source_delta_squared = 0, error = 0, candidates = 0, scored = 0;
      std::uint64_t blocks = 0, braille = 0, printable = 0;
      unsigned maximum_candidates = 0, flat_early_outs = 0;
      std::array<unsigned, 5> families{};
      for (unsigned frame = 0; frame < frames; ++frame) {
        std::array<Rgb8, kAtlasSamples> samples{};
        for (unsigned y = 0; y < 8; ++y) for (unsigned x = 0; x < 4; ++x) {
          const auto index = static_cast<std::size_t>(y * 4 + x);
          Rgb8 value{};
          if (fixture == 0) value = slash[index];
          else if (fixture == 1) {
            const auto v = static_cast<std::uint8_t>(((x + y) & 1u) ? 123u : 133u);
            value = {v, v, v};
          } else if (fixture == 2) {
            value = x >= y / 2 ? Rgb8{245, 210, 165} : Rgb8{12, 35, 68};
          } else {
            // A whole source row advances every third frame; no previous cell
            // output contributes to the shifted stroke or the noise.
            value = slash[static_cast<std::size_t>(((y + frame / 3) % 8) * 4 + x)];
          }
          const auto perturb = [&](std::uint8_t channel) {
            random = random * 1664525u + 1013904223u;
            const int delta = static_cast<int>((random >> 24) % 3u) - 1;
            return static_cast<std::uint8_t>(std::clamp(int(channel) + delta, 0, 255));
          };
          samples[index] = {perturb(value.r), perturb(value.g), perturb(value.b)};
          for (const auto channel : {samples[index].r, samples[index].g, samples[index].b}) {
            source_fingerprint ^= channel; source_fingerprint *= 1099511628211ull;
          }
          if (frame) {
            const int r = int(samples[index].r) - previous_source[index].r;
            const int g = int(samples[index].g) - previous_source[index].g;
            const int b = int(samples[index].b) - previous_source[index].b;
            source_delta_squared += static_cast<unsigned>(r*r + g*g + b*b);
          }
        }
        AdaptiveFitStats stats;
        const auto cell = atlas.Fit(samples, colors, style, 2, &stats);
        const auto image = Image(samples);
        const auto full = RenderGlyphs(image.view(), transform, mode, config);
        Expect(full.at(0, 0) == cell, "structured-noise detached fit equals complete source rendering");
        Expect(cache.Render(image.view(), transform, mode, config) == full,
               "structured-noise and scrolling incremental/full equality");
        Expect(cache.Render(image.view(), transform, mode, config) == full &&
               cache.stats().reused_cells == 1, "structured-noise exact repeated-source reuse");
        auto reference_config = config; reference_config.adaptive_reference = true;
        Expect(RenderGlyphs(image.view(), transform, mode, reference_config) == full,
               "structured-noise optimized/unpruned complete-frame equality");
        structured_noise_reference_equalities += 4;
        Expect(stats.candidate_masks <= budget.total() &&
               stats.block_candidates <= budget.blocks &&
               stats.braille_candidates <= budget.braille &&
               stats.printable_candidates <= budget.printable,
               "structured-noise actual candidate counts obey family budgets");
        candidates += stats.candidate_masks; scored += stats.scored_masks;
        blocks += stats.block_candidates; braille += stats.braille_candidates;
        printable += stats.printable_candidates;
        maximum_candidates = std::max(maximum_candidates, stats.candidate_masks);
        flat_early_outs += stats.flat_early_out;
        ++families[static_cast<std::size_t>(AdaptiveFamily(cell.glyph))];
        error += ReconstructionError(samples, cell, atlas);
        if (frame) {
          glyph_switches += cell.glyph != previous.glyph;
          colour_switches += cell.foreground != previous.foreground || cell.background != previous.background;
          cell_switches += cell != previous;
        }
        previous = cell; previous_source = samples;
      }
      if (comma) diagnostics << ',';
      comma = true;
      diagnostics << "{\"fixture\":\"" << names[fixture] << "\",\"encoder\":\"" << GlyphModeName(mode)
                  << "\",\"frames\":" << frames << ",\"source_rgb_sequence_fnv1a64\":\""
                  << std::hex << std::setw(16) << std::setfill('0') << source_fingerprint << std::dec
                  << "\",\"glyph_switches\":" << glyph_switches << ",\"colour_switches\":" << colour_switches
                  << ",\"cell_switches\":" << cell_switches << ",\"source_delta_squared\":" << source_delta_squared
                  << ",\"reconstruction_error_squared\":" << error << ",\"evaluated_candidates\":" << candidates
                  << ",\"scored_masks\":" << scored << ",\"maximum_candidates\":" << maximum_candidates
                  << ",\"flat_early_outs\":" << flat_early_outs
                  << ",\"candidate_families\":{\"block\":" << blocks << ",\"braille\":" << braille
                  << ",\"printable\":" << printable << "},\"selected_families\":{\"unsupported\":" << families[0]
                  << ",\"flat\":" << families[1] << ",\"block\":" << families[2]
                  << ",\"braille\":" << families[3] << ",\"printable\":" << families[4] << "}}";
    }
  }
  diagnostics << "]}";
  structured_noise_diagnostics = diagnostics.str();
}

void TestIncrementalSourceChanges() {
  const auto atlas = TestAtlas();
  constexpr int width = 83, height = 71;
  constexpr std::size_t stride = width * 4 + 20;
  std::vector<std::uint8_t> bytes(stride * height, 0x5a);
  std::uint32_t random = 0x4f721fc1u;
  for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
    const auto i = static_cast<std::size_t>(y) * stride + x * 4u;
    random = random * 1664525u + 1013904223u;
    bytes[i] = static_cast<std::uint8_t>(random >> 24);
    bytes[i + 1] = static_cast<std::uint8_t>((x * 17 + y * 3) & 255);
    bytes[i + 2] = static_cast<std::uint8_t>((x * 7 + y * 19) & 255);
    bytes[i + 3] = static_cast<std::uint8_t>((x % 13) ? 255 : 117);
  }
  const ImageView view{bytes.data(), width, height, stride, PixelFormat::BGRA8};
  ModeQuantizer rgb(ColorMode::Rgb1024), indexed(ColorMode::Indexed16);
  for (auto mode : {GlyphMode::AdaptiveUi, GlyphMode::AdaptiveDetail, GlyphMode::AdaptiveMotion}) {
    for (auto filter : {SamplingFilter::Nearest, SamplingFilter::BoxAverage, SamplingFilter::LinearBox}) {
      for (double aspect : {0.37, 0.5, 0.83}) {
        const auto transform = ViewportTransform::Create({19, 13, 1, width, height, aspect, FitMode::Contain});
        IncrementalGlyphRenderer cache;
        RenderConfig config;
        config.filter = filter; config.alpha_background = {13, 29, 43};
        config.adaptive_atlas = &atlas;
        for (unsigned frame = 0; frame < 8; ++frame) {
          // Tile boundaries, alpha, padding, indexed representation, calibration
          // removal, quality, and multiple coalesced mutations all vary.
          if (frame == 1) bytes[31 * stride + 31 * 4 + 1] ^= 127;
          if (frame == 2) bytes[32 * stride + 32 * 4 + 3] ^= 255;
          if (frame == 3) { bytes[7 * stride + 4] ^= 63; bytes[64 * stride + 64 * 4] ^= 240; }
          if (frame == 4) config.quantizer = &rgb;
          if (frame == 5) { config.adaptive_atlas = nullptr; config.adaptive_quality = 0; }
          if (frame == 6) { config.quantizer = &indexed; config.adaptive_quality = 2; }
          if (frame == 7) bytes[width * 4] ^= 255; // padding only
          const auto full = RenderGlyphs(view, transform, mode, config);
          Expect(cache.Render(view, transform, mode, config) == full, "incremental equals full for source/config transitions");
          ++equality_frames;
          Expect(cache.Render(view, transform, mode, config) == full && cache.stats().reused_cells == full.size(),
                 "identical source reuses every cell under declared adaptive semantics");
          ++equality_frames;
        }
      }
    }
  }
  const auto transform = ViewportTransform::Create({19, 13, 1, width, height, 0.5, FitMode::Contain});
  IncrementalGlyphRenderer cache;
  RenderConfig config; config.adaptive_atlas = &atlas;
  const auto first = cache.Render(view, transform, GlyphMode::AdaptiveUi, config);
  auto altered_masks = atlas.masks();
  altered_masks[1].coverage[0] ^= 63;
  AdaptiveGlyphAtlas altered(std::move(altered_masks)); config.adaptive_atlas = &altered;
  Expect(cache.Render(view, transform, GlyphMode::AdaptiveUi, config) == RenderGlyphs(view, transform, GlyphMode::AdaptiveUi, config) &&
         cache.stats().full_render, "same-sized changed calibration invalidates cached cells");
  config.adaptive_quality = 3;
  bool rejected = false;
  try { (void)cache.Render(view, transform, GlyphMode::AdaptiveUi, config); }
  catch (const std::invalid_argument&) { rejected = true; }
  Expect(rejected, "invalid adaptive quality cannot publish a cache state");
  config.adaptive_quality = 1; config.adaptive_atlas = &atlas;
  Expect(cache.Render(view, transform, GlyphMode::AdaptiveUi, config) == first, "valid cache recovery after rejected settings");
  config.adaptive_reference = true;
  const auto reference = cache.Render(view, transform, GlyphMode::AdaptiveUi, config);
  Expect(cache.stats().full_render && reference == first &&
         reference == RenderGlyphs(view, transform, GlyphMode::AdaptiveUi, config),
         "switch to unpruned oracle invalidates cache and preserves complete frame");
  config.adaptive_reference = false;
  Expect(cache.Render(view, transform, GlyphMode::AdaptiveUi, config) == reference && cache.stats().full_render,
         "switch back from oracle invalidates cache and preserves complete frame");
}

}  // namespace

int main() {
  try {
    TestModeAndWidthContracts();
    TestGeometricMaskOracle();
    TestMeasuredFamiliesAndBudgets();
    TestSaturatedEndpointFit();
    TestEndpointRoundingIdentity();
    TestConservativeRoundingBound();
    TestUnprunedFitterOracle();
    TestIndependentSourceCellMapping();
    TestJitterAndNoHistory();
    TestStructuredNoiseAndScrolling();
    TestIncrementalSourceChanges();
    std::cout << "{\"suite\":\"adaptive-glyph-v1\",\"passed\":true,\"assertions\":" << checks
              << ",\"full_reference_equalities\":" << equality_frames
              << ",\"unpruned_fitter_equalities\":" << fitter_equalities
              << ",\"endpoint_rounding_equalities\":" << endpoint_rounding_equalities
              << ",\"lower_bound_rejections_exercised\":" << lower_bound_rejections
              << ",\"flat_jitter_legacy_glyph_switches\":" << legacy_jitter_switches
              << ",\"flat_jitter_adaptive_glyph_switches\":" << adaptive_jitter_switches
              << ",\"structured_noise_reference_equalities\":" << structured_noise_reference_equalities
              << ",\"structured_noise\":" << structured_noise_diagnostics << "}\n";
  } catch (const std::exception& error) {
    std::cerr << "adaptive glyph test failed after " << checks << " assertions: " << error.what() << '\n';
    return 1;
  }
}
