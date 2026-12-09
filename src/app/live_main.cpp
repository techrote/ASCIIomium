#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "app/build_info.h"
#include "app/render_settings.h"
#include "app/windows_glyph_atlas.h"
#include "browser/cef_key_translator.h"
#include "app/resource_paths.h"
#include "browser/cef_pointer_translator.h"
#include "browser/browser_commands.h"
#include "browser/cef_profile.h"
#include "browser/cef_runtime_session.h"
#include "browser/private_process.h"
#include "browser/runtime_app.h"
#include "browser/fixture_observation.h"
#include "browser/osr_client.h"
#include "browser/popup_compositor.h"
#include "browser/source_frame.h"
#include "geometry/viewport_transform.h"
#include "include/cef_app.h"
#include "include/cef_browser.h"
#include "include/cef_version.h"
#include "include/cef_version_info.h"
#include "input/vt_input_parser.h"
#include "render/color_quantizer.h"
#include "render/halfblock_renderer.h"
#include "render/render_types.h"
#include "runtime/frame_scheduler.h"
#include "runtime/recent_performance.h"
#include "runtime/timing_series.h"
#include "runtime/telemetry.h"
#include "runtime/process_metrics.h"
#include "terminal/differential_frame_emitter.h"
#include "terminal/full_frame_emitter.h"
#include "terminal/terminal_sequences.h"
#include "terminal/terminal_session.h"

namespace {

using Clock = asciiomium::runtime::FrameScheduler::Clock;

struct Options : asciiomium::app::RenderSettings {
  std::string fixture = "motion-scroll";
  std::string url;
  int width = 960;
  int height = 540;
  int cef_fps = 60;
  int columns = 120;
  int rows = 40;
  int duration_ms = 0;
  int benchmark_duration_ms = 0;
  bool telemetry_enabled = true;
  int max_frames = 0;
  bool compare_emitter = false;
  bool verify_incremental = false;
  bool freeze = false;
  bool terminal_output = true;
  bool quiet = false;
  bool geometry_debug = false;
  bool input_debug = false;
  bool private_mode = false;
  std::filesystem::path profile;
  std::filesystem::path downloads;
  int wheel_delta = 120;
  std::string input_script;
  std::string input_hex;
  std::filesystem::path render_settings_file;
  std::filesystem::path report;
  std::filesystem::path evidence_svg;
  std::filesystem::path cells_output;
  std::filesystem::path vt_output;
  std::filesystem::path vt_transcript;
};

struct LiveEvidence {
  std::string url;
  std::string exit_reason = "unknown";
  bool load_complete = false;
  bool closed_cleanly = false;
  bool terminal_restored = false;
  bool terminal_acquisition_attempted = false;
  bool terminal_acquired = false;
  asciiomium::terminal::TerminalRestoreResult terminal_restoration;
  int http_status = 0;
  int load_error = 0;
  std::string load_error_text;
  std::string failed_url;
  bool private_mode = false;
  bool profile_cleanup = false;
  bool profile_cleanup_deferred = false;
  unsigned profile_cleanup_attempts = 0;
  int profile_cleanup_error = 0;
  asciiomium::browser::BrowserStatus browser_status;
  asciiomium::browser::CallbackStatus callback_status;
  double duration_seconds = 0.0;
  int runtime_result = 0;
  asciiomium::BuildInfo build_info;
  std::optional<asciiomium::runtime::ProcessMeasurement> process_measurement;
  asciiomium::browser::SourceFrameState measurement_source_start{};
  asciiomium::browser::SourceFrameState measurement_source_end{};
  std::uint64_t distinct_generations_rendered = 0;
  int terminal_columns = 0;
  int terminal_rows = 0;
  std::uint64_t popup_composited_frames = 0;
  std::uint64_t composition_copies_avoided = 0;
  std::uint64_t settings_changes = 0, settings_rejections = 0, geometry_invalidations = 0;
  bool final_frame_matches_configuration = false;
  asciiomium::runtime::TimingSeries acquisition_timing, composition_timing;
  asciiomium::runtime::TimingSeries renderer_timing, frame_timing, frame_interval_timing;
  asciiomium::runtime::TimingSeries cef_pump_timing;
  double cef_pump_max_ms = 0.0, frame_interval_max_ms = 0.0;
  std::optional<double> first_completed_frame_ms;
  std::string atlas_fingerprint;
  std::string atlas_model = "none";
  unsigned atlas_requested = 0, atlas_missing = 0, atlas_rejected_width = 0;
  int atlas_pixel_width = 0, atlas_pixel_height = 0;
  std::size_t atlas_glyph_count = 0;
  std::uint64_t incremental_sampled_cells = 0;
  std::uint64_t incremental_reused_cells = 0;
  std::uint64_t incremental_full_frames = 0;
  std::uint64_t incremental_verified_frames = 0;
  std::uint64_t incremental_inspected_tiles = 0;
  std::uint64_t incremental_changed_tiles = 0;
  std::uint64_t incremental_identical_source_frames = 0;
  asciiomium::runtime::TimingSeries incremental_renderer_timing;
  asciiomium::runtime::TimingSeries incremental_reference_timing;
  std::uint64_t loop_iterations = 0;
  std::uint64_t idle_iterations = 0;
  std::uint64_t input_decoded_events = 0;
  std::uint64_t input_unsupported_events = 0;
  std::uint64_t input_cef_events = 0;
  std::uint64_t pointer_decoded_events = 0;
  std::uint64_t pointer_cef_events = 0;
  std::uint64_t pointer_rejected_events = 0;
  bool input_script_sent = false;
  bool input_hex_sent = false;
  bool input_fixture_ready_observed = false;
  bool input_fixture_complete_observed = false;
  bool input_focus_observed = false;
  bool input_event_observed = false;
  bool input_value_observed = false;
  bool input_dom_observed = false;
  bool pointer_dom_observed = false;
  bool pointer_scroll_observed = false;
  bool input_paint_observed = false;
  std::uint64_t input_fixture_sequence = 0;
  std::string input_fixture_events;
  std::uint64_t input_generation_before = 0;
  std::uint64_t input_generation_after = 0;
  std::size_t last_vt_bytes = 0;
  std::uint64_t total_vt_bytes = 0;
  std::uint64_t vt_transcript_frames = 0;
  std::uint64_t empty_payload_frames = 0;
  std::uint64_t full_reconstructions = 0;
  std::uint64_t changed_cells = 0;
  std::uint64_t changed_runs = 0;
  std::uint64_t written_cells = 0;
  std::uint64_t emitted_runs = 0;
  std::uint64_t reference_full_bytes = 0;
  std::uint64_t reference_differential_bytes = 0;
  std::uint64_t geometry_generation = 0;
  std::uint64_t cef_resize_requests = 0;
  int sample_columns = 0;
  int sample_rows = 0;
  asciiomium::geometry::RectD content_sample_rect{};
  asciiomium::geometry::RectD content_terminal_rect{};
  asciiomium::browser::SourceFrameState source_state{};
  asciiomium::runtime::FrameSchedulerStats scheduler{};
  asciiomium::runtime::TimingSeries conversion_timing;
  asciiomium::runtime::TimingSeries serialization_timing;
  asciiomium::runtime::TimingSeries differential_planning_timing;
  asciiomium::runtime::TimingSeries differential_serialization_timing;
  asciiomium::runtime::TimingSeries full_reference_timing;
  asciiomium::runtime::TimingSeries write_timing;
};

bool ParseInt(std::string_view text, int minimum, int maximum, int* value) {
  int parsed = 0;
  const auto result =
      std::from_chars(text.data(), text.data() + text.size(), parsed);
  if (result.ec != std::errc{} || result.ptr != text.data() + text.size() ||
      parsed < minimum || parsed > maximum) {
    return false;
  }
  *value = parsed;
  return true;
}

bool ParseHexBytes(std::string_view text, std::string* bytes) {
  if (bytes == nullptr || text.empty() || (text.size() % 2) != 0) {
    return false;
  }

  auto nibble = [](char ch) -> int {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
  };

  std::string parsed;
  parsed.reserve(text.size() / 2);
  for (std::size_t i = 0; i < text.size(); i += 2) {
    const int high = nibble(text[i]);
    const int low = nibble(text[i + 1]);
    if (high < 0 || low < 0) {
      return false;
    }
    parsed.push_back(static_cast<char>((high << 4) | low));
  }
  *bytes = std::move(parsed);
  return true;
}

bool ParseFilter(std::string_view text,
                 asciiomium::render::SamplingFilter* filter) {
  if (text == "box" || text == "box-average") {
    *filter = asciiomium::render::SamplingFilter::BoxAverage;
    return true;
  }
  if (text == "linear-box") {
    *filter = asciiomium::render::SamplingFilter::LinearBox;
    return true;
  }
  if (text == "nearest") {
    *filter = asciiomium::render::SamplingFilter::Nearest;
    return true;
  }
  return false;
}

std::string_view FilterName(asciiomium::render::SamplingFilter filter) {
  switch (filter) {
    case asciiomium::render::SamplingFilter::Nearest:
      return "nearest";
    case asciiomium::render::SamplingFilter::BoxAverage:
      return "box";
    case asciiomium::render::SamplingFilter::LinearBox:
      return "linear-box";
  }
  return "unknown";
}

void PrintUsage() {
  std::cout
      << "Usage: asciiomium_live [options]\n"
      << "  --fixture NAME          index|flat-ui|colour-ramps|raster-imagery|motion-scroll|input-focus|creative-lab|render-lab|interaction|photograph\n"
      << "  --url URL               explicit URL instead of a bundled fixture\n"
      << "  --profile DIR           persistent profile (default LOCALAPPDATA/ASCIIomium/Profiles/Default)\n"
      << "  --private               isolated disposable profile; cannot combine with --profile\n"
      << "  --downloads DIR         opt in to downloads into unique DIR/download-*/download.bin\n"
      << "  --width N --height N    CEF viewport (default 960x540)\n"
      << "  --fps N                 terminal max FPS, 1..60 (default 20; useful 10/15/20/30)\n"
      << "  --cef-fps N             CEF windowless frame-rate cap, 1..60 (default 60)\n"
      << "  --colors MODE           true|16|256|512|1024 (default 1024)\n"
      << "  --render-profile NAME   text|photo|motion|art (place before explicit overrides)\n"
      << "                          reference|ui|detail|smooth add opt-in policies\n"
      << "  --render-settings FILE  explicit settings path; load if present, render save persists\n"
      << "  --pacing POLICY         completion|deadline (default completion)\n"
      << "  --quality N             adaptive candidate budget 0..2 (default 1)\n"
      << "  --glyph MODE            halfblock|quadrant|braille|atlas (default halfblock)\n"
      << "                          adaptive-ui|adaptive-detail|adaptive-motion\n"
      << "                          adaptive-ui|adaptive-detail|adaptive-motion (versioned opt-in)\n"
      << "  --incremental           reuse unchanged composited-source cells (opt-in)\n"
      << "  --verify-incremental    compare each incremental frame to full reference (adds work)\n"
      << "  --atlas-font NAME       explicit GDI font for atlas/adaptive (terminal match unverified)\n"
      << "  --quantizer MODE        baseline|oklab (default baseline; 5-bit lookup)\n"
      << "  --dither N              fixed ordered RGB offset, 0..32 (default 0)\n"
      << "  --filter MODE           box|nearest|linear-box (default box)\n"
      << "  --fit MODE              contain|stretch (default contain)\n"
      << "  --cell-aspect RATIO     cell width/height, 0.05..4 (default 0.5)\n"
      << "  --geometry-debug        log viewport generations and mappings to stderr\n"
      << "  --freeze                append ?freeze=1 to bundled fixture URL\n"
      << "  --duration-ms N         stop after N ms; 0 means until quit chord (default 0)\n"
      << "  --benchmark DURATION    bounded run, e.g. 30s, 500ms, 2m (100ms..60m)\n"
      << "                          writes --report, default benchmark.json; no --max-frames\n"
      << "  --telemetry on|off      stage timers/process counters (default on)\n"
      << "  --max-frames N          stop after N nonempty emitted frames; 0 means unlimited\n"
      << "  --emitter MODE          full|differential|compact (default full)\n"
      << "  --full-repaint-ms N     force screen reconstruction every N ms; 0 disables\n"
      << "  --compare-emitter       measure both emitters on identical frames (adds work)\n"
      << "  --no-terminal           serialize frames without acquiring a console (CI/benchmark)\n"
      << "  --columns N --rows N    logical target for --no-terminal (default 120x40)\n"
      << "  --report FILE.json      write live-run metrics\n"
      << "  --evidence-svg FILE     write ideal logical glyph coverage as SVG\n"
      << "  --cells-output FILE     export exact cells and coverage for independent replay\n"
      << "  --vt-output FILE        write the final full-frame VT payload verbatim\n"
      << "  --vt-transcript FILE    headless per-frame replay evidence, up to 2000 frames (adds work)\n"
      << "  --input-debug           log raw/decoded/CEF keyboard and pointer events\n"
      << "  --input-script TEXT     inject UTF-8 bytes through the parser (CI/test aid)\n"
      << "  --input-hex HEX         inject raw bytes as hexadecimal (CI/test aid)\n"
      << "  --wheel-delta N         CEF wheel delta per terminal notch, 1..1200 (default 120)\n"
      << "  --quiet                 suppress final one-line summary\n"
      << "\nCtrl+Alt+O opens commands; Enter submits, Escape cancels.\n"
      << "Commands: open URL | back | forward | reload | hard-reload | stop | status | repaint | quit\n"
      << "          find TEXT | find-next | find-prev | find-clear | zoom-in | zoom-out | zoom-reset\n"
      << "          copy | cut | paste | select-all | undo | redo | help\n"
      << "          render show | render KEY VALUE | render defaults | render save | perf\n"
      << "Ctrl+Alt+Q exits interactive browser mode. Ctrl+C is forwarded to CEF.\n";
}

bool ParseArgs(int argc, char** argv, Options* options) {
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg(argv[i]);
    if (arg == "--help" || arg == "-h") {
      PrintUsage();
      std::exit(0);
    }

    auto take_string = [&](std::string* destination) -> bool {
      if (i + 1 >= argc) return false;
      *destination = argv[++i];
      return true;
    };
    auto take_path = [&](std::filesystem::path* destination) -> bool {
      if (i + 1 >= argc) return false;
      *destination = std::filesystem::path(argv[++i]);
      return true;
    };
    auto take_int = [&](int minimum, int maximum, int* destination) -> bool {
      if (i + 1 >= argc ||
          !ParseInt(argv[i + 1], minimum, maximum, destination)) {
        return false;
      }
      ++i;
      return true;
    };

    if (arg == "--fixture") {
      if (!take_string(&options->fixture)) return false;
    } else if (arg == "--url") {
      if (!take_string(&options->url)) return false;
    } else if (arg == "--profile") {
      if (!take_path(&options->profile) || options->profile.empty()) return false;
    } else if (arg == "--downloads") {
      if (!take_path(&options->downloads) || options->downloads.empty()) return false;
    } else if (arg == "--private") {
      options->private_mode = true;
    } else if (arg == "--render-profile") {
      if (i + 1 >= argc || !asciiomium::app::ApplyRenderProfile(argv[++i], options)) return false;
    } else if (arg == "--render-settings") {
      if (!take_path(&options->render_settings_file) || options->render_settings_file.empty()) return false;
      std::error_code ec;
      if (std::filesystem::exists(options->render_settings_file, ec)) {
        const auto size = std::filesystem::file_size(options->render_settings_file, ec);
        if (ec || size > asciiomium::app::kMaximumSettingsBytes) return false;
        std::ifstream in(options->render_settings_file, std::ios::binary);
        std::string bytes(static_cast<std::size_t>(size), '\0');
        if (!in.read(bytes.data(), static_cast<std::streamsize>(bytes.size()))) return false;
        asciiomium::app::RenderSettings loaded; std::string error;
        if (!asciiomium::app::ParseRenderSettings(bytes, &loaded, &error)) return false;
        static_cast<asciiomium::app::RenderSettings&>(*options) = std::move(loaded);
      } else if (ec) return false;
    } else if (arg == "--pacing") {
      if (i + 1 >= argc) return false;
      const std::string_view policy(argv[++i]);
      if (policy != "completion" && policy != "deadline") return false;
      options->deadline_pacing = policy == "deadline";
    } else if (arg == "--quality") {
      if (!take_int(0, 2, &options->adaptive_quality)) return false;
    } else if (arg == "--width") {
      if (!take_int(1, 8192, &options->width)) return false;
    } else if (arg == "--height") {
      if (!take_int(1, 8192, &options->height)) return false;
    } else if (arg == "--fps") {
      if (!take_int(1, 60, &options->fps)) return false;
    } else if (arg == "--cef-fps") {
      if (!take_int(1, 60, &options->cef_fps)) return false;
    } else if (arg == "--columns") {
      if (!take_int(1, 1024, &options->columns)) return false;
    } else if (arg == "--rows") {
      if (!take_int(1, 512, &options->rows)) return false;
    } else if (arg == "--duration-ms") {
      if (!take_int(0, 3'600'000, &options->duration_ms)) return false;
    } else if (arg == "--benchmark") {
      if (i + 1 >= argc) return false;
      const auto duration = asciiomium::runtime::ParseBenchmarkDuration(argv[++i]);
      if (!duration) return false;
      options->benchmark_duration_ms = *duration;
    } else if (arg == "--telemetry") {
      if (i + 1 >= argc) return false;
      const std::string_view value(argv[++i]);
      if (value == "on") options->telemetry_enabled = true;
      else if (value == "off") options->telemetry_enabled = false;
      else return false;
    } else if (arg == "--emitter") {
      if (i + 1 >= argc) return false;
      const std::string_view mode(argv[++i]);
      if (mode == "differential" || mode == "compact") { options->differential_output = true; options->compact_output = mode == "compact"; }
      else if (mode == "full") { options->differential_output = false; options->compact_output = false; }
      else return false;
    } else if (arg == "--full-repaint-ms") {
      if (!take_int(0, 3'600'000, &options->full_repaint_ms)) return false;
      if (options->full_repaint_ms > 0 && options->full_repaint_ms < 100) return false;
    } else if (arg == "--compare-emitter") {
      options->compare_emitter = true;
    } else if (arg == "--max-frames") {
      if (!take_int(0, 1'000'000, &options->max_frames)) return false;
    } else if (arg == "--colors") {
      if (i + 1 >= argc ||
          !asciiomium::render::TryParseColorMode(argv[i + 1],
                                                 &options->color_mode)) {
        return false;
      }
      ++i;
    } else if (arg == "--glyph") {
      if (i + 1 >= argc || !asciiomium::render::TryParseGlyphMode(argv[i + 1], &options->glyph_mode)) return false;
      ++i;
    } else if (arg == "--atlas-font") {
      if (!take_string(&options->atlas_font)) return false;
      options->atlas_font_explicit = true;
    } else if (arg == "--quantizer") {
      if (i + 1 >= argc) return false;
      const std::string_view mode(argv[++i]);
      if (mode == "oklab") options->perceptual_quantizer = true;
      else if (mode == "baseline") options->perceptual_quantizer = false;
      else return false;
    } else if (arg == "--dither") {
      if (!take_int(0,32,&options->dither_strength)) return false;
    } else if (arg == "--incremental") {
      options->incremental_render = true;
    } else if (arg == "--verify-incremental") {
      options->incremental_render = true;
      options->verify_incremental = true;
    } else if (arg == "--filter") {
      if (i + 1 >= argc || !ParseFilter(argv[i + 1], &options->filter)) {
        return false;
      }
      ++i;
    } else if (arg == "--fit") {
      if (i + 1 >= argc ||
          !asciiomium::geometry::TryParseFitMode(argv[i + 1],
                                                 &options->fit_mode)) {
        return false;
      }
      ++i;
    } else if (arg == "--cell-aspect") {
      if (i + 1 >= argc ||
          !asciiomium::geometry::TryParseCellAspect(argv[i + 1],
                                                    &options->cell_aspect)) {
        return false;
      }
      ++i;
    } else if (arg == "--report") {
      if (!take_path(&options->report)) return false;
    } else if (arg == "--evidence-svg") {
      if (!take_path(&options->evidence_svg)) return false;
    } else if (arg == "--cells-output") {
      if (!take_path(&options->cells_output)) return false;
    } else if (arg == "--vt-transcript") {
      if (!take_path(&options->vt_transcript)) return false;
    } else if (arg == "--vt-output") {
      if (!take_path(&options->vt_output)) return false;
    } else if (arg == "--input-script") {
      if (!take_string(&options->input_script)) return false;
    } else if (arg == "--input-hex") {
      if (!take_string(&options->input_hex)) return false;
      std::string parsed;
      if (!ParseHexBytes(options->input_hex, &parsed)) return false;
    } else if (arg == "--wheel-delta") {
      if (!take_int(1, 1200, &options->wheel_delta)) return false;
    } else if (arg == "--input-debug") {
      options->input_debug = true;
    } else if (arg == "--freeze") {
      options->freeze = true;
    } else if (arg == "--no-terminal") {
      options->terminal_output = false;
    } else if (arg == "--quiet") {
      options->quiet = true;
    } else if (arg == "--geometry-debug") {
      options->geometry_debug = true;
    } else {
      return false;
    }
  }

  if (options->benchmark_duration_ms > 0) {
    if (options->max_frames != 0 ||
        (options->duration_ms != 0 && options->duration_ms != options->benchmark_duration_ms)) {
      return false;
    }
    options->duration_ms = options->benchmark_duration_ms;
    if (options->report.empty()) options->report = "benchmark.json";
  }

  // Headless/CI runs need a deterministic stop condition. Interactive terminal
  // mode may intentionally run forever until the browser-mode quit chord is
  // decoded (or a separate console-control shutdown occurs).
  if (!options->terminal_output && options->duration_ms == 0 &&
      options->max_frames == 0) {
    return false;
  }
  // An unchanged differential frame may emit zero bytes forever. Require a
  // wall-time bound for unattended delta runs even when --max-frames is set.
  if (!options->terminal_output && options->differential_output &&
      options->duration_ms == 0) return false;
  if (!options->vt_transcript.empty() && (options->terminal_output || options->duration_ms == 0)) return false;
  if (!options->input_script.empty() && !options->input_hex.empty()) {
    return false;
  }
  if (options->private_mode && !options->profile.empty()) return false;
  // Raw input can contain passwords. Only deterministic bundled fixtures may
  // opt into this existing diagnostic transport; never arbitrary websites.
  if (options->input_debug && !options->url.empty()) return false;
  return true;
}

std::string FixtureFileName(std::string_view fixture) {
  if (fixture == "index") return "index.html";
  if (fixture == "flat-ui") return "flat-ui.html";
  if (fixture == "colour-ramps") return "colour-ramps.html";
  if (fixture == "raster-imagery") return "raster-imagery.html";
  if (fixture == "motion-scroll") return "motion-scroll.html";
  if (fixture == "input-focus") return "input-focus.html";
  if (fixture == "creative-lab") return "creative-lab.html";
  if (fixture == "render-lab") return "render-lab.html";
  if (fixture == "photograph") return "photograph.html";
  if (fixture == "interaction") return "interaction.html";
  return {};
}

bool IsUrlSafeByte(unsigned char ch) {
  return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
         (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.' ||
         ch == '~' || ch == '/' || ch == ':';
}

std::string FileUrl(const std::filesystem::path& path) {
  const auto absolute = std::filesystem::absolute(path);
  const auto u8 = absolute.generic_u8string();
  std::ostringstream encoded;
  encoded << "file:///" << std::uppercase << std::hex;
  for (const char8_t byte : u8) {
    const auto ch = static_cast<unsigned char>(byte);
    if (IsUrlSafeByte(ch)) {
      encoded << static_cast<char>(ch);
    } else {
      encoded << '%' << std::setw(2) << std::setfill('0')
              << static_cast<unsigned>(ch) << std::setfill(' ');
    }
  }
  return encoded.str();
}

std::string ResolveUrl(const Options& options) {
  if (!options.url.empty()) {
    if (!asciiomium::browser::IsAllowedNavigation(options.url))
      throw std::invalid_argument("unsupported URL; use http://, https://, file:/// or about:blank");
    return options.url;
  }
  const std::string file = FixtureFileName(options.fixture);
  if (file.empty()) {
    throw std::runtime_error("unknown bundled fixture: " + options.fixture);
  }
  const auto path = asciiomium::BundledFixture(file);
  std::string url = FileUrl(path);
  if (options.freeze) {
    url += "?freeze=1";
  }
  return url;
}

std::string JsonEscape(std::string_view text) {
  std::ostringstream out;
  for (const unsigned char ch : text) {
    switch (ch) {
      case '\"': out << "\\\""; break;
      case '\\': out << "\\\\"; break;
      case '\n': out << "\\n"; break;
      case '\r': out << "\\r"; break;
      case '\t': out << "\\t"; break;
      default:
        if (ch < 0x20) {
          out << "\\u" << std::hex << std::setw(4) << std::setfill('0')
              << static_cast<unsigned>(ch) << std::dec << std::setfill(' ');
        } else {
          out << static_cast<char>(ch);
        }
    }
  }
  return out.str();
}

std::string JoinVersion(int a, int b, int c, int d) {
  std::ostringstream out;
  out << a << '.' << b << '.' << c << '.' << d;
  return out.str();
}

std::string CefRuntimeVersion() {
  std::ostringstream out;
  out << cef_version_info(0) << '.' << cef_version_info(1) << '.'
      << cef_version_info(2);
  return out.str();
}

std::string ChromiumRuntimeVersion() {
  return JoinVersion(cef_version_info(4), cef_version_info(5),
                     cef_version_info(6), cef_version_info(7));
}

void EnsureParentDirectory(const std::filesystem::path& path) {
  if (!path.empty() && path.has_parent_path()) {
    std::filesystem::create_directories(path.parent_path());
  }
}

void WriteBinaryFile(const std::filesystem::path& path, std::string_view bytes) {
  EnsureParentDirectory(path);
  std::ofstream output(path, std::ios::binary);
  if (!output) {
    throw std::runtime_error("unable to open output file: " + path.string());
  }
  output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  if (!output) {
    throw std::runtime_error("failed while writing output file: " + path.string());
  }
}

void WriteTerminalFrameSvg(const std::filesystem::path& path,
                           const asciiomium::render::TerminalFrame& frame,
                           asciiomium::render::GlyphMode mode,
                           const asciiomium::render::GlyphAtlas* atlas,
                           const asciiomium::render::AdaptiveGlyphAtlas* adaptive) {
  if (frame.columns() <= 0 || frame.rows() <= 0) {
    throw std::invalid_argument("cannot write SVG for empty terminal frame");
  }
  EnsureParentDirectory(path);
  std::ofstream out(path, std::ios::binary);
  if (!out) {
    throw std::runtime_error("unable to open terminal evidence SVG");
  }

  constexpr int kCellWidth = 4;
  constexpr int kCellHeight = 8;
  const int width = frame.columns() * kCellWidth;
  const int height = frame.rows() * kCellHeight;
  out << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" << width
      << "\" height=\"" << height << "\" viewBox=\"0 0 " << width << ' '
      << height << "\" shape-rendering=\"crispEdges\">\n";
  out << "<rect width=\"100%\" height=\"100%\" fill=\"black\"/>\n";

  auto rect = [&](int x, int y, int w, int h, const asciiomium::render::Rgb8& rgb) {
    out << "<rect x=\"" << x << "\" y=\"" << y
        << "\" width=\"" << w << "\" height=\"" << h << "\" fill=\"rgb("
        << static_cast<unsigned>(rgb.r) << ','
        << static_cast<unsigned>(rgb.g) << ','
        << static_cast<unsigned>(rgb.b) << ")\"/>\n";
  };

  for (int row = 0; row < frame.rows(); ++row) {
    for (int column = 0; column < frame.columns(); ++column) {
      const auto& cell = frame.at(column, row);
      const int x = column * kCellWidth;
      const int y = row * kCellHeight;
      using asciiomium::render::GlyphMode;
      const int mask = asciiomium::render::DecodeSpatialGlyph(cell.glyph, mode);
      const auto* coverage = asciiomium::render::IsAdaptiveGlyphMode(mode)
          ? (adaptive ? adaptive : &asciiomium::render::AdaptiveFallbackAtlas())->Find(cell.glyph)
          : mode == GlyphMode::Atlas && atlas ? atlas->Find(cell.glyph) : nullptr;
      if (coverage) {
        for (int sy=0;sy<asciiomium::render::kAtlasRows;++sy)
          for (int sx=0;sx<asciiomium::render::kAtlasColumns;++sx)
            rect(x+sx,y+sy,1,1,asciiomium::render::BlendCoverage(cell.foreground.rgb,
                cell.background.rgb,coverage->coverage[static_cast<std::size_t>(sy*4+sx)]));
      } else if (mode == GlyphMode::HalfBlock && cell.glyph == asciiomium::render::kUpperHalfBlock) {
        rect(x, y, 4, 4, cell.foreground.rgb);
        rect(x, y + 4, 4, 4, cell.background.rgb);
      } else if (mask >= 0) {
        const int subrows = mode == GlyphMode::Braille ? 4 : 2;
        const int h = kCellHeight / subrows;
        for (int sy = 0; sy < subrows; ++sy) {
          for (int sx = 0; sx < 2; ++sx) {
            const bool fg = (mask & (1 << (sy * 2 + sx))) != 0;
            rect(x + sx * 2, y + sy * h, 2, h,
                 fg ? cell.foreground.rgb : cell.background.rgb);
          }
        }
      } else {
        // Command overlay uses safe ASCII; do not invent half-block colours.
        rect(x, y, 4, 8, cell.background.rgb);
        const auto rgb = cell.foreground.rgb;
        out << "<text x=\"" << x << "\" y=\"" << y + 7
            << "\" font-size=\"7\" font-family=\"monospace\" fill=\"rgb("
            << unsigned(rgb.r) << ',' << unsigned(rgb.g) << ',' << unsigned(rgb.b)
            << ")\">&#" << static_cast<unsigned>(cell.glyph) << ";</text>\n";
      }
    }
  }
  out << "</svg>\n";
}


void WriteVtTranscriptFrame(std::ostream& out, std::uint64_t sequence,
    const asciiomium::render::TerminalFrame& frame,
    const asciiomium::render::TerminalFrame* previous, bool reconstructing,
    std::string_view payload, std::uint64_t source_generation,
    std::uint64_t geometry_generation, std::uint64_t settings_generation,
    const Options& options, const asciiomium::render::RenderConfig& config) {
  if (sequence >= 2000) throw std::runtime_error("VT transcript exceeded its explicit 2000-frame bound");
  const auto full = std::string(asciiomium::terminal::kResetSgr) +
      asciiomium::terminal::kClearScreen + asciiomium::terminal::SerializeFullFrame(frame).bytes;
  const auto reference = asciiomium::terminal::SerializeDifferentialFrame(frame,
      asciiomium::terminal::PlanDifferentialFrame(previous, frame, reconstructing));
  // Fingerprint the immutable masks used for this frame directly. Diagnostic
  // caches do not own rendering authority after a committed settings change.
  std::string mask_fingerprint;
  if (asciiomium::render::IsAdaptiveGlyphMode(options.glyph_mode) ||
      (options.glyph_mode == asciiomium::render::GlyphMode::Atlas && config.atlas)) {
    const auto fingerprint = asciiomium::render::IsAdaptiveGlyphMode(options.glyph_mode)
        ? (config.adaptive_atlas ? *config.adaptive_atlas : asciiomium::render::AdaptiveFallbackAtlas()).fingerprint()
        : config.atlas->fingerprint();
    std::ostringstream hash;
    hash << std::hex << std::setw(16) << std::setfill('0') << fingerprint;
    mask_fingerprint = hash.str();
  }
  out << "{\"sequence\":" << sequence << ",\"settings_generation\":" << settings_generation
      << ",\"glyph_encoder\":\"" << asciiomium::render::GlyphModeName(options.glyph_mode)
      << "\",\"adaptive_quality\":" << options.adaptive_quality
      << ",\"cell_aspect\":" << std::setprecision(17) << options.cell_aspect
      << ",\"atlas_fingerprint\":\"" << mask_fingerprint
      << "\",\"incremental\":" << (options.incremental_render ? "true" : "false")
      << ",\"columns\":" << frame.columns()
      << ",\"rows\":" << frame.rows() << ",\"physical_columns\":" << frame.columns()
      << ",\"physical_rows\":" << frame.rows() << ",\"source_generation\":" << source_generation
      << ",\"geometry_generation\":" << geometry_generation << ",\"force_full\":"
      << (reconstructing ? "true" : "false") << ",\"full_vt_hex\":\""
      << asciiomium::browser::Utf8Hex(full) << "\",\"selected_vt_hex\":\""
      << asciiomium::browser::Utf8Hex(payload) << "\",\"reference_delta_vt_hex\":\""
      << asciiomium::browser::Utf8Hex(reference.bytes) << "\",\"cells\":[";
  bool first = true;
  for (const auto& c : frame.cells()) {
    if (!first) out << ','; first = false;
    out << '[' << static_cast<std::uint32_t>(c.glyph)
        << ',' << unsigned(c.foreground.rgb.r) << ',' << unsigned(c.foreground.rgb.g) << ',' << unsigned(c.foreground.rgb.b)
        << ',' << unsigned(c.background.rgb.r) << ',' << unsigned(c.background.rgb.g) << ',' << unsigned(c.background.rgb.b)
        << ',' << (c.foreground.is_indexed() ? int(c.foreground.index) : -1)
        << ',' << (c.background.is_indexed() ? int(c.background.index) : -1) << ']';
  }
  out << "]}\n";
  if (!out) throw std::runtime_error("Failed to write complete VT transcript frame");
}

std::string TimingJson(const asciiomium::runtime::TimingSeries& timing) {
  if (timing.count() == 0) return "null";
  std::ostringstream out;
  out << std::fixed << std::setprecision(6)
      << "{\"average_ms\":" << timing.average_ms()
      << ",\"p50_ms\":" << timing.percentile_ms(0.50)
      << ",\"p95_ms\":" << timing.percentile_ms(0.95)
      << ",\"p99_ms\":" << timing.percentile_ms(0.99)
      << ",\"sample_count\":" << timing.count()
      << ",\"percentile_retained_samples\":" << timing.retained_count() << '}';
  return out.str();
}

void WriteCellEvidence(const std::filesystem::path& path,
    const asciiomium::render::TerminalFrame& frame, const Options& options,
    const asciiomium::render::RenderConfig& config, const LiveEvidence& evidence) {
  using namespace asciiomium::render;
  std::ostringstream out;
  out << "{\"schema\":\"asciiomium-cells-v1\",\"columns\":" << frame.columns()
      << ",\"rows\":" << frame.rows() << ",\"cell_width\":4,\"cell_height\":8"
      << ",\"glyph_encoder\":\"" << GlyphModeName(options.glyph_mode)
      << "\",\"mask_model\":\"" << evidence.atlas_model << "\",\"cells\":[";
  bool first = true;
  for (const auto& c : frame.cells()) {
    if (!first) out << ','; first = false;
    out << '[' << static_cast<std::uint32_t>(c.glyph)
        << ',' << unsigned(c.foreground.rgb.r) << ',' << unsigned(c.foreground.rgb.g) << ',' << unsigned(c.foreground.rgb.b)
        << ',' << unsigned(c.background.rgb.r) << ',' << unsigned(c.background.rgb.g) << ',' << unsigned(c.background.rgb.b)
        << ',' << (c.foreground.is_indexed() ? int(c.foreground.index) : -1)
        << ',' << (c.background.is_indexed() ? int(c.background.index) : -1) << ']';
  }
  out << "],\"masks\":["; first = true;
  const std::vector<GlyphMask>* masks = nullptr;
  if (IsAdaptiveGlyphMode(options.glyph_mode)) masks = &(config.adaptive_atlas ? *config.adaptive_atlas : AdaptiveFallbackAtlas()).masks();
  else if (options.glyph_mode == GlyphMode::Atlas && config.atlas) masks = &config.atlas->masks();
  if (masks) for (const auto& m : *masks) {
    if (!first) out << ','; first = false;
    out << '[' << static_cast<std::uint32_t>(m.glyph);
    for (auto v : m.coverage) out << ',' << unsigned(v);
    out << ']';
  }
  out << "]}\n";
  WriteBinaryFile(path, out.str());
}

std::string LegacyStageTiming(const asciiomium::runtime::TimingSeries& timing, bool enabled) {
  if (!enabled || timing.count() == 0) {
    return "{\"available\":false,\"average\":0,\"p95\":0,"
           "\"scope\":\"legacy numeric placeholders; no measurement; use telemetry.timing for nullable values\"}";
  }
  std::ostringstream out;
  out << std::fixed << std::setprecision(6)
      << "{\"available\":true,\"average\":" << timing.average_ms()
      << ",\"p95\":" << timing.percentile_ms(0.95) << '}';
  return out.str();
}

asciiomium::runtime::TelemetryReport MakeTelemetryReport(
    const Options& options, const LiveEvidence& evidence) {
  using namespace asciiomium::runtime;
  TelemetryReport report;
  const auto& build = evidence.build_info;
  report.identity = {build.asciiomium_version, build.source_revision, build.source_tree,
      build.source_identity_available, build.source_dirty, build.build_type,
      build.compiler, build.architecture, build.cef_compile_version,
      build.cef_runtime_version, build.chromium_runtime_version,
      build.cef_runtime_matches_headers, build.fixture_manifest_sha256};
  auto& config = report.config;
  if (options.url.empty()) config.fixture_id = options.fixture;
  config.glyph_encoder = asciiomium::render::GlyphModeName(options.glyph_mode);
  config.colors = asciiomium::render::ColorModeName(options.color_mode);
  config.quantizer = options.perceptual_quantizer ? "oklab-lut5" : "baseline";
  config.dither_strength = options.dither_strength;
  config.sampling = FilterName(options.filter);
  config.fit = asciiomium::geometry::FitModeName(options.fit_mode);
  config.emitter = options.differential_output ? "differential" : "full";
  if (options.compact_output) config.emitter = "compact";
  config.pacing = options.deadline_pacing ? "start-deadline-v1" : "completion-delay";
  config.adaptive_quality = options.adaptive_quality;
  config.settings_changes = evidence.settings_changes;
  config.cell_aspect = options.cell_aspect;
  config.source_width = options.width;
  config.source_height = options.height;
  config.columns = evidence.terminal_columns;
  config.rows = evidence.terminal_rows;
  config.frame_cap = options.fps;
  config.cef_frame_cap = options.cef_fps;
  config.requested_duration_ms = options.duration_ms;
  config.full_repaint_ms = options.full_repaint_ms;
  config.fixture_frozen = options.freeze;
  config.benchmark_mode = options.benchmark_duration_ms > 0;
  config.terminal_output = options.terminal_output;
  config.comparison_enabled = options.compare_emitter;
  config.timings_enabled = options.telemetry_enabled;
  auto& counters = report.counters;
  counters.source_view_paints_start = evidence.measurement_source_start.view_paint_count;
  counters.source_view_paints_end = evidence.measurement_source_end.view_paint_count;
  counters.source_popup_paints_start = evidence.measurement_source_start.popup_paint_count;
  counters.source_popup_paints_end = evidence.measurement_source_end.popup_paint_count;
  counters.source_generation_start = evidence.measurement_source_start.presentation_generation;
  counters.source_generation_end = evidence.measurement_source_end.presentation_generation;
  counters.last_rendered_generation = evidence.scheduler.last_rendered_source_generation;
  counters.distinct_generations_rendered = evidence.distinct_generations_rendered;
  counters.rendered_frames = evidence.scheduler.rendered_frames;
  counters.emitted_frames = evidence.scheduler.emitted_frames;
  counters.empty_payload_frames = evidence.empty_payload_frames;
  counters.coalesced_generations = evidence.scheduler.coalesced_source_generations;
  counters.full_reconstructions = evidence.full_reconstructions;
  counters.bytes_serialized = evidence.total_vt_bytes;
  counters.written_cells = evidence.written_cells;
  counters.emitted_runs = evidence.emitted_runs;
  if (options.differential_output || options.compare_emitter) {
    counters.changed_cells = evidence.changed_cells;
    counters.changed_runs = evidence.changed_runs;
    report.timings.planning = &evidence.differential_planning_timing;
  }
  if (options.compare_emitter) {
    counters.same_frame_full_bytes = evidence.reference_full_bytes;
    counters.same_frame_differential_bytes = evidence.reference_differential_bytes;
    report.timings.compared_full_serialization = &evidence.full_reference_timing;
    report.timings.compared_differential_serialization = &evidence.differential_serialization_timing;
  }
  report.timings.conversion = &evidence.conversion_timing;
  report.timings.acquisition = &evidence.acquisition_timing;
  report.timings.composition = &evidence.composition_timing;
  report.timings.renderer = &evidence.renderer_timing;
  report.timings.frame = &evidence.frame_timing;
  report.timings.frame_interval = &evidence.frame_interval_timing;
  report.timings.serialization = &evidence.serialization_timing;
  if (options.terminal_output) report.timings.terminal_write = &evidence.write_timing;
  report.process = evidence.process_measurement;
  report.wall_seconds = evidence.duration_seconds;
  report.completed_normally = evidence.runtime_result == 0 && evidence.closed_cleanly;
  report.exit_reason = evidence.exit_reason;
  return report;
}

void WriteReport(const std::filesystem::path& path,
                 const Options& options,
                 const LiveEvidence& evidence) {
  if (path.empty()) return;
  EnsureParentDirectory(path);
  std::ofstream out(path, std::ios::binary);
  if (!out) {
    throw std::runtime_error("unable to open live report output");
  }

  const double duration = std::max(0.000001, evidence.duration_seconds);
  const double emitted_fps =
      static_cast<double>(evidence.scheduler.emitted_frames) / duration;
  const double source_fps =
      static_cast<double>(evidence.source_state.view_paint_count) / duration;
  const bool have_diff_metrics = options.differential_output || options.compare_emitter;
  const double rendered = static_cast<double>(std::max<std::uint64_t>(1, evidence.scheduler.rendered_frames));
  const double emitted = static_cast<double>(std::max<std::uint64_t>(1, evidence.scheduler.emitted_frames));
  const auto diff_count = [&](std::uint64_t value) {
    return have_diff_metrics ? std::to_string(value) : std::string("null");
  };

  out << std::fixed << std::setprecision(6)
      << "{\n"
      << "  \"schema\":\"asciiomium-live-v1\",\n"
      << "  \"fixture_resolution\":\"" << (options.url.empty() ? "executable-relative" : "explicit-url") << "\",\n"
      << "  \"telemetry\":" << asciiomium::runtime::SerializeTelemetry(MakeTelemetryReport(options, evidence)) << ",\n"
      << "  \"loop_diagnostics\":{\"enabled\":" << (options.telemetry_enabled ? "true" : "false")
      << ",\"scope\":\"main render loop wall time; includes page loading and OS scheduling during pump; excludes CefInitialize and shutdown\""
      << ",\"cef_message_pump\":" << (options.telemetry_enabled ? TimingJson(evidence.cef_pump_timing) : "null")
      << ",\"cef_message_pump_max_ms\":" << (options.telemetry_enabled && evidence.cef_pump_timing.count()
          ? std::to_string(evidence.cef_pump_max_ms) : "null")
      << ",\"first_completed_frame_ms\":" << (options.telemetry_enabled && evidence.first_completed_frame_ms
          ? std::to_string(*evidence.first_completed_frame_ms) : "null")
      << ",\"frame_start_interval_max_ms\":" << (options.telemetry_enabled && evidence.frame_interval_timing.count()
          ? std::to_string(evidence.frame_interval_max_ms) : "null")
      << ",\"mean_and_max_scope\":\"all accepted samples\""
      << ",\"percentile_scope\":\"most recent 2048 samples; ceil(p*(N-1))\"},\n"
      << "  \"cef_compile\":\"" << JsonEscape(CEF_VERSION) << "\",\n"
      << "  \"cef_runtime\":\"" << CefRuntimeVersion() << "\",\n"
      << "  \"chromium_runtime\":\"" << ChromiumRuntimeVersion() << "\",\n"
      << "  \"callbacks\":";
  asciiomium::browser::WriteCallbackStatusJson(out, evidence.callback_status);
  out << ",\n  \"url\":\"" << JsonEscape(asciiomium::browser::DiagnosticOrigin(evidence.url)) << "\",\n"
      << "  \"browser\":{\"profile_mode\":\"" << (evidence.private_mode ? "private" : "persistent")
      << "\",\"profile_cleanup\":" << (evidence.profile_cleanup ? "true" : "false")
      << ",\"profile_cleanup_deferred\":" << (evidence.profile_cleanup_deferred ? "true" : "false")
      << ",\"profile_cleanup_attempts\":" << evidence.profile_cleanup_attempts
      << ",\"profile_cleanup_error\":" << evidence.profile_cleanup_error
      << ",\"current_origin\":\"" << JsonEscape(asciiomium::browser::DiagnosticOrigin(
           evidence.browser_status.url, !evidence.browser_status.url_truncated))
      << "\",\"loading\":" << (evidence.browser_status.loading ? "true" : "false")
      << ",\"can_go_back\":" << (evidence.browser_status.can_go_back ? "true" : "false")
      << ",\"can_go_forward\":" << (evidence.browser_status.can_go_forward ? "true" : "false")
      << ",\"url_truncated\":" << (evidence.browser_status.url_truncated ? "true" : "false")
      << ",\"title_truncated\":" << (evidence.browser_status.title_truncated ? "true" : "false")
      << ",\"denied_popups\":" << evidence.browser_status.denied_popups
      << ",\"denied_permissions\":" << evidence.browser_status.denied_permissions
      << ",\"denied_media\":" << evidence.browser_status.denied_media
      << ",\"denied_downloads\":" << evidence.browser_status.denied_downloads
      << ",\"completed_downloads\":" << evidence.browser_status.completed_downloads
      << ",\"denied_protocols\":" << evidence.browser_status.denied_protocols
      << ",\"denied_certificates\":" << evidence.browser_status.denied_certificates
      << ",\"denied_dialogs\":" << evidence.browser_status.denied_dialogs
      << ",\"find_active\":" << (evidence.browser_status.find_active ? "true" : "false")
      << ",\"find_final\":" << (evidence.browser_status.find_final ? "true" : "false")
      << ",\"find_count\":" << (evidence.browser_status.find_count < 0 ? "null" : std::to_string(evidence.browser_status.find_count))
      << ",\"find_ordinal\":" << (evidence.browser_status.find_ordinal < 0 ? "null" : std::to_string(evidence.browser_status.find_ordinal))
      << ",\"find_requests\":" << evidence.browser_status.find_requests
      << ",\"find_notifications\":" << evidence.browser_status.find_notifications
      << ",\"zoom_requests\":" << evidence.browser_status.zoom_requests
      << ",\"zoom_level\":" << (evidence.browser_status.zoom_observed ? std::to_string(evidence.browser_status.zoom_level) : "null")
      << ",\"editing_requests\":" << evidence.browser_status.editing_requests << "},\n"
      << "  \"exit_reason\":\"" << JsonEscape(evidence.exit_reason) << "\",\n"
      << "  \"sandbox\":\"disabled-temporary-direct-executable-bootstrap\",\n"
      << "  \"load\":{\"complete\":"
      << (evidence.load_complete ? "true" : "false")
      << ",\"http_status\":" << evidence.http_status
      << ",\"error_code\":" << evidence.load_error
      << ",\"error_text\":\"" << (evidence.load_error ? "navigation-error" : "")
      << "\",\"failed_url\":\"" << JsonEscape(asciiomium::browser::DiagnosticOrigin(evidence.failed_url))
      << "\"},\n"
      << "  \"source\":{\"viewport_width\":" << options.width
      << ",\"viewport_height\":" << options.height
      << ",\"cef_fps_cap\":" << options.cef_fps
      << ",\"presentation_generation\":"
      << evidence.source_state.presentation_generation
      << ",\"view_generation\":" << evidence.source_state.view_generation
      << ",\"view_paint_count\":" << evidence.source_state.view_paint_count
      << ",\"popup_generation\":" << evidence.source_state.popup_generation
      << ",\"popup_paint_count\":" << evidence.source_state.popup_paint_count
      << ",\"popup_visible\":"
      << (evidence.source_state.popup_visible ? "true" : "false")
      << ",\"observed_view_paints_per_second\":" << source_fps << "},\n"
      << "  \"renderer\":{\"glyph_encoder\":\""
      << asciiomium::render::GlyphModeName(options.glyph_mode) << "\""
      << ",\"color_mode\":\""
      << asciiomium::render::ColorModeName(options.color_mode)
      << "\",\"sampling_filter\":\"" << FilterName(options.filter)
      << "\",\"max_fps\":" << options.fps
      << ",\"terminal_columns\":" << evidence.terminal_columns
      << ",\"terminal_rows\":" << evidence.terminal_rows
      << ",\"fit_mode\":\""
      << asciiomium::geometry::FitModeName(options.fit_mode)
      << "\",\"cell_aspect\":" << options.cell_aspect
      << ",\"render_profile\":\"" << options.render_profile << "\""
      << ",\"pacing\":\"" << (options.deadline_pacing ? "start-deadline-v1" : "completion-delay") << "\""
      << ",\"adaptive_quality\":" << options.adaptive_quality
      << ",\"settings_changes\":" << evidence.settings_changes
      << ",\"settings_rejections\":" << evidence.settings_rejections
      << ",\"quantizer\":\"" << (options.perceptual_quantizer ? "oklab-lut5" : "baseline") << "\""
      << ",\"dither_strength\":" << options.dither_strength
      << ",\"atlas_font\":" << (evidence.atlas_pixel_width ? "\"" + JsonEscape(options.atlas_font) + "\"" : "null")
      << ",\"atlas_model\":\"" << evidence.atlas_model << "\""
      << ",\"atlas_requested_glyphs\":" << evidence.atlas_requested
      << ",\"atlas_missing_glyphs\":" << evidence.atlas_missing
      << ",\"atlas_rejected_width_glyphs\":" << evidence.atlas_rejected_width
      << ",\"atlas_glyph_count\":" << evidence.atlas_glyph_count
      << ",\"atlas_pixel_width\":" << evidence.atlas_pixel_width
      << ",\"atlas_pixel_height\":" << evidence.atlas_pixel_height
      << ",\"atlas_fingerprint\":\"" << evidence.atlas_fingerprint << "\""
      << ",\"incremental\":" << (options.incremental_render ? "true" : "false")
      << ",\"incremental_verify\":" << (options.verify_incremental ? "true" : "false")
      << ",\"incremental_reference_kind\":\"" << (asciiomium::render::IsAdaptiveGlyphMode(options.glyph_mode)
          ? "unpruned-adaptive-fit-v1" : "legacy-full-render") << "\""
      << ",\"incremental_sampled_cells\":" << evidence.incremental_sampled_cells
      << ",\"incremental_reused_cells\":" << evidence.incremental_reused_cells
      << ",\"incremental_full_frames\":" << evidence.incremental_full_frames
      << ",\"incremental_verified_frames\":" << evidence.incremental_verified_frames
      << ",\"incremental_inspected_tiles\":" << evidence.incremental_inspected_tiles
      << ",\"incremental_changed_tiles\":" << evidence.incremental_changed_tiles
      << ",\"incremental_identical_source_frames\":" << evidence.incremental_identical_source_frames
      << ",\"incremental_renderer_timing_ms\":" << TimingJson(evidence.incremental_renderer_timing)
      << ",\"incremental_reference_timing_ms\":" << TimingJson(evidence.incremental_reference_timing) << "},\n"
      << "  \"geometry\":{\"generation\":" << evidence.geometry_generation
      << ",\"sample_columns\":" << evidence.sample_columns
      << ",\"sample_rows\":" << evidence.sample_rows
      << ",\"content_sample_rect\":["
      << evidence.content_sample_rect.x << ',' << evidence.content_sample_rect.y
      << ',' << evidence.content_sample_rect.width << ','
      << evidence.content_sample_rect.height << "]"
      << ",\"content_terminal_rect\":["
      << evidence.content_terminal_rect.x << ','
      << evidence.content_terminal_rect.y << ','
      << evidence.content_terminal_rect.width << ','
      << evidence.content_terminal_rect.height << "]"
      << ",\"cef_resize_requests\":" << evidence.cef_resize_requests
      << "},\n"
      << "  \"scheduler\":{\"latest_source_generation\":"
      << evidence.scheduler.latest_source_generation
      << ",\"last_rendered_source_generation\":"
      << evidence.scheduler.last_rendered_source_generation
      << ",\"rendered_frames\":" << evidence.scheduler.rendered_frames
      << ",\"emitted_frames\":" << evidence.scheduler.emitted_frames
      << ",\"coalesced_generations\":"
      << evidence.scheduler.coalesced_source_generations
      << ",\"forced_refreshes\":" << evidence.scheduler.forced_refreshes
      << ",\"observed_emitted_fps\":" << emitted_fps << "},\n"
      << "  \"timing_ms\":{\"conversion\":"
      << LegacyStageTiming(evidence.conversion_timing, options.telemetry_enabled)
      << ",\"serialization\":"
      << LegacyStageTiming(evidence.serialization_timing, options.telemetry_enabled)
      << ",\"terminal_write\":"
      << LegacyStageTiming(evidence.write_timing, options.telemetry_enabled && options.terminal_output)
      << "},\n"
      << "  \"emission\":{\"schema\":\"asciiomium-emission-v1\",\"mode\":\""
      << (options.differential_output ? "differential" : "full")
      << "\",\"bytes_serialized\":" << evidence.total_vt_bytes
      << ",\"bytes_written_to_terminal\":"
      << (options.terminal_output && evidence.runtime_result == 0 && evidence.closed_cleanly
              ? std::to_string(evidence.total_vt_bytes) : std::string("null"))
      << ",\"bytes_per_rendered_frame\":" << evidence.total_vt_bytes / rendered
      << ",\"bytes_per_nonempty_payload\":" << evidence.total_vt_bytes / emitted
      << ",\"bytes_per_second\":" << evidence.total_vt_bytes / duration
      << ",\"empty_payload_frames\":" << evidence.empty_payload_frames
      << ",\"full_reconstructions\":" << evidence.full_reconstructions
      << ",\"full_repaint_interval_ms\":" << options.full_repaint_ms
      << ",\"changed_cells\":" << diff_count(evidence.changed_cells)
      << ",\"changed_runs\":" << diff_count(evidence.changed_runs)
      << ",\"written_cells\":" << evidence.written_cells
      << ",\"emitted_runs\":" << evidence.emitted_runs
      << ",\"differential_planning\":"
      << (have_diff_metrics && options.telemetry_enabled ? TimingJson(evidence.differential_planning_timing) : "null")
      << ",\"differential_serialization\":"
      << (have_diff_metrics && options.telemetry_enabled ? TimingJson(evidence.differential_serialization_timing) : "null")
      << ",\"comparison_enabled\":" << (options.compare_emitter ? "true" : "false")
      << ",\"same_frame_full_bytes\":"
      << (options.compare_emitter ? std::to_string(evidence.reference_full_bytes) : "null")
      << ",\"same_frame_differential_bytes\":"
      << (options.compare_emitter ? std::to_string(evidence.reference_differential_bytes) : "null")
      << ",\"same_frame_full_reference_timing\":"
      << (options.compare_emitter && options.telemetry_enabled ? TimingJson(evidence.full_reference_timing) : "null")
      << ",\"timing_scope\":\"cumulative average; p50/p95 last 2048 samples; compare-emitter adds reference work\"},\n"
      << "  \"input\":{\"decoded_events\":" << evidence.input_decoded_events
      << ",\"unsupported_events\":" << evidence.input_unsupported_events
      << ",\"cef_events\":" << evidence.input_cef_events
      << ",\"pointer_decoded_events\":" << evidence.pointer_decoded_events
      << ",\"pointer_cef_events\":" << evidence.pointer_cef_events
      << ",\"pointer_rejected_events\":" << evidence.pointer_rejected_events
      << ",\"script_sent\":"
      << (evidence.input_script_sent ? "true" : "false")
      << ",\"hex_sent\":"
      << (evidence.input_hex_sent ? "true" : "false")
      << ",\"fixture_ready_observed\":"
      << (evidence.input_fixture_ready_observed ? "true" : "false")
      << ",\"fixture_complete_observed\":"
      << (evidence.input_fixture_complete_observed ? "true" : "false")
      << ",\"focus_observed\":"
      << (evidence.input_focus_observed ? "true" : "false")
      << ",\"event_observed\":"
      << (evidence.input_event_observed ? "true" : "false")
      << ",\"value_observed\":"
      << (evidence.input_value_observed ? "true" : "false")
      << ",\"dom_observed\":"
      << (evidence.input_dom_observed ? "true" : "false")
      << ",\"pointer_dom_observed\":"
      << (evidence.pointer_dom_observed ? "true" : "false")
      << ",\"pointer_scroll_observed\":"
      << (evidence.pointer_scroll_observed ? "true" : "false")
      << ",\"wheel_delta_per_notch\":" << options.wheel_delta
      << ",\"fixture_sequence\":" << evidence.input_fixture_sequence
      << ",\"fixture_events\":\"" << evidence.input_fixture_events << "\""
      << ",\"paint_observed\":"
      << (evidence.input_paint_observed ? "true" : "false")
      << ",\"generation_before\":" << evidence.input_generation_before
      << ",\"generation_after\":" << evidence.input_generation_after
      << "},\n"
      << "  \"runtime\":{\"duration_seconds\":" << evidence.duration_seconds
      << ",\"loop_iterations\":" << evidence.loop_iterations
      << ",\"idle_iterations\":" << evidence.idle_iterations
      << ",\"popup_composited_frames\":" << evidence.popup_composited_frames
      << ",\"composition_copies_avoided\":" << evidence.composition_copies_avoided
      << ",\"geometry_invalidations\":" << evidence.geometry_invalidations
      << ",\"final_frame_matches_configuration\":" << (evidence.final_frame_matches_configuration ? "true" : "false")
      << ",\"vt_transcript_frames\":" << evidence.vt_transcript_frames
      << ",\"diagnostic_transcript_overhead\":" << (!options.vt_transcript.empty() ? "true" : "false")
      << ",\"last_vt_bytes\":" << evidence.last_vt_bytes
      << ",\"terminal_output\":"
      << (options.terminal_output ? "true" : "false")
      << ",\"terminal_restored\":"
      << (evidence.terminal_restored ? "true" : "false")
      << ",\"terminal_restore\":{\"acquisition_attempted\":"
      << (evidence.terminal_acquisition_attempted ? "true" : "false")
      << ",\"acquired\":" << (evidence.terminal_acquired ? "true" : "false")
      << ",\"completed\":"
      << (evidence.terminal_restoration.completed ? "true" : "false")
      << ",\"failed_steps\":" << evidence.terminal_restoration.failed_steps
      << ",\"first_error\":" << evidence.terminal_restoration.first_error << "}"
      << ",\"closed_cleanly\":"
      << (evidence.closed_cleanly ? "true" : "false") << "}\n"
      << "}\n";
  out.flush();
  if (!out) throw std::runtime_error("unable to finish live report output");
}

double Milliseconds(Clock::time_point start, Clock::time_point end) {
  return std::chrono::duration<double, std::milli>(end - start).count();
}

void ForwardInput(
    const std::vector<asciiomium::input::DecodedInputEvent>& decoded_events,
    CefRefPtr<asciiomium::browser::OsrClient> client,
    const std::function<asciiomium::geometry::ViewportSnapshot()>& current_viewport,
    const Options& options,
    LiveEvidence* evidence,
    asciiomium::browser::BrowserCommands* commands,
    asciiomium::browser::CefPointerController* pointer_controller,
    bool* command_changed,
    bool overlay_visible,
    bool* quit_requested,
    const std::function<void(const asciiomium::browser::BrowserCommand&)>& host_command) {
  const bool input_debug = options.input_debug && options.url.empty() &&
                           client->Status().url == ResolveUrl(options);
  for (const auto& decoded : decoded_events) {
    ++evidence->input_decoded_events;

    if (decoded.is_pointer()) {
      const auto admission = asciiomium::browser::ResolvePointerAdmission(
          decoded.pointer, current_viewport, commands->active(), overlay_visible);
      const auto& viewport_snapshot = admission.viewport;
      if (admission.blocked_by_host) {
        // Never release an admitted drag onto browser content hidden by chrome.
        for (const auto& cancellation : pointer_controller->CancelCapture()) {
          if (client->SendPointerEvent(cancellation)) { ++evidence->pointer_cef_events; ++evidence->input_cef_events; }
        }
        continue;
      }
      ++evidence->pointer_decoded_events;
      if (input_debug) {
        std::cerr << "[input] raw="
                  << asciiomium::input::EscapeBytes(decoded.raw_bytes)
                  << " decoded="
                  << asciiomium::input::DescribePointerEvent(decoded.pointer);
        if (!decoded.diagnostic.empty()) {
          std::cerr << " note=" << decoded.diagnostic;
        }
        std::cerr << '\n';
      }

      for (const auto& recovered : pointer_controller->CancelCaptureIfReleased(decoded.pointer, viewport_snapshot)) {
        if (client->SendPointerEvent(recovered)) { ++evidence->pointer_cef_events; ++evidence->input_cef_events; }
      }
      const auto dispatch =
          pointer_controller->Translate(decoded.pointer, viewport_snapshot, options.wheel_delta,
              static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count()));
      if (!dispatch.has_value()) {
        ++evidence->pointer_rejected_events;
        if (input_debug) {
          std::cerr << "[input] pointer rejected geometry="
                    << viewport_snapshot.generation
                    << " (outside browser content or invalid mapping)\n";
        }
        continue;
      }

      if (input_debug) {
        std::cerr << "[input] geometry=" << viewport_snapshot.generation
                  << " cef="
                  << asciiomium::browser::DescribeCefPointerDispatch(
                         *dispatch)
                  << '\n';
      }
      if (client->SendPointerEvent(*dispatch)) {
        ++evidence->pointer_cef_events;
        ++evidence->input_cef_events;
      }
      continue;
    }

    asciiomium::browser::BrowserCommand command;
    const bool was_command_active = commands->active();
    if (commands->Handle(decoded.event, &command)) {
      if (!was_command_active && commands->active()) {
        for (const auto& release : pointer_controller->CancelCapture()) {
          if (client->SendPointerEvent(release)) { ++evidence->pointer_cef_events; ++evidence->input_cef_events; }
        }
      }
      *command_changed = true;
      if (command.action == asciiomium::browser::BrowserAction::Quit) {
        *quit_requested = true;
      } else if (!command.error.empty()) {
        client->Notice(command.error);
      } else if (command.action == asciiomium::browser::BrowserAction::RenderSettings ||
                 command.action == asciiomium::browser::BrowserAction::Diagnostics) {
        host_command(command);
      } else if (command.action != asciiomium::browser::BrowserAction::None &&
                 command.action != asciiomium::browser::BrowserAction::Status &&
                 command.action != asciiomium::browser::BrowserAction::Repaint) {
        if (!client->Navigate(command)) client->Notice("Navigation is unavailable while the browser is closing.");
      }
      continue;
    }

    if (input_debug) {
      std::cerr << "[input] raw="
                << asciiomium::input::EscapeBytes(decoded.raw_bytes)
                << " decoded="
                << asciiomium::input::DescribeKeyboardEvent(decoded.event);
      if (!decoded.diagnostic.empty()) {
        std::cerr << " note=" << decoded.diagnostic;
      }
      std::cerr << '\n';
    }

    if (decoded.event.kind ==
        asciiomium::input::KeyboardEventKind::Unsupported) {
      ++evidence->input_unsupported_events;
      continue;
    }

    const auto cef_events =
        asciiomium::browser::TranslateKeyboardEvent(decoded.event);
    if (input_debug) {
      if (cef_events.empty()) {
        std::cerr << "[input] cef=<none> mapping-unavailable\n";
      } else {
        for (const auto& event : cef_events) {
          std::cerr << "[input] cef="
                    << asciiomium::browser::DescribeCefKeyEvent(event) << '\n';
        }
      }
    }
    evidence->input_cef_events += client->SendKeyEvents(cef_events);
  }
}

asciiomium::geometry::ViewportTransform MakeViewportTransform(
    const Options& options, int columns, int rows) {
  asciiomium::geometry::ViewportConfig config;
  config.terminal_columns = columns;
  config.terminal_rows = rows;
  config.browser_width = options.width;
  config.browser_height = options.height;
  config.cell_aspect = options.cell_aspect;
  config.fit_mode = options.fit_mode;
  return asciiomium::geometry::ViewportTransform::Create(config);
}

void RecordGeometry(const asciiomium::geometry::ViewportSnapshot& snapshot,
                    LiveEvidence* evidence) {
  if (!snapshot.valid()) {
    return;
  }
  evidence->geometry_generation = snapshot.generation;
  evidence->terminal_columns = snapshot.transform->terminal_columns();
  evidence->terminal_rows = snapshot.transform->terminal_rows();
  evidence->sample_columns = snapshot.transform->sample_columns();
  evidence->sample_rows = snapshot.transform->sample_rows();
  evidence->content_sample_rect = snapshot.transform->content_sample_rect();
  evidence->content_terminal_rect = snapshot.transform->content_terminal_rect();
}

void LogGeometry(const asciiomium::geometry::ViewportSnapshot& snapshot,
                 bool cef_resize_requested) {
  if (!snapshot.valid()) {
    return;
  }
  const auto& transform = *snapshot.transform;
  const auto& content = transform.content_sample_rect();
  std::cerr << "geometry generation=" << snapshot.generation
            << " terminal=" << transform.terminal_columns() << 'x'
            << transform.terminal_rows()
            << " browser=" << transform.browser_width() << 'x'
            << transform.browser_height()
            << " samples=" << transform.sample_columns() << 'x'
            << transform.sample_rows()
            << " fit=" << asciiomium::geometry::FitModeName(transform.fit_mode())
            << " cell_aspect=" << transform.cell_aspect()
            << " content_sample=[" << content.x << ',' << content.y << ','
            << content.width << ',' << content.height << ']'
            << " cef_resize=" << (cef_resize_requested ? "true" : "false")
            << '\n';
}

struct RenderResources {
  asciiomium::render::ModeQuantizer quantizer;
  std::optional<asciiomium::render::OklabQuantizer> perceptual;
  std::optional<asciiomium::WindowsGlyphAtlas> atlas;
  std::optional<asciiomium::WindowsAdaptiveGlyphAtlas> adaptive;
  bool adaptive_selected = false;
  explicit RenderResources(const asciiomium::app::RenderSettings& settings) : quantizer(settings.color_mode) {
    if (settings.perceptual_quantizer) perceptual.emplace(settings.color_mode);
    if (settings.glyph_mode == asciiomium::render::GlyphMode::Atlas)
      atlas.emplace(asciiomium::CaptureWindowsGlyphAtlas(settings.atlas_font));
    adaptive_selected = asciiomium::render::IsAdaptiveGlyphMode(settings.glyph_mode);
    if (adaptive_selected && settings.atlas_font_explicit)
      adaptive.emplace(asciiomium::CaptureWindowsAdaptiveGlyphAtlas(settings.atlas_font));
  }
  asciiomium::render::RenderConfig Config(const asciiomium::app::RenderSettings& settings) const {
    asciiomium::render::RenderConfig config;
    config.filter = settings.filter; config.fit_mode = settings.fit_mode; config.cell_aspect = settings.cell_aspect;
    config.quantizer = perceptual ? static_cast<const asciiomium::render::ColorQuantizer*>(&*perceptual) : &quantizer;
    config.atlas = atlas ? &atlas->atlas : nullptr;
    config.adaptive_atlas = adaptive ? &adaptive->atlas : nullptr;
    config.adaptive_quality = static_cast<unsigned>(settings.adaptive_quality);
    config.dither_strength = static_cast<unsigned>(settings.dither_strength);
    return config;
  }
  void Record(LiveEvidence* e) const {
    e->atlas_glyph_count = 0; e->atlas_pixel_width = e->atlas_pixel_height = 0; e->atlas_fingerprint.clear();
    e->atlas_model = "none"; e->atlas_requested = e->atlas_missing = e->atlas_rejected_width = 0;
    if (adaptive_selected) {
      const auto& masks = adaptive ? adaptive->atlas : asciiomium::render::AdaptiveFallbackAtlas();
      e->atlas_glyph_count = masks.masks().size();
      e->atlas_model = adaptive ? "gdi-grayscale-selected-font-not-terminal-verified" : "font-unknown-ideal-structural-blocks";
      if (adaptive) {
        e->atlas_pixel_width = adaptive->pixel_width; e->atlas_pixel_height = adaptive->pixel_height;
        e->atlas_requested = adaptive->requested_glyphs; e->atlas_missing = adaptive->missing_glyphs; e->atlas_rejected_width = adaptive->rejected_width_glyphs;
      }
      std::ostringstream hash; hash << std::hex << std::setw(16) << std::setfill('0') << masks.fingerprint(); e->atlas_fingerprint = hash.str(); return;
    }
    if (!atlas) return;
    e->atlas_model = "gdi-grayscale-ascii-not-terminal-verified";
    e->atlas_glyph_count = atlas->atlas.masks().size(); e->atlas_pixel_width = atlas->pixel_width; e->atlas_pixel_height = atlas->pixel_height;
    std::ostringstream hash; hash << std::hex << std::setw(16) << std::setfill('0') << atlas->atlas.fingerprint(); e->atlas_fingerprint = hash.str();
  }
};

int BrowserProcessMain(Options options, const CefMainArgs& main_args,
                       CefRefPtr<CefApp> app) {
  // Resolve/validate all filesystem and URL options before CEF owns resources.
  const auto initial_url = ResolveUrl(options);
  auto resources = std::make_unique<RenderResources>(options);
  asciiomium::browser::ProfileSession profile(options.profile, options.private_mode,
                                               asciiomium::DevelopmentSourceDirectory());
  asciiomium::browser::BrowserRuntimeOptions runtime;
  if (!options.downloads.empty()) {
    runtime.downloads = std::filesystem::weakly_canonical(std::filesystem::absolute(options.downloads));
    std::filesystem::create_directories(runtime.downloads);
  }
  runtime.fixture_observations = options.url.empty() && options.fixture == "input-focus";
  runtime.fixture_url = initial_url;
  CefSettings settings;
  settings.windowless_rendering_enabled = true;
  settings.multi_threaded_message_loop = false;
  settings.external_message_pump = false;
  settings.no_sandbox = true;
  asciiomium::browser::ConfigureProfile(profile, settings);

  asciiomium::browser::CefRuntimeSession cef_session(profile);
  if (!cef_session.Initialize(main_args, settings, app)) {
    std::cerr << "CefInitialize failed with exit code " << CefGetExitCode() << '\n';
    return 3;
  }

  int result = 0;
  LiveEvidence evidence;
  evidence.build_info = asciiomium::GetBuildInfo();
  evidence.url = initial_url;
  evidence.private_mode = profile.private_mode();
  resources->Record(&evidence);

  auto frame_store = std::make_shared<asciiomium::browser::SourceFrameStore>();
  CefRefPtr<asciiomium::browser::OsrClient> client(
      new asciiomium::browser::OsrClient(frame_store, options.width,
                                         options.height, runtime));
  std::unique_ptr<asciiomium::terminal::TerminalSession> terminal_session;
  asciiomium::render::TerminalFrame last_terminal_frame;
  bool have_terminal_frame = false;
  std::ofstream vt_transcript;
  bool force_full_repaint = true;
  bool terminal_geometry_usable = true;
  asciiomium::input::VtInputParser input_parser;
  bool quit_requested = false;
  asciiomium::browser::BrowserCommands commands;
  asciiomium::browser::CefPointerController pointer_controller(GetDoubleClickTime());
  bool command_changed = false;
  bool show_status = false;
  std::uint64_t status_revision = 0;
  auto status_until = Clock::now();
  std::string deferred_error;
  bool fixture_ready_ack_requested = false;
  bool input_script_focus_requested = false;
  bool input_script_injected = false;
  // CI-only synthetic bytes are decoded eagerly and delivered one logical
  // event per message-pump interval. This avoids sending an entire mouse
  // gesture or keyboard text burst before Chromium processes focus updates.
  std::vector<asciiomium::input::DecodedInputEvent> synthetic_event_queue;
  std::size_t next_synthetic_event = 0;
  auto next_synthetic_event_at = Clock::now();
  std::string raw_injected_input;
  if (!options.input_hex.empty()) {
    if (!ParseHexBytes(options.input_hex, &raw_injected_input)) {
      throw std::invalid_argument("invalid --input-hex payload");
    }
  }
  bool fixture_complete_requested = false;
  std::uint64_t input_fixture_sequence_before = 0;
  asciiomium::browser::FixtureObservation fixture_observation;
  asciiomium::browser::FixtureObservation input_fixture_before;
  const std::string expected_input_hex =
      asciiomium::browser::Utf8Hex(options.input_script);
  auto next_fixture_probe_at = Clock::now();
  auto last_input_byte_at = Clock::now();

  CefWindowInfo window_info;
  window_info.SetAsWindowless(nullptr);

  CefBrowserSettings browser_settings;
  browser_settings.windowless_frame_rate = options.cef_fps;
  browser_settings.background_color = CefColorSetARGB(255, 16, 20, 26);

  if (!CefBrowserHost::CreateBrowser(window_info, client, evidence.url,
                                     browser_settings, nullptr, nullptr)) {
    std::cerr << "CefBrowserHost::CreateBrowser failed\n";
    client = nullptr;
    cef_session.Shutdown();
    return 4;
  }
  cef_session.BrowserCreationStarted(client);

  asciiomium::runtime::FrameScheduler scheduler(options.fps, options.deadline_pacing
      ? asciiomium::runtime::PacingPolicy::StartDeadline : asciiomium::runtime::PacingPolicy::CompletionDelay);
  auto render_config = resources->Config(options);
  asciiomium::render::IncrementalGlyphRenderer incremental;

  asciiomium::geometry::ViewportState viewport_state;
  int target_columns = options.columns;
  int target_rows = options.rows;
  std::optional<Clock::time_point> measurement_started;
  asciiomium::runtime::ProcessSnapshot process_start;

  try {
    if (!options.vt_transcript.empty()) {
      vt_transcript.open(options.vt_transcript, std::ios::binary);
      if (!vt_transcript) throw std::runtime_error("Unable to open VT transcript");
      vt_transcript << "{\"schema\":\"asciiomium-live-vt-v2\",\"source\":\"immutable-live-cef-cells\",\"diagnostic_overhead\":true}\n";
    }
    if (options.terminal_output) {
      asciiomium::terminal::TerminalSessionOptions terminal_options;
      terminal_options.use_alternate_screen = true;
      terminal_options.hide_cursor = true;
      terminal_options.enable_vt_input = true;
      terminal_options.raw_keyboard_input = true;
      terminal_options.mouse_tracking =
          asciiomium::terminal::MouseTrackingMode::AnyEvent;
      evidence.terminal_acquisition_attempted = true;
      try {
        terminal_session =
            std::make_unique<asciiomium::terminal::TerminalSession>(terminal_options);
      } catch (const asciiomium::terminal::TerminalSessionAcquisitionError& error) {
        evidence.terminal_restoration = error.restoration();
        throw;
      }
      evidence.terminal_acquired = true;
      target_columns = terminal_session->geometry().columns;
      target_rows = terminal_session->geometry().rows;
    }

    auto initial_geometry =
        viewport_state.Publish(MakeViewportTransform(
            options, target_columns, target_rows));
    auto viewport_snapshot = initial_geometry.snapshot;
    RecordGeometry(viewport_snapshot, &evidence);
    if (options.geometry_debug) {
      // CEF was created with these dimensions already, so initial publication
      // is not itself a WasResized request.
      LogGeometry(viewport_snapshot, false);
    }

    evidence.measurement_source_start = frame_store->SnapshotState();
    if (options.telemetry_enabled) process_start = asciiomium::runtime::ReadProcessSnapshot();
    const auto started = Clock::now();
    measurement_started = started;
    asciiomium::runtime::RecentPerformanceWindow recent_performance;
    recent_performance.Reset(started);
    auto last_geometry_poll = started;
    auto next_full_repaint = started + std::chrono::milliseconds(options.full_repaint_ms);
    std::optional<Clock::time_point> previous_frame_started;

    auto host_command = [&](const asciiomium::browser::BrowserCommand& command) {
      if (command.action == asciiomium::browser::BrowserAction::Diagnostics) {
        const auto recent = recent_performance.Snapshot(Clock::now());
        std::ostringstream status;
        status << std::fixed << std::setprecision(1);
        if (!recent.clock_valid || recent.capacity_limited || recent.counters_overflowed) {
          status << "Recent throughput unavailable; ";
        } else if (!recent.rendered_fps) {
          status << "Recent throughput warming up; ";
        } else {
          status << *recent.rendered_fps << " rendered fps; "
                 << *recent.serialized_bytes_per_second / 1024.0 << " encoded KiB/s; ";
          if (recent.frame_p95_ms) status << "frame p95 " << *recent.frame_p95_ms << " ms; ";
          if (recent.cell_reuse_fraction) status << 100.0 * *recent.cell_reuse_fraction << "% reuse; ";
          status << "last " << recent.window_seconds << "s";
          if (recent.warming_up) status << " warming";
          if (recent.stale) status << " idle";
          status << "; ";
        }
        status << "cap " << options.fps << ' ' << (options.deadline_pacing ? "deadline" : "completion");
        client->Notice(status.str()); return;
      }
      asciiomium::app::RenderSettings next; std::string message;
      const auto action = asciiomium::app::ParseRenderCommand(options, command.argument, &next, &message);
      if (action == asciiomium::app::SettingsAction::Invalid) { ++evidence.settings_rejections; client->Notice(message); return; }
      if (action == asciiomium::app::SettingsAction::Inspect) { client->Notice(message); return; }
      bool applied = false;
      try {
        if (action == asciiomium::app::SettingsAction::Save) {
          if (options.render_settings_file.empty()) { client->Notice("Choose --render-settings FILE at startup for rendering-only persistence."); return; }
          const auto temporary = options.render_settings_file.wstring() + L".tmp." + std::to_wstring(GetCurrentProcessId());
          if (std::filesystem::exists(temporary)) throw std::runtime_error("settings temporary path already exists");
          try {
            WriteBinaryFile(temporary, asciiomium::app::SerializeRenderSettings(options));
            if (!MoveFileExW(temporary.c_str(), options.render_settings_file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) throw std::runtime_error("unable to atomically replace rendering settings");
          } catch (...) { std::error_code ignored; std::filesystem::remove(temporary, ignored); throw; }
          client->Notice("Rendering settings saved; no navigation or permission state stored."); return;
        }
        // Prepare fallible resources and geometry before changing authority.
        auto prepared = std::make_unique<RenderResources>(next);
        Options next_options = options; static_cast<asciiomium::app::RenderSettings&>(next_options) = next;
        const auto transform = MakeViewportTransform(next_options, target_columns, target_rows);
        const auto config = prepared->Config(next);
        for (const auto& release : pointer_controller.CancelCapture()) {
          if (client->SendPointerEvent(release)) { ++evidence.pointer_cef_events; ++evidence.input_cef_events; }
        }
        viewport_snapshot = viewport_state.Publish(transform).snapshot;
        scheduler.Reconfigure(next.fps, next.deadline_pacing ? asciiomium::runtime::PacingPolicy::StartDeadline : asciiomium::runtime::PacingPolicy::CompletionDelay, Clock::now());
        options = std::move(next_options); resources = std::move(prepared); render_config = config;
        // Commit safety before optional diagnostic string allocation: no stale
        // previous display or old glyph/mask export may survive a settings change.
        incremental.Reset(); have_terminal_frame = false; force_full_repaint = true;
        recent_performance.Reset(Clock::now());
        scheduler.RequestRefresh(); ++evidence.settings_changes; applied = true;
        next_full_repaint = Clock::now() + std::chrono::milliseconds(options.full_repaint_ms);
        resources->Record(&evidence); RecordGeometry(viewport_snapshot, &evidence);
        client->Notice(message);
      } catch (const std::exception& error) {
        if (!applied) ++evidence.settings_rejections;
        client->Notice(std::string(applied ? "Rendering applied; diagnostic update failed: "
            : "Rendering setting was not applied: ") + error.what());
      }
    };

    auto refresh_terminal_geometry = [&]() {
      if (!terminal_session || !terminal_session->RefreshGeometry()) {
        return;
      }
      // Physical reflow invalidates the display even if this geometry is
      // rejected, or later returns to the last accepted transform unchanged.
      force_full_repaint = true;
      scheduler.RequestRefresh();
      terminal_geometry_usable = false;
      have_terminal_frame = false;
      recent_performance.Reset(Clock::now());
      ++evidence.geometry_invalidations;
      for (const auto& release : pointer_controller.CancelCapture()) {
        if (client->SendPointerEvent(release)) { ++evidence.pointer_cef_events; ++evidence.input_cef_events; }
      }
      target_columns = terminal_session->geometry().columns;
      target_rows = terminal_session->geometry().rows;
      const auto next_transform =
          asciiomium::geometry::ViewportTransform::TryCreate(
              asciiomium::geometry::ViewportConfig{
                  target_columns, target_rows, 0,
                  options.width, options.height,
                  options.cell_aspect, options.fit_mode});
      if (!next_transform.has_value()) {
        if (options.geometry_debug) {
          std::cerr << "geometry rejected terminal=" << target_columns
                    << 'x' << target_rows
                    << " (invalid or unsafe dimensions)\n";
        }
        return;
      }

      terminal_geometry_usable = true;
      const auto change = viewport_state.Publish(*next_transform);
      if (!change.changed) {
        return;
      }

      bool cef_resize_requested = false;
      if (change.browser_changed) {
        cef_resize_requested =
            client->Resize(change.snapshot.transform->browser_width(),
                           change.snapshot.transform->browser_height());
        if (cef_resize_requested) {
          ++evidence.cef_resize_requests;
        }
      }
      viewport_snapshot = change.snapshot;
      RecordGeometry(viewport_snapshot, &evidence);
      if (options.geometry_debug) {
        LogGeometry(viewport_snapshot, cef_resize_requested);
      }
    };

    auto dispatch_input = [&](const std::vector<asciiomium::input::DecodedInputEvent>& events) {
      // One wrapper covers real Feed/Flush and synthetic delivery. Diagnostic
      // writes can corrupt the retained screen even if the page does not paint.
      if (options.input_debug && !events.empty()) {
        force_full_repaint = true;
        scheduler.RequestRefresh();
      }
      ForwardInput(events, client,
                   [&]() { return terminal_geometry_usable ? viewport_state.Snapshot()
                               : asciiomium::geometry::ViewportSnapshot{}; },
                   options, &evidence, &commands, &pointer_controller, &command_changed,
                   show_status, &quit_requested, host_command);
    };

    while (true) {
      ++evidence.loop_iterations;
      const auto pump_started = options.telemetry_enabled ? Clock::now() : Clock::time_point{};
      CefDoMessageLoopWork();
      if (options.telemetry_enabled) {
        const auto pump_ms = Milliseconds(pump_started, Clock::now());
        evidence.cef_pump_timing.AddMilliseconds(pump_ms);
        evidence.cef_pump_max_ms = std::max(evidence.cef_pump_max_ms, pump_ms);
      }
      if (client->callback_failed()) {
        evidence.exit_reason = "callback_error";
        result = 6;
        break;
      }
      const auto now = Clock::now();

      if (terminal_session && terminal_session->stop_requested()) {
        evidence.exit_reason = "console-control";
        break;
      }

      if (terminal_session && client->browser_created()) {
        const std::string input_bytes = terminal_session->ReadInputAvailable();
        if (!input_bytes.empty()) {
          // Mouse bytes can arrive immediately after a terminal resize. Publish
          // the latest #10 transform before decoding/mapping this input batch.
          refresh_terminal_geometry();
          viewport_snapshot = viewport_state.Snapshot();
          last_input_byte_at = now;
          dispatch_input(input_parser.Feed(input_bytes));
        } else if (input_parser.has_pending() &&
                   now - last_input_byte_at >=
                       std::chrono::milliseconds(35)) {
          viewport_snapshot = viewport_state.Snapshot();
          dispatch_input(input_parser.FlushPending());
        }
      }
      if (quit_requested) {
        evidence.exit_reason = "quit-chord";
        break;
      }
      if (options.duration_ms > 0 &&
          now - started >= std::chrono::milliseconds(options.duration_ms)) {
        evidence.exit_reason = "duration";
        break;
      }
      if (options.max_frames > 0 &&
          scheduler.stats().emitted_frames >=
              static_cast<std::uint64_t>(options.max_frames)) {
        evidence.exit_reason = "max-frames";
        break;
      }
      if (!options.terminal_output && client->load_error_code() != 0) {
        evidence.exit_reason = "load-error";
        result = 5;
        break;
      }

      if (terminal_session &&
          now - last_geometry_poll >= std::chrono::milliseconds(40)) {
        last_geometry_poll = now;
        refresh_terminal_geometry();
      }

      const auto state = frame_store->SnapshotState();

      const bool bundled_input_fixture =
          options.url.empty() && options.fixture == "input-focus";
      const bool fixture_available =
          bundled_input_fixture &&
          (!options.input_script.empty() || !options.input_hex.empty()) &&
          client->browser_created() && client->load_complete() &&
          state.view_generation > 0;
      if (fixture_available && !evidence.input_fixture_ready_observed &&
          now >= next_fixture_probe_at) {
        if (client->ExecuteMainFrameJavaScript(
                "window.ASCIIOMIUM_FIXTURE?.snapshot()")) {
          next_fixture_probe_at = now + std::chrono::milliseconds(50);
        }
      }

      const std::string fixture_message = client->LatestFixtureObservation();
      asciiomium::browser::FixtureObservation parsed_fixture;
      if (!fixture_message.empty() &&
          asciiomium::browser::ParseFixtureObservation(
              fixture_message, &parsed_fixture)) {
        fixture_observation = std::move(parsed_fixture);
        evidence.input_fixture_sequence = fixture_observation.sequence;
        evidence.input_fixture_events = fixture_observation.ordered_events;
        evidence.input_fixture_ready_observed =
            fixture_observation.ready_sequence > 0;
      }
      if (evidence.input_fixture_ready_observed &&
          !fixture_ready_ack_requested) {
        fixture_ready_ack_requested =
            client->ExecuteMainFrameJavaScript(
                "window.ASCIIOMIUM_FIXTURE?.ack('ready')");
      }
      if (!options.input_script.empty() &&
          fixture_observation.host_ready_sequence > 0 &&
          !input_script_focus_requested) {
        client->SetFocus(true);
        input_script_focus_requested =
            client->ExecuteMainFrameJavaScript(
                "document.getElementById('input-text')?.focus({preventScroll:true})");
      }
      if (input_script_focus_requested && !evidence.input_focus_observed) {
        evidence.input_focus_observed =
            fixture_observation.focus_sequence >
                fixture_observation.host_ready_sequence &&
            fixture_observation.active_target == "input-text";
      }

      const bool keyboard_ready =
          !options.input_script.empty() && evidence.input_focus_observed;
      // Generic --input-hex injection also supports non-fixture pages.
      // Only the bundled fixture requires the durable handshake.
      const bool pointer_ready =
          !options.input_hex.empty() && client->browser_created() &&
          client->load_complete() && state.view_generation > 0 &&
          (!bundled_input_fixture ||
           fixture_observation.host_ready_sequence > 0);
      if (!input_script_injected && (keyboard_ready || pointer_ready)) {
        input_script_injected = true;
        evidence.input_script_sent = keyboard_ready;
        evidence.input_hex_sent = pointer_ready;
        input_fixture_sequence_before = fixture_observation.sequence;
        input_fixture_before = fixture_observation;
        evidence.input_generation_before = state.presentation_generation;
        viewport_snapshot = viewport_state.Snapshot();
        if (pointer_ready) {
          client->SetFocus(true);
        }
        const std::string_view bytes = pointer_ready
            ? std::string_view(raw_injected_input)
            : std::string_view(options.input_script);
        synthetic_event_queue = input_parser.Feed(bytes);
        const auto flushed = input_parser.FlushPending();
        synthetic_event_queue.insert(synthetic_event_queue.end(),
                                     flushed.begin(), flushed.end());
        next_synthetic_event = 0;
        next_synthetic_event_at = now + std::chrono::milliseconds(60);
      }

      if ((evidence.input_hex_sent || evidence.input_script_sent) &&
          next_synthetic_event < synthetic_event_queue.size() &&
          now >= next_synthetic_event_at) {
        dispatch_input({synthetic_event_queue[next_synthetic_event]});
        ++next_synthetic_event;
        next_synthetic_event_at = now + std::chrono::milliseconds(60);
      }

      if (input_script_injected) {
        if (evidence.input_script_sent) {
          evidence.input_event_observed |=
              fixture_observation.input_sequence > input_fixture_sequence_before;
          evidence.input_value_observed |=
              fixture_observation.input_utf8_hex == expected_input_hex;
          evidence.input_dom_observed =
              evidence.input_event_observed && evidence.input_value_observed;
          if (evidence.input_dom_observed && !fixture_complete_requested) {
            fixture_complete_requested =
                client->ExecuteMainFrameJavaScript(
                    "window.ASCIIOMIUM_FIXTURE?.ack('complete')");
          }
          if (fixture_complete_requested) {
            evidence.input_fixture_complete_observed |=
                fixture_observation.host_complete_sequence >
                input_fixture_sequence_before;
          }
        }
        if (evidence.input_hex_sent) {
          evidence.pointer_dom_observed |=
              fixture_observation.click_sequence > input_fixture_sequence_before &&
              fixture_observation.click_target == "center";
          evidence.pointer_scroll_observed |=
              asciiomium::browser::ScrollChangedAfter(
                  input_fixture_before, fixture_observation);
        }
      }
      if (quit_requested) {
        evidence.exit_reason = "quit-chord";
        break;
      }

      const auto browser_status = client->Status();
      if (options.terminal_output &&
          (command_changed || browser_status.revision != status_revision)) {
        status_revision = browser_status.revision;
        show_status = true;
        status_until = now + std::chrono::seconds(6);
        scheduler.RequestRefresh();
      }
      command_changed = false;
      if (show_status && !commands.active() && now >= status_until) {
        show_status = false;
        scheduler.RequestRefresh();
      }

      if (options.full_repaint_ms > 0 && now >= next_full_repaint) {
        force_full_repaint = true;
        scheduler.RequestRefresh();
        next_full_repaint = now + std::chrono::milliseconds(options.full_repaint_ms);
      }
      scheduler.ObserveSource(state.presentation_generation);
      if (!terminal_geometry_usable || !scheduler.Ready(now)) {
        ++evidence.idle_iterations;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        continue;
      }

      const auto frame_started = Clock::now();
      scheduler.MarkRenderStarted(frame_started);
      const auto presentation = frame_store->SnapshotPresentation();
      const auto acquired = options.telemetry_enabled ? Clock::now() : Clock::time_point{};
      if (options.telemetry_enabled) evidence.acquisition_timing.AddMilliseconds(Milliseconds(frame_started, acquired));
      scheduler.ObserveSource(presentation.presentation_generation);
      if (!presentation.view.valid()) {
        scheduler.CancelRender();
        ++evidence.idle_iterations;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        continue;
      }

      viewport_snapshot = viewport_state.Snapshot();
      if (!viewport_snapshot.valid()) {
        scheduler.CancelRender();
        ++evidence.idle_iterations;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        continue;
      }

      const auto conversion_started = options.telemetry_enabled ? Clock::now() : Clock::time_point{};
      if (presentation.view.width != viewport_snapshot.transform->browser_width() ||
          presentation.view.height != viewport_snapshot.transform->browser_height()) {
        // A browser viewport change is not presentable until CEF supplies a
        // fresh OnPaint at the authoritative dimensions.
        ++evidence.idle_iterations;
        scheduler.CancelRender();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        continue;
      }
      // The coherent snapshot owns immutable view pixels. No second full copy
      // is needed when there is no popup; the popup compositor stays unchanged.
      std::optional<asciiomium::browser::CompositedSourceFrame> composed;
      const auto* bgra = &presentation.view.bgra;
      if (presentation.popup.visible && presentation.popup.has_pixels()) {
        composed.emplace(asciiomium::browser::ComposeViewAndPopup(presentation.view, presentation.popup)); bgra = &composed->bgra;
      } else ++evidence.composition_copies_avoided;
      const auto composed_at = options.telemetry_enabled ? Clock::now() : Clock::time_point{};
      if (options.telemetry_enabled) evidence.composition_timing.AddMilliseconds(Milliseconds(conversion_started, composed_at));
      asciiomium::render::ImageView source_view{
          bgra->data(), presentation.view.width, presentation.view.height,
          static_cast<std::size_t>(presentation.view.width) * 4u,
          asciiomium::render::PixelFormat::BGRA8};
      // Pair renderer timings on the exact same composed BGRA buffer. The
      // full-reference verification pass is timed separately; it is never
      // counted as part of the measured incremental renderer operation.
      const auto renderer_started = options.telemetry_enabled
          ? Clock::now() : Clock::time_point{};
      auto terminal_frame = options.incremental_render
          ? incremental.Render(source_view, *viewport_snapshot.transform, options.glyph_mode, render_config)
          : asciiomium::render::RenderGlyphs(source_view, *viewport_snapshot.transform, options.glyph_mode, render_config);
      const auto renderer_finished = options.telemetry_enabled ? Clock::now() : Clock::time_point{};
      if (options.telemetry_enabled) evidence.renderer_timing.AddMilliseconds(Milliseconds(renderer_started, renderer_finished));
      if (options.incremental_render) {
        const auto stats = incremental.stats();
        if (options.telemetry_enabled)
          evidence.incremental_renderer_timing.AddMilliseconds(Milliseconds(renderer_started, renderer_finished));
        if (options.verify_incremental) {
          const auto reference_started = options.telemetry_enabled ? Clock::now() : Clock::time_point{};
          auto reference_config = render_config;
          reference_config.adaptive_reference = asciiomium::render::IsAdaptiveGlyphMode(options.glyph_mode);
          const auto reference = asciiomium::render::RenderGlyphs(
              source_view, *viewport_snapshot.transform, options.glyph_mode, reference_config);
          const auto reference_finished = options.telemetry_enabled ? Clock::now() : Clock::time_point{};
          if (terminal_frame != reference)
            throw std::runtime_error("incremental renderer differs from full reference");
          if (options.telemetry_enabled)
            evidence.incremental_reference_timing.AddMilliseconds(Milliseconds(reference_started, reference_finished));
          ++evidence.incremental_verified_frames;
        }
        if (stats.inspected_tiles > 0 && stats.changed_tiles == 0 && stats.reused_cells == terminal_frame.size())
          ++evidence.incremental_identical_source_frames;
        evidence.incremental_sampled_cells += stats.sampled_cells;
        evidence.incremental_reused_cells += stats.reused_cells;
        evidence.incremental_full_frames += stats.full_render ? 1 : 0;
        evidence.incremental_inspected_tiles += stats.inspected_tiles;
        evidence.incremental_changed_tiles += stats.changed_tiles;
      }
      if (options.terminal_output && (show_status || commands.active())) {
        // Transient, one-row overlay: no viewport reservation or altered mouse
        // coordinate transform. Pointer events are consumed during command entry.
        std::string line;
        if (commands.active()) line = ": " + commands.DisplayText(static_cast<std::size_t>(std::max(0, terminal_frame.columns() - 2)));
        else {
          line = browser_status.loading ? "Loading " : "Ready ";
          if (!browser_status.notice.empty()) line = browser_status.notice + " | ";
          line += browser_status.url + " | " + browser_status.title + " | Ctrl+Alt+O commands";
        }
        line = asciiomium::browser::TerminalSafeText(line, static_cast<std::size_t>(terminal_frame.columns()));
        auto cells = terminal_frame.cells();
        for (int column = 0; column < terminal_frame.columns(); ++column) {
          auto& cell = cells[static_cast<std::size_t>(terminal_frame.rows() - 1) *
                             terminal_frame.columns() + column];
          cell.glyph = column < static_cast<int>(line.size()) ? static_cast<unsigned char>(line[column]) : U' ';
          cell.foreground = asciiomium::render::TerminalColor::Rgb({255, 255, 255});
          cell.background = asciiomium::render::TerminalColor::Rgb({24, 44, 64});
        }
        terminal_frame = asciiomium::render::TerminalFrame(terminal_frame.columns(), terminal_frame.rows(), std::move(cells));
      }
      const auto conversion_finished = options.telemetry_enabled ? Clock::now() : Clock::time_point{};

      // Comparison is opt-in: both paths consume the same immutable logical
      // frame, so CSS animation scheduling cannot confound the byte comparison.
      asciiomium::terminal::DifferentialPlan plan;
      asciiomium::terminal::DifferentialEmission delta;
      const auto planning_started = options.telemetry_enabled ? Clock::now() : Clock::time_point{};
      if (options.differential_output || options.compare_emitter) {
        plan = asciiomium::terminal::PlanDifferentialFrame(
            have_terminal_frame ? &last_terminal_frame : nullptr,
            terminal_frame, force_full_repaint, options.compact_output
                ? asciiomium::terminal::DifferentialEncoding::Compact : asciiomium::terminal::DifferentialEncoding::Reference);
      }
      const auto planning_finished = options.telemetry_enabled ? Clock::now() : Clock::time_point{};
      if (options.differential_output || options.compare_emitter) {
        delta = asciiomium::terminal::SerializeDifferentialFrame(terminal_frame, plan);
      }
      const auto differential_finished = options.telemetry_enabled ? Clock::now() : Clock::time_point{};
      std::string full_bytes;
      if (!options.differential_output || options.compare_emitter) {
        full_bytes = asciiomium::terminal::SerializeFullFrame(terminal_frame).bytes;
        if (force_full_repaint) {
          full_bytes.insert(0, std::string(asciiomium::terminal::kResetSgr) +
                                  asciiomium::terminal::kClearScreen);
        }
      }
      const auto full_finished = options.telemetry_enabled ? Clock::now() : Clock::time_point{};
      if (options.compare_emitter) {
        evidence.reference_full_bytes += full_bytes.size();
        evidence.reference_differential_bytes += delta.bytes.size();
        if (options.telemetry_enabled) {
          evidence.full_reference_timing.AddMilliseconds(
              Milliseconds(differential_finished, full_finished));
        }
      }
      const bool reconstructing = force_full_repaint;
      std::string payload = options.differential_output ? std::move(delta.bytes)
                                                       : std::move(full_bytes);
      const auto write_started = options.telemetry_enabled ? Clock::now() : Clock::time_point{};
      if (terminal_session && !payload.empty()) {
        terminal_session->Write(payload);
      }
      const auto write_finished = Clock::now();
      // The previous frame remains trusted only after Write succeeds. A partial
      // write exception leaves it unchanged and follows the existing teardown.
      force_full_repaint = false;
      evidence.total_vt_bytes += payload.size();
      evidence.last_vt_bytes = payload.size();
      if (payload.empty()) ++evidence.empty_payload_frames;
      if (reconstructing) ++evidence.full_reconstructions;
      evidence.written_cells += options.differential_output ? plan.written_cells : terminal_frame.size();
      evidence.emitted_runs += options.differential_output ? plan.runs.size()
                                                         : static_cast<std::size_t>(terminal_frame.rows());
      if (options.differential_output || options.compare_emitter) {
        evidence.changed_cells += plan.changed_cells;
        evidence.changed_runs += plan.changed_runs;
        if (options.telemetry_enabled) {
          evidence.differential_planning_timing.AddMilliseconds(
              Milliseconds(planning_started, planning_finished));
          evidence.differential_serialization_timing.AddMilliseconds(
              Milliseconds(planning_finished, differential_finished));
        }
      }

      if (options.telemetry_enabled) {
        evidence.conversion_timing.AddMilliseconds(
            Milliseconds(conversion_started, conversion_finished));
        evidence.serialization_timing.AddMilliseconds(options.differential_output
            ? Milliseconds(planning_finished, differential_finished)
            : Milliseconds(differential_finished, full_finished));
        if (terminal_session && !payload.empty()) {
          evidence.write_timing.AddMilliseconds(Milliseconds(write_started, write_finished));
        }
      }
      if (composed && composed->popup_composited) {
        ++evidence.popup_composited_frames;
      }

      if (presentation.presentation_generation > scheduler.stats().last_rendered_source_generation) {
        ++evidence.distinct_generations_rendered;
      }
      scheduler.MarkRendered(write_finished,
                             presentation.presentation_generation);
      const auto recent_sampled = options.incremental_render
          ? incremental.stats().sampled_cells : terminal_frame.size();
      const auto recent_reused = options.incremental_render
          ? incremental.stats().reused_cells : 0;
      (void)recent_performance.AddFrame(write_finished, payload.size(),
          Milliseconds(frame_started, write_finished), recent_sampled, recent_reused);
      if (options.telemetry_enabled) {
        evidence.frame_timing.AddMilliseconds(Milliseconds(frame_started, write_finished));
        if (!evidence.first_completed_frame_ms)
          evidence.first_completed_frame_ms = Milliseconds(started, write_finished);
        if (previous_frame_started) {
          const auto interval_ms = Milliseconds(*previous_frame_started, frame_started);
          evidence.frame_interval_timing.AddMilliseconds(interval_ms);
          evidence.frame_interval_max_ms = std::max(evidence.frame_interval_max_ms, interval_ms);
        }
        previous_frame_started = frame_started;
      }
      if (!payload.empty()) scheduler.MarkEmitted();
      if (vt_transcript.is_open()) {
        WriteVtTranscriptFrame(vt_transcript, evidence.vt_transcript_frames, terminal_frame,
            have_terminal_frame ? &last_terminal_frame : nullptr, reconstructing, payload,
            presentation.presentation_generation, viewport_snapshot.generation,
            evidence.settings_changes, options, render_config);
        ++evidence.vt_transcript_frames;
      }
      last_terminal_frame = std::move(terminal_frame);
      have_terminal_frame = true;
    }
    if (vt_transcript.is_open()) {
      vt_transcript << "{\"complete_frames\":" << evidence.vt_transcript_frames << "}\n";
      vt_transcript.flush();
      if (!vt_transcript) throw std::runtime_error("Failed to finish VT transcript");
      vt_transcript.close();
    }

  } catch (const std::exception& error) {
    deferred_error = "Live render loop failed: " + std::string(error.what());
    evidence.exit_reason = "exception";
    result = 6;
  }

  // Finalize at the render-loop boundary, before closure can add more paints
  // or process work. This also records a useful partial interval after errors.
  if (measurement_started) {
    evidence.duration_seconds = std::chrono::duration<double>(Clock::now() - *measurement_started).count();
    evidence.measurement_source_end = frame_store->SnapshotState();
    if (options.telemetry_enabled) {
      evidence.process_measurement = asciiomium::runtime::MeasureProcess(
          process_start, asciiomium::runtime::ReadProcessSnapshot(), evidence.duration_seconds);
    }
  }

  evidence.load_complete = client->load_complete();
  evidence.http_status = client->http_status_code();
  evidence.load_error = client->load_error_code();
  evidence.load_error_text = client->load_error_text();
  evidence.failed_url = client->failed_url();
  evidence.browser_status = client->Status();

  client->CloseBrowser();
  const auto close_deadline = Clock::now() + std::chrono::seconds(5);
  while (!client->closed() && Clock::now() < close_deadline) {
    CefDoMessageLoopWork();
    client->CloseBrowser();  // Service pending creation after its stack unwinds.
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  evidence.closed_cleanly = client->closed();
  evidence.callback_status = client->callback_status();
  if (evidence.callback_status.failed() && result == 0) {
    evidence.exit_reason = "callback_error";
    result = 6;
  }
  if (!evidence.closed_cleanly && result == 0) {
    deferred_error = "CEF browser did not close before shutdown deadline";
    result = 7;
  }

  if (terminal_session) {
    evidence.terminal_restoration = terminal_session->Restore();
    terminal_session.reset();
  }
  // Keep the legacy boolean for headless readers: no terminal state needed
  // restoration there. The additive detail distinguishes that case from an
  // observed successful cleanup, including constructor rollback.
  evidence.terminal_restored = !options.terminal_output ||
                              evidence.terminal_restoration.succeeded();
  if (!evidence.terminal_restored) {
    if (!deferred_error.empty()) deferred_error += '\n';
    deferred_error += "Terminal restoration incomplete (failed steps " +
                      std::to_string(evidence.terminal_restoration.failed_steps) +
                      ", first OS error " +
                      std::to_string(evidence.terminal_restoration.first_error) + ")";
    if (result == 0) result = 11;
  }

  evidence.source_state = frame_store->SnapshotState();
  evidence.input_generation_after =
      evidence.source_state.presentation_generation;
  evidence.input_paint_observed =
      (evidence.input_script_sent || evidence.input_hex_sent) &&
      evidence.input_generation_after > evidence.input_generation_before;
  evidence.scheduler = scheduler.stats();

  client = nullptr;
  if (!cef_session.Shutdown(&evidence.callback_status)) {
    std::cerr << "CEF shutdown timed out; terminal restoration "
              << (evidence.terminal_restored ? "completed" : "incomplete")
              << ", active private data retained.\n";
    std::_Exit(7);
  }
  if (evidence.callback_status.failed() && result == 0) {
    evidence.exit_reason = "callback_error";
    result = 6;
  }
  evidence.profile_cleanup = profile.Finish();
  evidence.profile_cleanup_deferred = profile.cleanup_deferred();
  if (evidence.profile_cleanup_deferred) evidence.profile_cleanup = false;
  evidence.profile_cleanup_attempts = profile.cleanup_attempts();
  evidence.profile_cleanup_error = profile.cleanup_error_code();
  if (!evidence.profile_cleanup && !evidence.profile_cleanup_deferred) {
    std::cerr << "Private browser data cleanup failed (OS error " << profile.cleanup_error_code()
              << "); temporary data remains at " << CefString(profile.root().wstring()).ToString() << '\n';
    if (result == 0) result = 10;
  }
  if (!deferred_error.empty()) std::cerr << deferred_error << '\n';
  if (evidence.callback_status.failed()) {
    std::cerr << "CEF callback failed: "
              << asciiomium::browser::CallbackFailureName(evidence.callback_status.first_failure)
              << "; rejected paints=" << evidence.callback_status.paint_failures
              << ", suppressed paints=" << evidence.callback_status.suppressed_paints << '\n';
  }

  evidence.final_frame_matches_configuration = have_terminal_frame;
  if (!have_terminal_frame && scheduler.stats().rendered_frames == 0 && result == 0) {
    std::cerr << "No terminal frame was produced\n";
    result = 8;
  }

  try {
    if (!options.cells_output.empty() && have_terminal_frame)
      WriteCellEvidence(options.cells_output, last_terminal_frame, options, render_config, evidence);
    if (!options.evidence_svg.empty() && have_terminal_frame) {
      WriteTerminalFrameSvg(options.evidence_svg, last_terminal_frame, options.glyph_mode, render_config.atlas, render_config.adaptive_atlas);
    }
    if (!options.vt_output.empty() && have_terminal_frame) {
      // A final delta alone is not replayable. This evidence artifact always
      // remains a standalone reference-frame snapshot, regardless of live mode.
      WriteBinaryFile(options.vt_output,
                      asciiomium::terminal::SerializeFullFrame(last_terminal_frame).bytes);
    }
    evidence.runtime_result = result;
    WriteReport(options.report, options, evidence);
  } catch (const std::exception& error) {
    std::cerr << "Failed to write live evidence: " << error.what() << '\n';
    if (result == 0) result = 9;
  }

  if (!options.quiet) {
    std::cout << "ASCIIomium live: paints=" << evidence.source_state.view_paint_count
              << " rendered=" << evidence.scheduler.rendered_frames
              << " emitted=" << evidence.scheduler.emitted_frames
              << " coalesced="
              << evidence.scheduler.coalesced_source_generations
              << " conversion_avg_ms=" << std::fixed << std::setprecision(3)
              << (options.telemetry_enabled && evidence.conversion_timing.count() > 0
                      ? std::to_string(evidence.conversion_timing.average_ms()) : "unavailable")
              << " conversion_p95_ms="
              << (options.telemetry_enabled && evidence.conversion_timing.count() > 0
                      ? std::to_string(evidence.conversion_timing.percentile_ms(0.95)) : "unavailable")
              << " geometry_gen=" << evidence.geometry_generation
              << " exit=" << evidence.exit_reason << '\n';
  }

  return result;
}

}  // namespace

int main(int argc, char** argv) {
  CefMainArgs main_args(GetModuleHandle(nullptr));
  CefRefPtr<CefApp> app(new asciiomium::browser::RuntimeApp);

  // This executable also services Chromium renderer/GPU/utility subprocesses.
  // Subprocesses must exit before terminal ownership or CLI validation occurs.
  const int subprocess_exit = CefExecuteProcess(main_args, app, nullptr);
  if (subprocess_exit >= 0) {
    return subprocess_exit;
  }
  if (argc == 2 && (std::string_view(argv[1]) == "--version" || std::string_view(argv[1]) == "-V")) {
    const auto info = asciiomium::GetBuildInfo();
    std::cout << asciiomium::FormatBuildInfo(info) << '\n';
    return info.cef_runtime_matches_headers ? 0 : 2;
  }

  try { asciiomium::browser::InitializePrivateWorker(); }
  catch (const std::exception& error) {
    std::cerr << "Private worker initialization failed: " << error.what() << '\n';
    return 1;
  }

  Options options;
  if (!ParseArgs(argc, argv, &options)) {
    PrintUsage();
    return 2;
  }

  try {
    if (options.private_mode && asciiomium::browser::PrivateWorkerRoot().empty())
      return asciiomium::browser::RunPrivateProcess(options.report, asciiomium::browser::ProcessArguments());
    if (!asciiomium::browser::PrivateWorkerRoot().empty())
      options.report = asciiomium::browser::PrivateWorkerRoot() / asciiomium::browser::kPrivateWorkerReportFilename;
    return BrowserProcessMain(options, main_args, app);
  } catch (const std::exception& error) {
    std::cerr << "ASCIIomium live failed: " << error.what() << '\n';
    return 1;
  }
}
