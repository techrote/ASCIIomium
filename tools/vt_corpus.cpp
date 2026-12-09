#include <array>
#include <charconv>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "render/color_quantizer.h"
#include "terminal/differential_frame_emitter.h"
#include "terminal/full_frame_emitter.h"
#include "terminal/terminal_sequences.h"

// Frozen logical cells and VT for decoders outside the C++ emitter/test code.
// This does not substitute for the source-pixel or physical-terminal campaign.
namespace {
using namespace asciiomium;
struct Generator {
  std::uint32_t value = 0x003B17u;
  std::uint32_t Next() noexcept {
    value ^= value << 13;
    value ^= value >> 17;
    value ^= value << 5;
    return value;
  }
};
std::string Hex(std::string_view bytes) {
  constexpr char digits[] = "0123456789abcdef";
  std::string result;
  result.reserve(bytes.size() * 2u);
  for (unsigned char value : bytes) {
    result.push_back(digits[value >> 4]);
    result.push_back(digits[value & 15]);
  }
  return result;
}
void Color(std::ostream& output, const render::TerminalColor& color) {
  // kind, index-or-red, green, blue; palette indices retain their representation.
  if (color.is_indexed()) output << "[1," << static_cast<unsigned>(color.index) << ",0,0]";
  else output << "[2," << static_cast<unsigned>(color.rgb.r) << ','
              << static_cast<unsigned>(color.rgb.g) << ','
              << static_cast<unsigned>(color.rgb.b) << ']';
}
render::TerminalFrame Uniform(int columns, int rows) {
  const render::TerminalCell cell{U'\u2580', render::TerminalColor::Rgb({230, 230, 230}),
                                  render::TerminalColor::Rgb({10, 20, 30})};
  return render::TerminalFrame(columns, rows,
      std::vector<render::TerminalCell>(static_cast<std::size_t>(columns * rows), cell));
}
void Run(std::ostream& output, int frames) {
  constexpr int physical_columns = 64, physical_rows = 20;
  constexpr std::array<render::ColorMode, 5> modes{render::ColorMode::Indexed16,
      render::ColorMode::Indexed256, render::ColorMode::Rgb512,
      render::ColorMode::Rgb1024, render::ColorMode::TrueColor};
  Generator random;
  render::TerminalFrame previous;
  output << "{\"schema\":\"asciiomium-vt-corpus-v1\",\"seed\":15127,\"frames\":" << frames
         << ",\"source\":\"synthetic-logical-cells-v1\",\"physical_columns\":" << physical_columns
         << ",\"physical_rows\":" << physical_rows << "}\n";
  for (int frame = 0; frame < frames; ++frame) {
    const bool have_previous = previous.size() != 0;
    int columns = have_previous ? previous.columns() : 1;
    int rows = have_previous ? previous.rows() : 1;
    if (frame % 13 == 1) { columns = physical_columns; rows = physical_rows; }
    else if (frame % 13 == 0 && have_previous) {
      columns = 1 + static_cast<int>(random.Next() % physical_columns);
      rows = 1 + static_cast<int>(random.Next() % physical_rows);
    }
    auto cells = have_previous && columns == previous.columns() && rows == previous.rows()
        ? previous.cells() : Uniform(columns, rows).cells();
    const render::ModeQuantizer quantizer(modes[static_cast<std::size_t>(frame) % modes.size()]);
    const auto color = [&]() {
      return quantizer.Quantize({static_cast<std::uint8_t>(random.Next()),
          static_cast<std::uint8_t>(random.Next()), static_cast<std::uint8_t>(random.Next())});
    };
    if (frame % 11 != 3) {
      const std::size_t edits = frame % 17 == 0 ? cells.size() : 1u + random.Next() % 51u;
      for (std::size_t i = 0; i < edits; ++i) {
        auto& cell = cells[random.Next() % cells.size()];
        switch (random.Next() % 3) {
          case 0: cell.glyph = static_cast<char32_t>(0x20 + random.Next() % 95); break;
          case 1: cell.glyph = static_cast<char32_t>(0x2580 + random.Next() % 32); break;
          default: cell.glyph = static_cast<char32_t>(0x2800 + random.Next() % 256); break;
        }
        cell.foreground = color();
        cell.background = color();
      }
      cells.back().glyph = static_cast<char32_t>(0x2800 + (frame % 256));
    }
    auto current = render::TerminalFrame(columns, rows, std::move(cells));
    const bool force = frame % 29 == 0;
    const auto* prior = have_previous ? &previous : nullptr;
    const auto reference_plan = terminal::PlanDifferentialFrame(prior, current, force);
    const auto compact_plan = terminal::PlanDifferentialFrame(
        prior, current, force, terminal::DifferentialEncoding::Compact);
    const auto reference = terminal::SerializeDifferentialFrame(current, reference_plan);
    const auto compact = terminal::SerializeDifferentialFrame(current, compact_plan);
    const std::string full = std::string(terminal::kResetSgr) + terminal::kClearScreen +
        terminal::SerializeFullFrame(current).bytes;
    if (compact.bytes.size() != compact_plan.estimated_bytes ||
        reference.bytes.size() != reference_plan.estimated_bytes)
      throw std::runtime_error("emitter byte estimate differs from serialized corpus");
    output << "{\"sequence\":" << frame << ",\"columns\":" << columns << ",\"rows\":" << rows
           << ",\"physical_columns\":" << physical_columns << ",\"physical_rows\":" << physical_rows
           << ",\"force_full\":" << (force ? "true" : "false")
           << ",\"corruption_vt_hex\":\""
           << (force && have_previous ? Hex("\x1b[Hcorrupt\x1b[H") : "")
           << "\",\"full_vt_hex\":\"" << Hex(full)
           << "\",\"reference_delta_vt_hex\":\"" << Hex(reference.bytes)
           << "\",\"delta_vt_hex\":\"" << Hex(compact.bytes)
           << "\",\"changed_cells\":" << compact_plan.changed_cells
           << ",\"written_cells\":" << compact_plan.written_cells << ",\"cells\":[";
    bool first = true;
    for (const auto& cell : current.cells()) {
      if (!first) output << ',';
      first = false;
      output << '[' << static_cast<std::uint32_t>(cell.glyph) << ',';
      Color(output, cell.foreground);
      output << ',';
      Color(output, cell.background);
      output << ']';
    }
    output << "]}\n";
    previous = std::move(current);
  }
}
}  // namespace
int main(int argc, char** argv) {
  try {
    std::string path;
    int frames = 1000;
    for (int i = 1; i < argc; ++i) {
      const std::string_view option(argv[i]);
      if (option == "--help") {
        std::cout << "asciiomium_vt_corpus --output PATH [--frames 1..2000]\n";
        return 0;
      }
      if (i + 1 == argc) throw std::invalid_argument("missing corpus option value");
      const std::string_view value(argv[++i]);
      if (option == "--output") path = value;
      else if (option == "--frames") {
        const auto parsed = std::from_chars(value.data(), value.data() + value.size(), frames);
        if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() ||
            frames < 1 || frames > 2000) throw std::invalid_argument("invalid corpus frame count");
      } else throw std::invalid_argument("unknown corpus option");
    }
    if (path.empty()) throw std::invalid_argument("--output is required");
    std::ofstream output(path, std::ios::binary);
    if (!output) throw std::runtime_error("cannot create corpus");
    Run(output, frames);
    output.flush();
    if (!output) throw std::runtime_error("could not finish corpus");
    std::cout << "Wrote " << frames << " exact logical-cell/VT corpus records\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "VT corpus: " << error.what() << '\n';
    return 1;
  }
}
