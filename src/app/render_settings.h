#pragma once
#include <string>
#include <string_view>
#include "render/halfblock_renderer.h"

namespace asciiomium::app {
// Rendering preferences only: never URL/profile/permission/download state.
struct RenderSettings {
  render::GlyphMode glyph_mode = render::GlyphMode::HalfBlock;
  render::ColorMode color_mode = render::ColorMode::Rgb1024;
  render::SamplingFilter filter = render::SamplingFilter::BoxAverage;
  geometry::FitMode fit_mode = geometry::FitMode::Contain;
  double cell_aspect = 0.5;
  int fps = 20;
  bool differential_output = false, compact_output = false, deadline_pacing = false;
  bool incremental_render = false, perceptual_quantizer = false;
  int dither_strength = 0, adaptive_quality = 1, full_repaint_ms = 0;
  std::string render_profile = "reference", atlas_font = "Consolas";
  bool atlas_font_explicit = false;
  friend bool operator==(const RenderSettings&, const RenderSettings&) = default;
};
enum class SettingsAction { Inspect, Changed, Save, Invalid };
// Invalid input leaves result equal to current. The caller must additionally
// prepare font/quantizer resources before publishing settings and geometry.
[[nodiscard]] SettingsAction ParseRenderCommand(const RenderSettings& current,
    std::string_view command, RenderSettings* result, std::string* message);
[[nodiscard]] std::string DescribeRenderSettings(const RenderSettings& settings);
[[nodiscard]] std::string SerializeRenderSettings(const RenderSettings& settings);
[[nodiscard]] bool ParseRenderSettings(std::string_view bytes, RenderSettings* result, std::string* error);
[[nodiscard]] bool ApplyRenderProfile(std::string_view profile, RenderSettings* settings);
inline constexpr std::size_t kMaximumSettingsBytes = 4096;
inline constexpr std::string_view kRenderSettingsVersion = "asciiomium-render-settings-v1";
}  // namespace asciiomium::app
