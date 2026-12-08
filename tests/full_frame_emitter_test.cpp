#include <iostream>
#include <limits>
#include <locale>
#include <optional>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "render/render_types.h"
#include "terminal/full_frame_emitter.h"
#include "terminal/terminal_sequences.h"

namespace {

int failures = 0;

void Require(bool condition, const char* message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
  }
}

asciiomium::render::TerminalColor Rgb(unsigned r, unsigned g, unsigned b) {
  return asciiomium::render::TerminalColor::Rgb(
      {static_cast<std::uint8_t>(r), static_cast<std::uint8_t>(g),
       static_cast<std::uint8_t>(b)});
}

asciiomium::render::TerminalColor Indexed(unsigned index,
                                          unsigned r,
                                          unsigned g,
                                          unsigned b) {
  return asciiomium::render::TerminalColor::Indexed(
      static_cast<std::uint8_t>(index),
      {static_cast<std::uint8_t>(r), static_cast<std::uint8_t>(g),
       static_cast<std::uint8_t>(b)});
}

void TestUtf8() {
  using asciiomium::terminal::EncodeUtf8;
  Require(EncodeUtf8(U'A') == "A", "ASCII UTF-8");
  Require(EncodeUtf8(U'\u2580') == "\xE2\x96\x80", "half-block UTF-8");
  Require(EncodeUtf8(U'\U0001F600') == "\xF0\x9F\x98\x80",
          "four-byte UTF-8");

  bool surrogate_threw = false;
  try {
    (void)EncodeUtf8(static_cast<char32_t>(0xD800));
  } catch (const std::invalid_argument&) {
    surrogate_threw = true;
  }
  Require(surrogate_threw, "surrogate rejected");

  bool range_threw = false;
  try {
    (void)EncodeUtf8(static_cast<char32_t>(0x110000));
  } catch (const std::invalid_argument&) {
    range_threw = true;
  }
  Require(range_threw, "out-of-range Unicode rejected");
}

void TestSingleRowGoldenAndStateCompression() {
  using asciiomium::render::TerminalCell;
  using asciiomium::render::TerminalFrame;
  using asciiomium::terminal::SerializeFullFrame;

  const auto foreground = Indexed(9, 255, 0, 0);
  const auto background = Rgb(1, 2, 3);
  const TerminalFrame frame(
      2, 1,
      std::vector<TerminalCell>{{U'\u2580', foreground, background},
                                {U'A', foreground, background}});

  const auto emission = SerializeFullFrame(frame);
  const std::string expected =
      std::string("\x1b[H") + "\x1b[38;5;9m" + "\x1b[48;2;1;2;3m" +
      "\xE2\x96\x80" + "A" + "\x1b[H" + "\x1b[0m";

  Require(emission.bytes == expected, "single-row exact VT bytes");
  Require(emission.cell_count == 2, "single-row cell count");
  Require(emission.cursor_move_count == 2,
          "single-row start/end cursor positioning");
  Require(emission.sgr_update_count == 3,
          "unchanged colours suppress redundant SGR");
  Require(emission.bytes.find('\n') == std::string::npos,
          "emitter never uses newline wrapping");
  Require(emission.bytes.find('\r') == std::string::npos,
          "emitter never uses carriage-return wrapping");
}

void TestRowsTransitionsAndLastColumnSafety() {
  using asciiomium::render::TerminalCell;
  using asciiomium::render::TerminalFrame;
  using asciiomium::terminal::SerializeFullFrame;

  const auto black = Rgb(0, 0, 0);
  const auto red = Indexed(9, 255, 0, 0);
  const auto green = Indexed(10, 0, 255, 0);
  const TerminalFrame frame(
      2, 2,
      std::vector<TerminalCell>{{U'A', red, black}, {U'B', red, black},
                                {U'C', green, black}, {U'D', green, black}});

  const auto emission = SerializeFullFrame(frame);
  Require(emission.bytes.find("\x1b[2;1H") != std::string::npos,
          "second row explicitly positioned");
  Require(emission.bytes.ends_with(std::string("D") +
                                   asciiomium::terminal::kCursorHome +
                                   asciiomium::terminal::kResetSgr),
          "final-column glyph followed immediately by cursor motion then reset");
  Require(emission.cursor_move_count == 3,
          "two rows plus final cursor home");
  Require(emission.sgr_update_count == 4,
          "foreground transition only updates changed SGR state");
}

void TestDebugEscaping() {
  const std::string raw = std::string("\x1b[H") + "\xE2\x96\x80";
  Require(asciiomium::terminal::EscapeVtForDebug(raw) ==
              "<ESC>[H\\xE2\\x96\\x80",
          "debug escape representation");
}

void TestRepresentative160x50ByteCount() {
  using asciiomium::render::TerminalCell;
  using asciiomium::render::TerminalFrame;
  using asciiomium::terminal::SerializeFullFrame;

  constexpr int columns = 160;
  constexpr int rows = 50;
  std::vector<TerminalCell> cells;
  cells.reserve(columns * rows);
  const auto foreground = Rgb(255, 255, 255);
  const auto background = Rgb(0, 0, 0);
  for (int i = 0; i < columns * rows; ++i) {
    cells.push_back({U'\u2580', foreground, background});
  }

  const TerminalFrame frame(columns, rows, std::move(cells));
  const auto emission = SerializeFullFrame(frame);
  Require(emission.cell_count == 8000, "160x50 cell count");
  Require(emission.bytes.size() > 24000 && emission.bytes.size() < 26000,
          "160x50 uniform full frame stays near 24 KiB");
  Require(emission.sgr_update_count == 3,
          "uniform 160x50 frame has two colour SGR updates plus reset");
  std::cout << "160x50 uniform full-frame bytes: " << emission.bytes.size()
            << '\n';
}

// Independent stream-formatted historical protocol, deliberately not built
// from the optimized sequence helpers.
std::string HistoricalStreamReference(const asciiomium::render::TerminalFrame& frame) {
  using asciiomium::render::TerminalColor;
  std::ostringstream output;
  std::optional<TerminalColor> foreground, background;
  const auto color = [&](const TerminalColor& value, bool front) {
    output << "\x1b[" << (front ? 38 : 48);
    if (value.is_indexed()) output << ";5;" << static_cast<unsigned>(value.index);
    else output << ";2;" << static_cast<unsigned>(value.rgb.r) << ';'
                << static_cast<unsigned>(value.rgb.g) << ';'
                << static_cast<unsigned>(value.rgb.b);
    output << 'm';
  };
  for (int row = 0; row < frame.rows(); ++row) {
    if (row == 0) output << "\x1b[H";
    else output << "\x1b[" << row + 1 << ";1H";
    for (int column = 0; column < frame.columns(); ++column) {
      const auto& cell = frame.at(column, row);
      if (!foreground || *foreground != cell.foreground) {
        color(cell.foreground, true);
        foreground = cell.foreground;
      }
      if (!background || *background != cell.background) {
        color(cell.background, false);
        background = cell.background;
      }
      output << asciiomium::terminal::EncodeUtf8(cell.glyph);
    }
  }
  output << "\x1b[H\x1b[0m";
  return output.str();
}

void TestExactLegacySequenceBytes() {
  using namespace asciiomium::terminal;
  using namespace asciiomium::render;
  std::mt19937 random(0x003B17u);
  constexpr char32_t glyphs[]{U' ', U'A', U'\u00E9', U'\u2580', U'\u259A', U'\u28FF'};
  for (int trial = 0; trial < 100; ++trial) {
    const int columns = 1 + static_cast<int>(random() % 65);
    const int rows = 1 + static_cast<int>(random() % 30);
    std::vector<TerminalCell> cells;
    const auto next_color = [&]() {
      const Rgb8 rgb{static_cast<std::uint8_t>(random()),
                     static_cast<std::uint8_t>(random()),
                     static_cast<std::uint8_t>(random())};
      return random() % 2 ? TerminalColor::Rgb(rgb)
                          : TerminalColor::Indexed(static_cast<std::uint8_t>(random()), rgb);
    };
    for (int i = 0; i < columns * rows; ++i)
      cells.push_back({glyphs[random() % std::size(glyphs)], next_color(), next_color()});
    const TerminalFrame frame(columns, rows, std::move(cells));
    Require(SerializeFullFrame(frame).bytes == HistoricalStreamReference(frame),
            "optimized complete frame is byte-identical to historical stream protocol");
  }
  for (unsigned value = 0; value <= 255; ++value) {
    const auto byte = static_cast<unsigned char>(value);
    std::ostringstream foreground, background, indexed_front, indexed_back;
    foreground << "\x1b[38;2;" << value << ";17;" << 255 - value << 'm';
    background << "\x1b[48;2;" << value << ";17;" << 255 - value << 'm';
    indexed_front << "\x1b[38;5;" << value << 'm';
    indexed_back << "\x1b[48;5;" << value << 'm';
    Require(BuildRgbForeground(byte, 17, static_cast<unsigned char>(255 - value)) == foreground.str(),
            "RGB foreground retains all byte values");
    Require(BuildRgbBackground(byte, 17, static_cast<unsigned char>(255 - value)) == background.str(),
            "RGB background retains all byte values");
    Require(BuildIndexedForeground(byte) == indexed_front.str() &&
                BuildIndexedBackground(byte) == indexed_back.str(),
            "all 256 indexed colours retain exact bytes");
  }
  Require(BuildCursorPosition(std::numeric_limits<int>::min(), -7) == "\x1b[1;1H",
          "cursor coordinates retain lower-bound clamping");
  Require(BuildCursorPosition(std::numeric_limits<int>::max(), 1234) == "\x1b[2147483647;1234H",
          "cursor coordinate formatter retains maximum integer");
  struct Grouped : std::numpunct<char> {
    char do_thousands_sep() const override { return ','; }
    std::string do_grouping() const override { return "\3"; }
  };
  const auto previous_locale = std::locale();
  std::locale::global(std::locale(previous_locale, new Grouped));
  const auto locale_bytes = BuildCursorPosition(1000, 2000);
  std::locale::global(previous_locale);
  Require(locale_bytes == "\x1b[1000;2000H", "VT numbers cannot inherit locale separators");
}
}  // namespace

int main() {
  TestUtf8();
  TestSingleRowGoldenAndStateCompression();
  TestRowsTransitionsAndLastColumnSafety();
  TestDebugEscaping();
  TestRepresentative160x50ByteCount();
  TestExactLegacySequenceBytes();

  if (failures != 0) {
    std::cerr << failures << " full-frame emitter assertion(s) failed\n";
    return 1;
  }

  std::cout << "full-frame VT emitter tests passed\n";
  return 0;
}
