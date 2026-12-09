#include "terminal/differential_frame_emitter.h"

#include <algorithm>
#include <charconv>
#include <optional>
#include <stdexcept>

#include "terminal/full_frame_emitter.h"
#include "terminal/terminal_sequences.h"

namespace asciiomium::terminal {
namespace {

struct ColorState {
  std::optional<render::TerminalColor> foreground;
  std::optional<render::TerminalColor> background;
};

struct CursorState {
  int row = 0;
  int column = 0;
  bool known = false;
  bool wrap_pending = false;
};
struct CursorMove {
  char command = 'H';
  int amount = 0;
  std::size_t bytes = 0;
};

std::size_t Digits(unsigned value) noexcept {
  std::size_t count = 1;
  while (value >= 10) {
    value /= 10;
    ++count;
  }
  return count;
}

std::size_t ColorBytes(const render::TerminalColor& color) noexcept {
  if (color.is_indexed()) return 8u + Digits(color.index);
  return 10u + Digits(color.rgb.r) + Digits(color.rgb.g) + Digits(color.rgb.b);
}

std::size_t GlyphBytes(char32_t codepoint) {
  if (codepoint > 0x10FFFF || (codepoint >= 0xD800 && codepoint <= 0xDFFF)) {
    throw std::invalid_argument("terminal glyph is not a Unicode scalar value");
  }
  // Control characters are terminal commands, not single-cell glyphs. The
  // baseline renderer produces U+2580; rejecting controls protects this API
  // without pretending to implement arbitrary Unicode width measurement.
  if (codepoint < 0x20 || (codepoint >= 0x7F && codepoint <= 0x9F)) {
    throw std::invalid_argument("differential terminal glyph is a control character");
  }
  if (codepoint <= 0x7F) return 1;
  if (codepoint <= 0x7FF) return 2;
  if (codepoint <= 0xFFFF) return 3;
  return 4;
}

std::size_t CursorBytes(int row, int column) noexcept {
  if (row == 0 && column == 0) return 3;  // ESC [ H
  return 4u + Digits(static_cast<unsigned>(row + 1)) +
         Digits(static_cast<unsigned>(column + 1));
}

void ValidateCompactGlyph(char32_t codepoint) {
  const bool supported = (codepoint >= 0x20 && codepoint <= 0x7E) ||
      (codepoint >= 0xA0 && codepoint <= 0xFF && codepoint != 0xAD) ||
      (codepoint >= 0x2580 && codepoint <= 0x259F) ||
      (codepoint >= 0x2800 && codepoint <= 0x28FF);
  if (!supported)
    throw std::invalid_argument("compact VT requires a supported single-cell glyph family");
}

CursorMove ChooseCursorMove(const CursorState& cursor, int row, int column,
                            DifferentialEncoding encoding) noexcept {
  CursorMove move{'H', 0, CursorBytes(row, column)};
  if (encoding != DifferentialEncoding::Compact || !cursor.known) return move;
  if (row == cursor.row && column == cursor.column && !cursor.wrap_pending)
    return {'\0', 0, 0};
  const auto consider = [&](char command, int amount) {
    const std::size_t bytes = amount == 1 ? 3u :
        3u + Digits(static_cast<unsigned>(amount));
    if (bytes < move.bytes) move = {command, amount, bytes};
  };
  if (row == cursor.row) {
    consider('G', column + 1);
    if (column > cursor.column) consider('C', column - cursor.column);
    if (column < cursor.column) consider('D', cursor.column - column);
  } else if (column == 0) {
    // CNL/CPL explicitly reach column one without scrolling, also cancelling
    // pending right-margin wrap. No newline or implicit wrap is consumed.
    if (row > cursor.row) consider('E', row - cursor.row);
    else consider('F', cursor.row - row);
  }
  return move;
}

void AppendNumber(std::string& output, unsigned value) {
  char digits[10];
  const auto result = std::to_chars(digits, digits + sizeof(digits), value);
  output.append(digits, result.ptr);
}

void AppendCursorMove(std::string& output, const CursorMove& move,
                      int row, int column) {
  if (move.command == '\0') return;
  if (move.command == 'H') {
    if (row == 0 && column == 0) output += kCursorHome;
    else AppendCursorPosition(output, row + 1, column + 1);
  } else {
    output += "\x1b[";
    if (move.amount != 1) AppendNumber(output, static_cast<unsigned>(move.amount));
    output.push_back(move.command);
  }
}

void AfterRun(CursorState& cursor, int row, int end_column, int columns) noexcept {
  cursor = {row, std::min(end_column, columns - 1), true, end_column == columns};
}

std::size_t CellBytes(const render::TerminalCell& cell, ColorState* state,
                      DifferentialEncoding encoding) {
  std::size_t bytes = GlyphBytes(cell.glyph);
  const bool foreground = !state->foreground || *state->foreground != cell.foreground;
  const bool background = !state->background || *state->background != cell.background;
  if (foreground) {
    bytes += ColorBytes(cell.foreground);
    state->foreground = cell.foreground;
  }
  if (background) {
    bytes += ColorBytes(cell.background);
    state->background = cell.background;
  }
  // Joined SGR preserves explicit indexed/RGB parameters and saves two bytes.
  if (encoding == DifferentialEncoding::Compact && foreground && background) bytes -= 2;
  return bytes;
}

void AppendColor(std::string* output, const render::TerminalColor& color,
                 bool foreground) {
  if (color.is_indexed()) {
    if (foreground) AppendIndexedForeground(*output, color.index);
    else AppendIndexedBackground(*output, color.index);
  } else {
    const auto rgb = color.rgb;
    if (foreground) AppendRgbForeground(*output, rgb.r, rgb.g, rgb.b);
    else AppendRgbBackground(*output, rgb.r, rgb.g, rgb.b);
  }
}

void AppendColorParameters(std::string& output, const render::TerminalColor& color,
                           bool foreground) {
  if (color.is_indexed()) {
    output += foreground ? "38;5;" : "48;5;";
    AppendNumber(output, color.index);
  } else {
    output += foreground ? "38;2;" : "48;2;";
    AppendNumber(output, color.rgb.r);
    output.push_back(';');
    AppendNumber(output, color.rgb.g);
    output.push_back(';');
    AppendNumber(output, color.rgb.b);
  }
}

void AppendCell(const render::TerminalCell& cell, ColorState* state,
                DifferentialEmission* emission, DifferentialEncoding encoding) {
  (void)GlyphBytes(cell.glyph);
  const bool foreground = !state->foreground || *state->foreground != cell.foreground;
  const bool background = !state->background || *state->background != cell.background;
  if (encoding == DifferentialEncoding::Compact && foreground && background) {
    emission->bytes += "\x1b[";
    AppendColorParameters(emission->bytes, cell.foreground, true);
    emission->bytes.push_back(';');
    AppendColorParameters(emission->bytes, cell.background, false);
    emission->bytes.push_back('m');
    state->foreground = cell.foreground;
    state->background = cell.background;
    ++emission->sgr_update_count;
  } else {
    if (foreground) {
      AppendColor(&emission->bytes, cell.foreground, true);
      state->foreground = cell.foreground;
      ++emission->sgr_update_count;
    }
    if (background) {
      AppendColor(&emission->bytes, cell.background, false);
      state->background = cell.background;
      ++emission->sgr_update_count;
    }
  }
  AppendUtf8(emission->bytes, cell.glyph);
  ++emission->written_cells;
}

}  // namespace

DifferentialPlan PlanDifferentialFrame(const render::TerminalFrame* previous,
                                      const render::TerminalFrame& current,
                                      bool force_full,
                                      DifferentialEncoding encoding) {
  if (current.columns() <= 0 || current.rows() <= 0 || current.size() == 0) {
    throw std::invalid_argument("differential VT emitter requires a non-empty frame");
  }
  DifferentialPlan plan;
  if (encoding != DifferentialEncoding::Reference && encoding != DifferentialEncoding::Compact)
    throw std::invalid_argument("invalid differential encoding policy");
  plan.encoding = encoding;
  if (encoding == DifferentialEncoding::Compact) {
    // Validate even unchanged cells when changing encoding families.
    for (const auto& cell : current.cells()) ValidateCompactGlyph(cell.glyph);
  }
  plan.columns = current.columns();
  plan.rows = current.rows();
  const bool comparable = previous && previous->columns() == current.columns() &&
                          previous->rows() == current.rows();
  plan.full_reconstruction = force_full || !comparable;
  ColorState state;
  CursorState cursor;

  for (int row = 0; row < current.rows(); ++row) {
    int column = 0;
    while (column < current.columns()) {
      if (comparable && current.at(column, row) == previous->at(column, row)) {
        ++column;
        continue;
      }
      const int first = column;
      do {
        ++column;
      } while (column < current.columns() &&
               (!comparable || current.at(column, row) != previous->at(column, row)));
      plan.changed_cells += static_cast<std::size_t>(column - first);
      ++plan.changed_runs;
      if (plan.full_reconstruction) continue;

      int write_from = first;
      bool bridge = false;
      if (!plan.runs.empty() && plan.runs.back().row == row) {
        const auto& last = plan.runs.back();
        const int gap_start = last.first_column + last.cell_count;
        auto jump_state = state;
        const auto jump_bytes = ChooseCursorMove(cursor, row, first, encoding).bytes +
                                CellBytes(current.at(first, row), &jump_state, encoding);
        auto bridge_state = state;
        std::size_t bridge_bytes = 0;
        // Include the first changed cell: intervening colours can alter its
        // SGR cost. Stop once bridging cannot be cheaper, keeping work bounded.
        for (int gap = gap_start; gap <= first && bridge_bytes <= jump_bytes; ++gap) {
          bridge_bytes += CellBytes(current.at(gap, row), &bridge_state, encoding);
        }
        bridge = bridge_bytes <= jump_bytes;
        if (bridge) write_from = gap_start;
      }
      if (bridge) {
        plan.runs.back().cell_count = column - plan.runs.back().first_column;
      } else {
        plan.runs.push_back({row, first, column - first});
        plan.estimated_bytes += ChooseCursorMove(cursor, row, first, encoding).bytes;
      }
      for (int c = write_from; c < column; ++c) {
        plan.estimated_bytes += CellBytes(current.at(c, row), &state, encoding);
        ++plan.written_cells;
      }
      AfterRun(cursor, row, column, current.columns());
    }
    if (plan.full_reconstruction) {
      plan.runs.push_back({row, 0, current.columns()});
      plan.estimated_bytes += ChooseCursorMove(cursor, row, 0, encoding).bytes;
      for (int c = 0; c < current.columns(); ++c) {
        plan.estimated_bytes += CellBytes(current.at(c, row), &state, encoding);
        ++plan.written_cells;
      }
      AfterRun(cursor, row, current.columns(), current.columns());
    }
  }
  if (!plan.runs.empty()) {
    // Every nonempty payload leaves the cursor home and colours reset. No
    // cross-frame SGR assumptions survive beyond one plan/serialization pair.
    plan.estimated_bytes += 7;  // ESC [ H + ESC [ 0 m
    if (plan.full_reconstruction) plan.estimated_bytes += 8;  // reset + ED 2
  }
  return plan;
}

DifferentialEmission SerializeDifferentialFrame(const render::TerminalFrame& current,
                                                const DifferentialPlan& plan) {
  if (current.columns() <= 0 || current.rows() <= 0 ||
      current.columns() != plan.columns || current.rows() != plan.rows) {
    throw std::invalid_argument("differential plan/frame geometry mismatch");
  }
  DifferentialEmission emission;
  if (plan.encoding != DifferentialEncoding::Reference && plan.encoding != DifferentialEncoding::Compact)
    throw std::invalid_argument("invalid differential encoding policy");
  if (plan.runs.empty()) return emission;
  // A newly generated plan's exact byte estimate avoids repeated reallocations.
  // Bound the reservation by this frame, even for an accidentally corrupt plan.
  if (plan.estimated_bytes <= current.size() * 64u +
                                  static_cast<std::size_t>(current.rows()) * 32u + 16u) {
    emission.bytes.reserve(plan.estimated_bytes);
  }
  ColorState state;
  CursorState cursor;
  if (plan.full_reconstruction) {
    // ED uses the current background; reset first. This also removes unknown
    // inherited style state and erases cells outside a shrinking content grid.
    emission.bytes += kResetSgr;
    emission.bytes += kClearScreen;
    ++emission.sgr_update_count;
  }
  int prior_row = -1;
  int prior_end = 0;
  for (const auto& run : plan.runs) {
    if (run.row < 0 || run.row >= current.rows() || run.first_column < 0 ||
        run.cell_count <= 0 || run.first_column >= current.columns() ||
        run.cell_count > current.columns() - run.first_column ||
        run.row < prior_row || (run.row == prior_row && run.first_column < prior_end)) {
      throw std::invalid_argument("invalid differential cell run");
    }
    const auto move = ChooseCursorMove(cursor, run.row, run.first_column, plan.encoding);
    AppendCursorMove(emission.bytes, move, run.row, run.first_column);
    if (move.bytes != 0) ++emission.cursor_move_count;
    for (int c = run.first_column; c < run.first_column + run.cell_count; ++c) {
      const auto& cell = current.at(c, run.row);
      if (plan.encoding == DifferentialEncoding::Compact) ValidateCompactGlyph(cell.glyph);
      AppendCell(cell, &state, &emission, plan.encoding);
    }
    prior_row = run.row;
    prior_end = run.first_column + run.cell_count;
    AfterRun(cursor, run.row, prior_end, current.columns());
  }
  // CUP must precede any later printable byte after a right-margin write.
  emission.bytes += kCursorHome;
  emission.bytes += kResetSgr;
  ++emission.cursor_move_count;
  ++emission.sgr_update_count;
  return emission;
}

}  // namespace asciiomium::terminal
