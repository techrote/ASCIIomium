#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "render/color_quantizer.h"
#include "runtime/process_metrics.h"
#include "runtime/timing_series.h"
#include "terminal/differential_frame_emitter.h"
#include "terminal/full_frame_emitter.h"
#include "terminal/terminal_sequences.h"

// Benchmark-only reference copied from exact qualified PR #46:
// 935d90461b8c9a2f2edc04391d54a0656690f593.
// Original Git blobs: full emitter 3c9d8bbc4dedffc5c26e8aef5e054f33109d84d4;
// sequence builders 1ac8c5bddb9a295a923064bf9722199e2296f496.
// Only namespace qualification is adapted. This is compiled reference source,
// not a timing claim about the historical released binary or owner hardware.
namespace asciiomium::qualified_vt_46 {
using terminal::FullFrameEmission;
using terminal::kCursorHome;
using terminal::kResetSgr;
std::string BuildCursorPosition(int row, int column) {
  row = std::max(row, 1);
  column = std::max(column, 1);
  std::ostringstream stream;
  stream << "\x1b[" << row << ';' << column << 'H';
  return stream.str();
}

std::string BuildRgbForeground(unsigned char red,
                               unsigned char green,
                               unsigned char blue) {
  std::ostringstream stream;
  stream << "\x1b[38;2;" << static_cast<int>(red) << ';'
         << static_cast<int>(green) << ';' << static_cast<int>(blue) << 'm';
  return stream.str();
}

std::string BuildRgbBackground(unsigned char red,
                               unsigned char green,
                               unsigned char blue) {
  std::ostringstream stream;
  stream << "\x1b[48;2;" << static_cast<int>(red) << ';'
         << static_cast<int>(green) << ';' << static_cast<int>(blue) << 'm';
  return stream.str();
}

std::string BuildIndexedForeground(unsigned char index) {
  std::ostringstream stream;
  stream << "\x1b[38;5;" << static_cast<int>(index) << 'm';
  return stream.str();
}

std::string BuildIndexedBackground(unsigned char index) {
  std::ostringstream stream;
  stream << "\x1b[48;5;" << static_cast<int>(index) << 'm';
  return stream.str();
}

namespace {

void AppendColor(std::string* output,
                 const render::TerminalColor& color,
                 bool foreground) {
  if (color.is_indexed()) {
    *output += foreground ? BuildIndexedForeground(color.index)
                          : BuildIndexedBackground(color.index);
    return;
  }

  const auto rgb = color.rgb;
  *output += foreground ? BuildRgbForeground(rgb.r, rgb.g, rgb.b)
                        : BuildRgbBackground(rgb.r, rgb.g, rgb.b);
}

[[nodiscard]] bool IsUnicodeScalar(char32_t codepoint) noexcept {
  return codepoint <= 0x10FFFF &&
         !(codepoint >= 0xD800 && codepoint <= 0xDFFF);
}

}  // namespace

std::string EncodeUtf8(char32_t codepoint) {
  if (!IsUnicodeScalar(codepoint)) {
    throw std::invalid_argument("terminal glyph is not a Unicode scalar value");
  }

  std::string output;
  if (codepoint <= 0x7F) {
    output.push_back(static_cast<char>(codepoint));
    return output;
  }
  if (codepoint <= 0x7FF) {
    output.push_back(static_cast<char>(0xC0 | (codepoint >> 6)));
    output.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
    return output;
  }
  if (codepoint <= 0xFFFF) {
    output.push_back(static_cast<char>(0xE0 | (codepoint >> 12)));
    output.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
    output.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
    return output;
  }

  output.push_back(static_cast<char>(0xF0 | (codepoint >> 18)));
  output.push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3F)));
  output.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
  output.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
  return output;
}

FullFrameEmission SerializeFullFrame(const render::TerminalFrame& frame) {
  if (frame.columns() <= 0 || frame.rows() <= 0 || frame.size() == 0) {
    throw std::invalid_argument("full-frame VT emitter requires a non-empty frame");
  }

  FullFrameEmission emission;
  emission.cell_count = frame.size();

  // The output is intentionally assembled into one contiguous buffer. The
  // TerminalSession then writes it in large chunks rather than issuing a
  // syscall for each cell.
  emission.bytes.reserve(frame.size() * 8u);

  std::optional<render::TerminalColor> current_foreground;
  std::optional<render::TerminalColor> current_background;

  for (int row = 0; row < frame.rows(); ++row) {
    if (row == 0) {
      emission.bytes += kCursorHome;
    } else {
      emission.bytes += BuildCursorPosition(row + 1, 1);
    }
    ++emission.cursor_move_count;

    for (int column = 0; column < frame.columns(); ++column) {
      const auto& cell = frame.at(column, row);

      if (!current_foreground.has_value() ||
          current_foreground.value() != cell.foreground) {
        AppendColor(&emission.bytes, cell.foreground, true);
        current_foreground = cell.foreground;
        ++emission.sgr_update_count;
      }
      if (!current_background.has_value() ||
          current_background.value() != cell.background) {
        AppendColor(&emission.bytes, cell.background, false);
        current_background = cell.background;
        ++emission.sgr_update_count;
      }

      emission.bytes += EncodeUtf8(cell.glyph);
    }
  }

  // Right-margin safety: after the final cell, emit cursor motion before any
  // later graphic byte. VT autowrap only becomes dangerous when a subsequent
  // printable character consumes the pending wrap. CUP also avoids mutating
  // DECAWM, whose previous private-mode state cannot be queried reliably via
  // the Windows Console API.
  emission.bytes += kCursorHome;
  ++emission.cursor_move_count;
  emission.bytes += kResetSgr;
  ++emission.sgr_update_count;

  return emission;
}


}  // namespace asciiomium::qualified_vt_46

namespace {
using namespace asciiomium;
using Clock = std::chrono::steady_clock;
struct Sample {
  std::array<double, 6> milliseconds{};
  std::size_t full_bytes = 0, reference_delta_bytes = 0, compact_delta_bytes = 0;
};
struct Options {
  int samples = 120;
  render::ColorMode colors = render::ColorMode::Rgb1024;
  std::string json;
};
std::uint32_t Mix(std::uint32_t value) noexcept {
  value ^= value >> 16;
  value *= 0x7feb352du;
  value ^= value >> 15;
  value *= 0x846ca68bu;
  return value ^ (value >> 16);
}
render::TerminalFrame MakeFrame(int columns, int rows, int frame, int scenario,
                                render::ColorMode mode) {
  const render::ModeQuantizer quantizer(mode);
  std::vector<render::TerminalCell> cells;
  cells.reserve(static_cast<std::size_t>(columns * rows));
  const int patch_left = (frame * 3) % (columns - 12);
  const int patch_top = 3 + (frame / 7) % (rows - 8);
  constexpr char text[] = "ASCIIomium live document text 0123456789 / navigation ";
  constexpr auto text_length = sizeof(text) - 1;
  for (int row = 0; row < rows; ++row) {
    for (int column = 0; column < columns; ++column) {
      const auto coordinate = static_cast<std::uint32_t>(row * columns + column);
      auto foreground = render::Rgb8{225, 230, 240};
      auto background = render::Rgb8{static_cast<std::uint8_t>(12 + row / 3), 22, 40};
      char32_t glyph = (row % 3 == 0) ? U'\u2580' :
          static_cast<unsigned char>(text[(coordinate + (scenario == 1 ? frame * 7u : 0u)) % text_length]);
      if (scenario == 2) {
        const auto a = Mix(coordinate + static_cast<std::uint32_t>(frame) * 65537u);
        const auto b = Mix(a ^ 0xAF01279Bu);
        foreground = {static_cast<std::uint8_t>(a), static_cast<std::uint8_t>(a >> 8),
                      static_cast<std::uint8_t>(a >> 16)};
        background = {static_cast<std::uint8_t>(b), static_cast<std::uint8_t>(b >> 8),
                      static_cast<std::uint8_t>(b >> 16)};
        glyph = static_cast<char32_t>(0x2800 + (a & 255));
      } else if (scenario == 3 && column >= patch_left && column < patch_left + 12 &&
                 row >= patch_top && row < patch_top + 5) {
        foreground = {240, 120, 24}; background = {12, 180, 120};
        glyph = static_cast<char32_t>(0x2580 + ((row + column + frame) % 32));
      }
      cells.push_back({glyph, quantizer.Quantize(foreground), quantizer.Quantize(background)});
    }
  }
  return render::TerminalFrame(columns, rows, std::move(cells));
}
double Ms(Clock::time_point begin, Clock::time_point end) {
  return std::chrono::duration<double, std::milli>(end - begin).count();
}
template<class T> void Optional(std::ostream& out, const std::optional<T>& value) {
  if (value) out << *value; else out << "null";
}
void Timing(std::ostream& out, const runtime::TimingSeries& timing) {
  out << "{\"count\":" << timing.count() << ",\"mean_ms\":" << timing.average_ms()
      << ",\"p50_ms\":" << timing.percentile_ms(0.50)
      << ",\"p95_ms\":" << timing.percentile_ms(0.95)
      << ",\"p99_ms\":" << timing.percentile_ms(0.99) << '}';
}
void Hash(std::uint64_t& value, std::string_view bytes) {
  for (unsigned char byte : bytes) { value ^= byte; value *= 1099511628211ull; }
}
void RunCase(std::ostream& out, const Options& options, int columns, int rows, int scenario) {
  static constexpr const char* names[]{"static-ui", "scroll-text", "dense-motion", "mixed-ui-patch"};
  render::TerminalFrame previous;
  bool have_previous = false;
  std::vector<Sample> observations;
  observations.reserve(options.samples);
  std::array<runtime::TimingSeries, 6> timing;
  std::uint64_t full_bytes = 0, reference_bytes = 0, compact_bytes = 0;
  std::uint64_t full_hash = 14695981039346656037ull;
  std::size_t maximum_owned_bytes = 0;
  const auto start_process = runtime::ReadProcessSnapshot();
  const auto started = Clock::now();
  for (int index = 0; index < options.samples; ++index) {
    auto current = MakeFrame(columns, rows, index, scenario, options.colors);
    Sample sample;
    terminal::FullFrameEmission legacy, optimized;
    terminal::DifferentialPlan reference_plan, compact_plan;
    terminal::DifferentialEmission reference_delta, compact_delta;
    const auto historical = [&] {
      const auto begin = Clock::now();
      legacy = qualified_vt_46::SerializeFullFrame(current);
      sample.milliseconds[0] = Ms(begin, Clock::now());
    };
    const auto candidate = [&] {
      const auto begin = Clock::now();
      optimized = terminal::SerializeFullFrame(current);
      sample.milliseconds[1] = Ms(begin, Clock::now());
    };
    const auto differential = [&](bool compact) {
      const auto begin = Clock::now();
      auto plan = terminal::PlanDifferentialFrame(have_previous ? &previous : nullptr, current,
          false, compact ? terminal::DifferentialEncoding::Compact : terminal::DifferentialEncoding::Reference);
      const auto planned = Clock::now();
      auto emission = terminal::SerializeDifferentialFrame(current, plan);
      const auto finished = Clock::now();
      const std::size_t slot = compact ? 4u : 2u;
      sample.milliseconds[slot] = Ms(begin, planned);
      sample.milliseconds[slot + 1] = Ms(planned, finished);
      if (emission.bytes.size() != plan.estimated_bytes)
        throw std::runtime_error("differential byte estimate mismatch");
      if (compact) { compact_plan = std::move(plan); compact_delta = std::move(emission); }
      else { reference_plan = std::move(plan); reference_delta = std::move(emission); }
    };
    // Alternate both pair orders; never compare independently generated frames.
    if (index % 2 == 0) { historical(); candidate(); differential(false); differential(true); }
    else { candidate(); historical(); differential(true); differential(false); }
    if (legacy.bytes != optimized.bytes)
      throw std::runtime_error("legacy full payload differs from exact qualified-source oracle");
    if (compact_delta.bytes.size() > reference_delta.bytes.size())
      throw std::runtime_error("compact bytes exceed paired reference");
    for (std::size_t i = 0; i < timing.size(); ++i) timing[i].AddMilliseconds(sample.milliseconds[i]);
    sample.full_bytes = optimized.bytes.size();
    sample.reference_delta_bytes = reference_delta.bytes.size();
    sample.compact_delta_bytes = compact_delta.bytes.size();
    full_bytes += sample.full_bytes; reference_bytes += sample.reference_delta_bytes;
    compact_bytes += sample.compact_delta_bytes;
    Hash(full_hash, optimized.bytes);
    maximum_owned_bytes = std::max(maximum_owned_bytes,
        (current.cells().capacity() + previous.cells().capacity()) * sizeof(render::TerminalCell) +
        legacy.bytes.capacity() + optimized.bytes.capacity() +
        reference_delta.bytes.capacity() + compact_delta.bytes.capacity() +
        (reference_plan.runs.capacity() + compact_plan.runs.capacity()) * sizeof(terminal::CellRun) +
        observations.capacity() * sizeof(Sample) + sizeof(timing));
    observations.push_back(sample);
    previous = std::move(current);
    have_previous = true;
  }
  const auto stopped = Clock::now();
  const auto end_process = runtime::ReadProcessSnapshot();
  const double wall_seconds = std::chrono::duration<double>(stopped - started).count();
  const auto process = runtime::MeasureProcess(start_process, end_process, wall_seconds);
  std::ostringstream checksum; checksum << std::hex << full_hash;
  out << "{\"scenario\":\"" << names[scenario] << "\",\"columns\":" << columns << ",\"rows\":" << rows
      << ",\"frames\":" << options.samples << ",\"full_payload_equalities\":" << options.samples
      << ",\"full_stream_fnv1a64\":\"" << checksum.str()
      << "\",\"full_bytes\":" << full_bytes << ",\"reference_delta_bytes\":" << reference_bytes
      << ",\"compact_delta_bytes\":" << compact_bytes
      << ",\"harness_wall_seconds\":" << wall_seconds
      << ",\"harness_peak_owned_capacity_bytes\":" << maximum_owned_bytes
      << ",\"process\":{\"scope\":\"benchmark process, all compared paths and fixture generation\",\"cpu_ms\":";
  Optional(out, process.cpu_time_ms);
  out << ",\"cpu_interval_seconds\":"; Optional(out, process.cpu_interval_seconds);
  out << ",\"start_working_set_bytes\":"; Optional(out, start_process.working_set_bytes);
  out << ",\"end_working_set_bytes\":"; Optional(out, end_process.working_set_bytes);
  out << ",\"start_private_bytes\":"; Optional(out, start_process.private_bytes);
  out << ",\"end_private_bytes\":"; Optional(out, end_process.private_bytes);
  out << ",\"lifetime_peak_working_set_bytes\":"; Optional(out, end_process.lifetime_peak_working_set_bytes);
  out << "},\"timing\":{";
  static constexpr const char* labels[]{"qualified_full", "optimized_full", "reference_plan",
                                      "reference_serialize", "compact_plan", "compact_serialize"};
  for (std::size_t i = 0; i < timing.size(); ++i) {
    if (i) out << ',';
    out << '"' << labels[i] << "\":"; Timing(out, timing[i]);
  }
  out << "},\"raw\":[";
  for (std::size_t i = 0; i < observations.size(); ++i) {
    if (i) out << ',';
    out << '[';
    for (std::size_t column = 0; column < 6; ++column) {
      if (column) out << ',';
      out << observations[i].milliseconds[column];
    }
    out << ',' << observations[i].full_bytes << ',' << observations[i].reference_delta_bytes
        << ',' << observations[i].compact_delta_bytes << ']';
  }
  out << "]}";
}
}  // namespace
int main(int argc, char** argv) {
  try {
    Options options;
    for (int i = 1; i < argc; ++i) {
      const std::string_view argument(argv[i]);
      if (argument == "--help") {
        std::cout << "asciiomium_vt_throughput_benchmark --json PATH [--samples 10..1000] "
                     "[--colors true|16|256|512|1024]\n";
        return 0;
      }
      if (i + 1 == argc) throw std::invalid_argument("missing benchmark option value");
      const std::string_view value(argv[++i]);
      if (argument == "--json") options.json = value;
      else if (argument == "--samples") {
        const auto parsed = std::from_chars(value.data(), value.data() + value.size(), options.samples);
        if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() ||
            options.samples < 10 || options.samples > 1000) throw std::invalid_argument("invalid samples");
      } else if (argument == "--colors") {
        if (!render::TryParseColorMode(value, &options.colors)) throw std::invalid_argument("invalid colors");
      } else throw std::invalid_argument("unknown benchmark option");
    }
    if (options.json.empty()) throw std::invalid_argument("--json is required");
    std::ofstream out(options.json, std::ios::binary);
    if (!out) throw std::runtime_error("cannot open benchmark report");
    out << std::fixed << std::setprecision(6)
        << "{\"schema\":\"asciiomium-vt-throughput-v1\","
        << "\"scope\":\"matched immutable synthetic terminal cells; no CEF, terminal write, pacing or browser FPS\","
        << "\"qualified_reference_source\":\"935d90461b8c9a2f2edc04391d54a0656690f593\","
        << "\"qualified_reference_tree\":\"82d9cbfd80d4bb4e20f87d35f43bf13437abcd02\","
        << "\"comparison\":\"compiled historical serializer algorithm vs current optimized implementation; pair order alternates\","
        << "\"percentile\":\"ceil(p*(N-1)), all samples including initial reconstruction\","
        << "\"raw_fields\":[\"qualified_full_ms\",\"optimized_full_ms\",\"reference_plan_ms\","
           "\"reference_serialize_ms\",\"compact_plan_ms\",\"compact_serialize_ms\","
           "\"full_bytes\",\"reference_delta_bytes\",\"compact_delta_bytes\"],"
        << "\"color_mode\":\"" << render::ColorModeName(options.colors) << "\",\"cases\":[";
    bool first = true;
    for (const auto& dimensions : {std::pair{80, 25}, std::pair{160, 50}, std::pair{240, 70}}) {
      for (int scenario = 0; scenario < 4; ++scenario) {
        if (!first) out << ',';
        first = false;
        RunCase(out, options, dimensions.first, dimensions.second, scenario);
      }
    }
    out << "]}\n";
    out.flush();
    if (!out) throw std::runtime_error("failed writing benchmark report");
    std::cout << "Wrote 12 paired VT cases with " << options.samples << " frames each\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "VT throughput benchmark: " << error.what() << '\n';
    return 1;
  }
}
