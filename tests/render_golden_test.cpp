#include <array>
#include <bit>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <initializer_list>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "render/halfblock_renderer.h"
#include "render/ppm_loader.h"

namespace {

using asciiomium::render::ColorMode;
using asciiomium::render::FitMode;
using asciiomium::render::ImageBuffer;
using asciiomium::render::ImageView;
using asciiomium::render::PixelFormat;
using asciiomium::render::RenderConfig;
using asciiomium::render::RenderHalfBlock;
using asciiomium::render::Rgb8;
using asciiomium::render::Rgba8;
using asciiomium::render::SamplingFilter;
using asciiomium::render::TerminalCell;
using asciiomium::render::TerminalColor;
using asciiomium::render::TerminalColorKind;

[[noreturn]] void Fail(const std::string& message) {
  throw std::runtime_error(message);
}

void Expect(bool condition, const std::string& message) {
  if (!condition) {
    Fail(message);
  }
}

void ExpectColor(const TerminalColor& actual,
                 Rgb8 expected,
                 const std::string& label) {
  if (actual.rgb != expected) {
    Fail(label + " expected (" + std::to_string(expected.r) + "," +
         std::to_string(expected.g) + "," + std::to_string(expected.b) +
         ") got (" + std::to_string(actual.rgb.r) + "," +
         std::to_string(actual.rgb.g) + "," +
         std::to_string(actual.rgb.b) + ")");
  }
}

ImageBuffer MakeImage(int width,
                      int height,
                      std::initializer_list<Rgba8> pixels) {
  const auto expected = static_cast<std::size_t>(width) *
                        static_cast<std::size_t>(height);
  Expect(pixels.size() == expected, "MakeImage pixel count mismatch");
  std::vector<std::uint8_t> bytes;
  bytes.reserve(expected * 4u);
  for (const auto pixel : pixels) {
    bytes.push_back(pixel.r);
    bytes.push_back(pixel.g);
    bytes.push_back(pixel.b);
    bytes.push_back(pixel.a);
  }
  return ImageBuffer(width, height, std::move(bytes));
}

void TestFixtureExactHalfBlockMapping() {
  const auto fixture = std::filesystem::path(ASCIIOMIUM_SOURCE_DIR) /
                       "fixtures" / "render" / "quad_2x4.ppm";
  const auto image = asciiomium::render::LoadPpmP3(fixture);

  RenderConfig config;
  config.filter = SamplingFilter::Nearest;
  const auto frame = RenderHalfBlock(image.view(), {2, 2}, config);

  Expect(frame.columns() == 2 && frame.rows() == 2, "fixture frame geometry");
  Expect(frame.size() == 4, "fixture frame cell count");

  const TerminalCell expected00{
      asciiomium::render::kUpperHalfBlock,
      TerminalColor::Rgb({255, 0, 0}), TerminalColor::Rgb({0, 0, 255})};
  const TerminalCell expected10{
      asciiomium::render::kUpperHalfBlock,
      TerminalColor::Rgb({0, 255, 0}), TerminalColor::Rgb({255, 255, 255})};
  const TerminalCell expected01{
      asciiomium::render::kUpperHalfBlock,
      TerminalColor::Rgb({0, 0, 0}), TerminalColor::Rgb({255, 0, 255})};
  const TerminalCell expected11{
      asciiomium::render::kUpperHalfBlock,
      TerminalColor::Rgb({255, 255, 0}), TerminalColor::Rgb({0, 255, 255})};
  Expect(frame.at(0, 0) == expected00, "fixture cell 0,0");
  Expect(frame.at(1, 0) == expected10, "fixture cell 1,0");
  Expect(frame.at(0, 1) == expected01, "fixture cell 0,1");
  Expect(frame.at(1, 1) == expected11, "fixture cell 1,1");
}

void TestBoxAverage() {
  const auto image = MakeImage(
      2, 2, {{255, 0, 0, 255}, {0, 255, 0, 255},
             {0, 0, 255, 255}, {255, 255, 255, 255}});
  RenderConfig config;
  config.filter = SamplingFilter::BoxAverage;
  const auto frame = RenderHalfBlock(image.view(), {1, 1}, config);
  ExpectColor(frame.at(0, 0).foreground, {128, 128, 0},
              "box average upper");
  ExpectColor(frame.at(0, 0).background, {128, 128, 255},
              "box average lower");
}

void TestAlphaCompositing() {
  const auto image = MakeImage(
      1, 2, {{255, 0, 0, 128}, {0, 255, 0, 0}});
  RenderConfig config;
  config.filter = SamplingFilter::Nearest;
  config.alpha_background = {0, 0, 255};
  const auto frame = RenderHalfBlock(image.view(), {1, 1}, config);
  ExpectColor(frame.at(0, 0).foreground, {128, 0, 127},
              "alpha upper");
  ExpectColor(frame.at(0, 0).background, {0, 0, 255},
              "alpha transparent lower");
}

void TestBgraView() {
  const std::vector<std::uint8_t> bgra = {
      0, 0, 255, 255,
      0, 255, 0, 255,
  };
  const ImageView view{bgra.data(), 1, 2, 4, PixelFormat::BGRA8};
  RenderConfig config;
  config.filter = SamplingFilter::Nearest;
  const auto frame = RenderHalfBlock(view, {1, 1}, config);
  ExpectColor(frame.at(0, 0).foreground, {255, 0, 0}, "BGRA upper");
  ExpectColor(frame.at(0, 0).background, {0, 255, 0}, "BGRA lower");
}

void TestOddSourceMapping() {
  std::vector<std::uint8_t> bytes;
  bytes.reserve(3u * 3u * 4u);
  for (int y = 0; y < 3; ++y) {
    for (int x = 0; x < 3; ++x) {
      bytes.push_back(static_cast<std::uint8_t>(x + y * 10));
      bytes.push_back(0);
      bytes.push_back(0);
      bytes.push_back(255);
    }
  }
  const ImageBuffer image(3, 3, std::move(bytes));
  RenderConfig config;
  config.filter = SamplingFilter::Nearest;
  const auto frame = RenderHalfBlock(image.view(), {1, 1}, config);
  ExpectColor(frame.at(0, 0).foreground, {1, 0, 0},
              "odd mapping upper centre");
  ExpectColor(frame.at(0, 0).background, {21, 0, 0},
              "odd mapping lower centre");
}

void TestTinySourceUpscale() {
  const auto image = MakeImage(1, 1, {{7, 8, 9, 255}});
  RenderConfig config;
  config.filter = SamplingFilter::BoxAverage;
  const auto frame = RenderHalfBlock(image.view(), {3, 2}, config);
  Expect(frame.size() == 6, "tiny upscale size");
  for (const auto& cell : frame.cells()) {
    ExpectColor(cell.foreground, {7, 8, 9}, "tiny upscale foreground");
    ExpectColor(cell.background, {7, 8, 9}, "tiny upscale background");
  }
}

void TestContainCellAspectLetterbox() {
  const auto image = MakeImage(
      2, 1, {{255, 0, 0, 255}, {255, 0, 0, 255}});
  RenderConfig config;
  config.filter = SamplingFilter::Nearest;
  config.fit_mode = FitMode::Contain;
  config.cell_aspect = 1.0;
  config.alpha_background = {0, 0, 0};

  const auto frame = RenderHalfBlock(image.view(), {2, 2}, config);
  for (int column = 0; column < 2; ++column) {
    ExpectColor(frame.at(column, 0).foreground, {0, 0, 0},
                "contain top letterbox");
    ExpectColor(frame.at(column, 0).background, {255, 0, 0},
                "contain first content sample");
    ExpectColor(frame.at(column, 1).foreground, {255, 0, 0},
                "contain second content sample");
    ExpectColor(frame.at(column, 1).background, {0, 0, 0},
                "contain bottom letterbox");
  }
}

class FixedQuantizer final : public asciiomium::render::ColorQuantizer {
 public:
  TerminalColor Quantize(Rgb8) const noexcept override {
    return TerminalColor::Rgb({1, 2, 3});
  }
  ColorMode mode() const noexcept override { return ColorMode::TrueColor; }
};

void TestQuantizerInterface() {
  const auto image = MakeImage(1, 1, {{200, 100, 50, 255}});
  FixedQuantizer quantizer;
  RenderConfig config;
  config.filter = SamplingFilter::Nearest;
  config.quantizer = &quantizer;
  const auto frame = RenderHalfBlock(image.view(), {1, 1}, config);
  ExpectColor(frame.at(0, 0).foreground, {1, 2, 3}, "quantized foreground");
  ExpectColor(frame.at(0, 0).background, {1, 2, 3}, "quantized background");
}

void TestIndexedModeDoesNotChangeGlyphGeometry() {
  const auto image = MakeImage(
      1, 2, {{255, 0, 0, 255}, {0, 255, 0, 255}});
  asciiomium::render::ModeQuantizer indexed(ColorMode::Indexed16);
  RenderConfig config;
  config.filter = SamplingFilter::Nearest;
  config.quantizer = &indexed;
  const auto frame = RenderHalfBlock(image.view(), {1, 1}, config);

  Expect(frame.columns() == 1 && frame.rows() == 1,
         "indexed mode preserves geometry");
  Expect(frame.at(0, 0).glyph == asciiomium::render::kUpperHalfBlock,
         "indexed mode preserves glyph");
  Expect(frame.at(0, 0).foreground.kind == TerminalColorKind::Indexed,
         "indexed foreground representation");
  Expect(frame.at(0, 0).background.kind == TerminalColorKind::Indexed,
         "indexed background representation");
  Expect(frame.at(0, 0).foreground.index == 9,
         "bright red maps to canonical xterm index 9");
  Expect(frame.at(0, 0).background.index == 10,
         "bright green maps to canonical xterm index 10");
}

void TestHardBoundsAndDeterminism() {
  const auto image = MakeImage(
      2, 2, {{1, 2, 3, 255}, {4, 5, 6, 255},
             {7, 8, 9, 255}, {10, 11, 12, 255}});
  RenderConfig config;
  config.filter = SamplingFilter::BoxAverage;
  const auto first = RenderHalfBlock(image.view(), {2, 3}, config);
  const auto second = RenderHalfBlock(image.view(), {2, 3}, config);
  Expect(first == second, "renderer must be deterministic");
  Expect(first.size() == 6, "hard viewport cell count");
  Expect(first.try_cell(-1, 0) == nullptr, "negative column clipped");
  Expect(first.try_cell(2, 0) == nullptr, "right edge clipped");
  Expect(first.try_cell(0, 3) == nullptr, "bottom edge clipped");

  bool threw = false;
  try {
    (void)first.at(2, 0);
  } catch (const std::out_of_range&) {
    threw = true;
  }
  Expect(threw, "out-of-bounds at() must throw");
}

void TestSpatialGlyphModes() {
  using namespace asciiomium::render;
  using asciiomium::geometry::ViewportConfig;
  using asciiomium::geometry::ViewportTransform;
  GlyphMode parsed = GlyphMode::HalfBlock;
  Expect(TryParseGlyphMode("quadrant", &parsed) && parsed == GlyphMode::Quadrant,
         "quadrant parser");
  Expect(!TryParseGlyphMode("bad", &parsed) && parsed == GlyphMode::Quadrant,
         "invalid parser preserves value");
  Expect(!TryParseGlyphMode("braille", nullptr), "null parser target");
  const Rgb8 a{11, 23, 41}, b{247, 212, 171};
  // Independent row-major Unicode mapping oracle, including every mask.
  constexpr char32_t quadrant[16] = {
      U' ', 0x2598, 0x259d, 0x2580, 0x2596, 0x258c, 0x259e, 0x259b,
      0x2597, 0x259a, 0x2590, 0x259c, 0x2584, 0x2599, 0x259f, 0x2588};
  constexpr unsigned braille[8] = {1, 8, 2, 16, 4, 32, 64, 128};
  for (const auto mode : {GlyphMode::Quadrant, GlyphMode::Braille}) {
    const int rows = mode == GlyphMode::Quadrant ? 2 : 4;
    const unsigned full = (1u << (rows * 2)) - 1;
    const auto transform = ViewportTransform::Create({1, 1, 0, 2, rows, 0.5, FitMode::Stretch});
    for (unsigned mask = 0; mask <= full; ++mask) {
      std::vector<std::uint8_t> bytes;
      for (int i = 0; i < rows * 2; ++i) {
        const auto p = (mask & (1u << i)) ? a : b;
        bytes.insert(bytes.end(), {p.r, p.g, p.b, 255});
      }
      const ImageBuffer image(2, rows, std::move(bytes));
      RenderConfig config;
      config.filter = SamplingFilter::BoxAverage;
      const auto result = RenderGlyphs(image.view(), transform, mode, config);
      Expect(result == RenderGlyphs(image.view(), transform, mode, config), "spatial determinism");
      const auto& cell = result.at(0, 0);
      unsigned actual = 0;
      if (cell.glyph != U' ') {
        if (mode == GlyphMode::Quadrant) {
          bool found = false;
          for (unsigned k = 0; k < 16; ++k) {
            if (cell.glyph == quadrant[k]) { actual = k; found = true; break; }
          }
          Expect(found, "known quadrant");
        } else {
          Expect(cell.glyph >= 0x2800 && cell.glyph <= 0x28ff, "known Braille");
          const unsigned dots = static_cast<unsigned>(cell.glyph - 0x2800);
          for (unsigned i = 0; i < 8; ++i)
            if (dots & braille[i]) actual |= 1u << i;
        }
      }
      Expect(DecodeSpatialGlyph(cell.glyph, mode) == static_cast<int>(actual), "SVG mask decoder");
      for (int i = 0; i < rows * 2; ++i) {
        ExpectColor((actual & (1u << i)) ? cell.foreground : cell.background,
                    (mask & (1u << i)) ? a : b, "two-colour reconstruction");
      }
      Expect(RenderGlyphs(image.view(), transform, GlyphMode::HalfBlock, config) ==
             RenderHalfBlock(image.view(), transform, config), "halfblock exact delegation");
    }
  }

  const auto solid = MakeImage(1, 1, {{200, 100, 50, 0}});
  RenderConfig config;
  config.alpha_background = {11, 22, 33};
  const auto reserved = ViewportTransform::Create({2, 3, 1, 1, 1, 0.5, FitMode::Contain});
  const auto result = RenderGlyphs(solid.view(), reserved, GlyphMode::Braille, config);
  for (const auto& cell : result.cells()) {
    Expect(cell.glyph == U' ', "transparent/reserved blank");
    ExpectColor(cell.background, config.alpha_background, "transparent/reserved colour");
  }

  const std::vector<std::uint8_t> bgra{
      0,0,255,255, 255,0,0,255, 255,0,0,255, 0,0,255,255};
  const ImageView view{bgra.data(), 2, 2, 8, PixelFormat::BGRA8};
  const auto transform = ViewportTransform::Create({1, 1, 0, 2, 2, 0.5, FitMode::Stretch});
  ModeQuantizer indexed(ColorMode::Indexed16);
  config.quantizer = &indexed;
  config.filter = SamplingFilter::Nearest;
  const auto cell = RenderGlyphs(view, transform, GlyphMode::Quadrant, config).at(0,0);
  Expect(cell.foreground.is_indexed() && cell.background.is_indexed(), "indexed metadata");
  const unsigned mask = static_cast<unsigned>(DecodeSpatialGlyph(cell.glyph, GlyphMode::Quadrant));
  ExpectColor((mask & 1) ? cell.foreground : cell.background, {255,0,0}, "BGRA red");
  ExpectColor((mask & 2) ? cell.foreground : cell.background, {0,0,255}, "BGRA blue");
  bool threw = false;
  try { (void)RenderGlyphs(solid.view(), transform, GlyphMode::Quadrant); }
  catch (const std::invalid_argument&) { threw = true; }
  Expect(threw, "mismatched geometry rejected");
}

void TestIncrementalGlyphs() {
  using namespace asciiomium::render;
  using asciiomium::geometry::ViewportTransform;
  constexpr int w = 131, h = 73;
  constexpr std::size_t stride = w * 4u + 13u;
  std::vector<std::uint8_t> pixels(stride * h);
  std::uint32_t rng = 0x12345678u;
  auto random = [&] { rng = rng * 1664525u + 1013904223u; return rng >> 24; };
  for (auto& p : pixels) p = static_cast<std::uint8_t>(random());
  const ImageView image{pixels.data(), w, h, stride, PixelFormat::BGRA8};
  const auto contain = ViewportTransform::Create({39, 19, 1, w, h, 0.63, FitMode::Contain});
  const auto stretch = ViewportTransform::Create({33, 21, 0, w, h, 0.5, FitMode::Stretch});
  ModeQuantizer color(ColorMode::Rgb1024), indexed(ColorMode::Indexed256);
  for (const auto mode : {GlyphMode::HalfBlock, GlyphMode::Quadrant, GlyphMode::Braille}) {
    for (const auto filter : {SamplingFilter::Nearest, SamplingFilter::BoxAverage}) {
      IncrementalGlyphRenderer cache;
      RenderConfig config;
      config.filter = filter;
      config.quantizer = &color;
      const auto compare = [&](const ViewportTransform& transform, GlyphMode glyph) {
        auto out = cache.Render(image, transform, glyph, config);
        Expect(out == RenderGlyphs(image, transform, glyph, config), "incremental exact reference");
        Expect(cache.stats().sampled_cells + cache.stats().reused_cells == out.size(),
               "incremental cell accounting");
      };
      compare(contain, mode);
      Expect(cache.stats().full_render, "initial full render");
      compare(contain, mode);
      Expect(cache.stats().sampled_cells == 0 && cache.stats().reused_cells == 39u * 19u,
             "identical source reuse");
      for (int step = 0; step < 24; ++step) {
        const int x = (step * 31 + 31) % w, y = (step * 17 + 31) % h;
        pixels[static_cast<std::size_t>(y) * stride + static_cast<std::size_t>(x) * 4u + step % 4] ^= 255;
        // Change a distant pixel before the next render (coalesced source updates).
        if (step % 3 == 0) pixels[static_cast<std::size_t>(h-1-y) * stride + (w-1-x)*4u] ^= 127;
        compare(contain, mode);
      }
      compare(stretch, mode);
      Expect(cache.stats().full_render, "geometry invalidates cache");
      config.quantizer = &indexed;
      compare(stretch, mode);
      Expect(cache.stats().full_render, "colour mode invalidates cache");
      config.alpha_background = {1, 2, 3};
      compare(stretch, mode);
      Expect(cache.stats().full_render, "background invalidates cache");
      compare(stretch, GlyphMode::HalfBlock);
      cache.Reset();
      compare(stretch, mode);
      Expect(cache.stats().full_render, "reset invalidates cache");
      // A dense change must use the full reference fallback.
      for (auto& p : pixels) p ^= 255;
      compare(stretch, mode);
      Expect(cache.stats().full_render, "dense source fallback");
      FixedQuantizer custom;
      config.quantizer = &custom;
      compare(stretch, mode);
      compare(stretch, mode);
      Expect(cache.stats().full_render, "unknown quantiser cannot reuse stale cells");
    }
  }
}
void TestExactMaskOptimization() {
  using namespace asciiomium::render;
  using asciiomium::geometry::ViewportTransform;
  std::uint32_t seed=12345;
  const auto random=[&]{ seed=seed*1664525u+1013904223u; return static_cast<std::uint8_t>(seed>>24); };
  for(const auto mode:{GlyphMode::Quadrant,GlyphMode::Braille}) {
    const int height=mode==GlyphMode::Quadrant?2:4;
    const unsigned n=static_cast<unsigned>(height*2),full=(1u<<n)-1u;
    const auto transform=ViewportTransform::Create({1,1,0,2,height,0.5,FitMode::Stretch});
    for(int iteration=0;iteration<256;++iteration) {
      std::array<Rgb8,8> pixels{};
      std::vector<std::uint8_t> bytes;
      for(unsigned i=0;i<n;++i) {
        pixels[i]={random(),random(),random()};
        bytes.insert(bytes.end(),{pixels[i].r,pixels[i].g,pixels[i].b,255});
      }
      const auto mean=[&](unsigned mask) {
        unsigned r=0,g=0,b=0,count=0;
        for(unsigned i=0;i<n;++i) if(mask&(1u<<i)) {r+=pixels[i].r;g+=pixels[i].g;b+=pixels[i].b;++count;}
        return Rgb8{static_cast<std::uint8_t>((r+count/2)/count),
                    static_cast<std::uint8_t>((g+count/2)/count),
                    static_cast<std::uint8_t>((b+count/2)/count)};
      };
      const auto error=[&](unsigned mask,Rgb8 f,Rgb8 b) {
        unsigned cost=0;
        for(unsigned i=0;i<n;++i) {
          const auto q=mask&(1u<<i)?f:b;
          const int r=int(pixels[i].r)-q.r,g=int(pixels[i].g)-q.g,bl=int(pixels[i].b)-q.b;
          cost+=static_cast<unsigned>(2*r*r+4*g*g+bl*bl);
        }
        return cost;
      };
      unsigned best=0; Rgb8 bg=mean(full),fg=bg; unsigned best_cost=error(0,fg,bg);
      for(unsigned mask=1;mask<=(full>>1);++mask) {
        const auto f=mean(mask),b=mean(full^mask);
        const unsigned e=error(mask,f,b);
        if(e<best_cost) {best_cost=e;best=mask;fg=f;bg=b;if(!e)break;}
      }
      if(std::popcount(best)>int(n/2)) {best^=full;std::swap(fg,bg);}
      ImageBuffer image(2,height,std::move(bytes));
      const auto cell=RenderGlyphs(image.view(),transform,mode).at(0,0);
      Expect(DecodeSpatialGlyph(cell.glyph,mode)==int(best) ||
             (fg==bg && cell.glyph==U' '),"mask optimization exact original enumeration");
      ExpectColor(cell.foreground,fg,"exact optimized fg");
      ExpectColor(cell.background,bg,"exact optimized bg");
    }
  }
}
void TestVisualExperiments() {
  using namespace asciiomium::render;
  using asciiomium::geometry::ViewportTransform;
  const auto image=MakeImage(2,2,{{0,0,0,255},{255,255,255,255},
                                  {0,0,0,255},{255,255,255,255}});
  RenderConfig config; config.filter=SamplingFilter::LinearBox;
  const auto t=ViewportTransform::Create({1,1,0,2,2,0.5,FitMode::Stretch});
  const auto linear=RenderGlyphs(image.view(),t,GlyphMode::HalfBlock,config);
  ExpectColor(linear.at(0,0).foreground,{188,188,188},"linear-light mean");
  const auto baseline=RenderHalfBlock(image.view(),t);
  ExpectColor(baseline.at(0,0).foreground,{128,128,128},"encoded mean unchanged");
  OklabQuantizer lab(ColorMode::Indexed16);
  Expect(lab.Quantize({0,0,0}).index==0 && lab.Quantize({255,255,255}).index==15,"Oklab endpoints");
  Expect(lab.Quantize({40,125,220}).is_indexed(),"Oklab indexed metadata");
  config.quantizer=&lab; config.dither_strength=12;
  Expect(RenderGlyphs(image.view(),t,GlyphMode::Quadrant,config)==
         RenderGlyphs(image.view(),t,GlyphMode::Quadrant,config),"fixed dither determinism");
  GlyphMask blank, slash; slash.glyph=U'/';
  for(int y=0;y<kAtlasRows;++y) slash.coverage[static_cast<std::size_t>(y*kAtlasColumns+3-y/2)]=255;
  GlyphAtlas atlas({blank,slash});
  ModeQuantizer truecolor(ColorMode::TrueColor);
  std::array<Rgb8,kAtlasSamples> samples{};
  std::vector<std::uint8_t> data;
  const Rgb8 fg{240,70,30},bg{18,50,110};
  for(int i=0;i<kAtlasSamples;++i) {
    samples[i]=BlendCoverage(fg,bg,slash.coverage[i]);
    auto p=samples[i]; data.insert(data.end(),{p.r,p.g,p.b,255});
  }
  const auto fit=atlas.Fit(samples,truecolor);
  Expect(fit.glyph==U'/',"measured mask fit");
  ExpectColor(fit.foreground,fg,"atlas exact fg"); ExpectColor(fit.background,bg,"atlas exact bg");
  const ImageBuffer atlasImage(kAtlasColumns,kAtlasRows,std::move(data));
  const auto atransform=ViewportTransform::Create({1,1,0,kAtlasColumns,kAtlasRows,0.5,FitMode::Stretch});
  config={};config.atlas=&atlas;
  const auto actual=RenderGlyphs(atlasImage.view(),atransform,GlyphMode::Atlas,config);
  Expect(actual.at(0,0)==fit,"atlas geometry match");
  IncrementalGlyphRenderer cache;
  Expect(cache.Render(atlasImage.view(),atransform,GlyphMode::Atlas,config)==actual,"atlas cache first");
  Expect(cache.Render(atlasImage.view(),atransform,GlyphMode::Atlas,config)==actual &&
         cache.stats().reused_cells==1,"atlas cache reuse");
  slash.coverage[0]=255;
  GlyphAtlas other({blank,slash});config.atlas=&other;
  Expect(cache.Render(atlasImage.view(),atransform,GlyphMode::Atlas,config)==
         RenderGlyphs(atlasImage.view(),atransform,GlyphMode::Atlas,config) &&
         cache.stats().full_render,"atlas mask identity invalidates cache");
  bool rejected=false; try { GlyphAtlas invalid({blank,blank}); } catch(const std::invalid_argument&) {rejected=true;}
  Expect(rejected,"duplicate atlas rejected");
}

}  // namespace

int main() {
  try {
    TestFixtureExactHalfBlockMapping();
    TestBoxAverage();
    TestAlphaCompositing();
    TestBgraView();
    TestOddSourceMapping();
    TestTinySourceUpscale();
    TestContainCellAspectLetterbox();
    TestQuantizerInterface();
    TestIndexedModeDoesNotChangeGlyphGeometry();
    TestHardBoundsAndDeterminism();
    TestSpatialGlyphModes();
    TestIncrementalGlyphs();
    TestExactMaskOptimization();
    TestVisualExperiments();
  } catch (const std::exception& error) {
    std::cerr << "render golden test failed: " << error.what() << '\n';
    return 1;
  }

  std::cout << "renderer golden tests passed\n";
  return 0;
}
