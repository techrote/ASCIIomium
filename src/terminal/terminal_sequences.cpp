#include "terminal/terminal_sequences.h"

#include <algorithm>
#include <charconv>

namespace asciiomium::terminal {
namespace {
void AppendNumber(std::string& output, unsigned value) {
  char digits[10];
  const auto result = std::to_chars(digits, digits + sizeof(digits), value);
  output.append(digits, result.ptr);
}
void AppendRgb(std::string& output, unsigned char red, unsigned char green,
               unsigned char blue, bool foreground) {
  output += foreground ? "\x1b[38;2;" : "\x1b[48;2;";
  AppendNumber(output, red);
  output.push_back(';');
  AppendNumber(output, green);
  output.push_back(';');
  AppendNumber(output, blue);
  output.push_back('m');
}
}  // namespace

std::string BuildAcquireSequence(bool use_alternate_screen, bool hide_cursor) {
  std::string sequence;
  if (use_alternate_screen) {
    sequence += kEnterAlternateScreen;
    sequence += kClearScreen;
    sequence += kCursorHome;
  }
  sequence += kResetSgr;
  if (hide_cursor) {
    sequence += kHideCursor;
  }
  return sequence;
}

std::string BuildRestoreSequence(bool used_alternate_screen,
                                 bool cursor_hidden) {
  std::string sequence(kResetSgr);
  if (cursor_hidden) {
    sequence += kShowCursor;
  }
  if (used_alternate_screen) {
    sequence += kLeaveAlternateScreen;
  }
  return sequence;
}

std::string BuildMouseTrackingEnableSequence(MouseTrackingMode mode) {
  switch (mode) {
    case MouseTrackingMode::Disabled:
      return {};
    case MouseTrackingMode::ButtonEvent:
      return std::string(kEnableButtonEventMouse) + kEnableSgrMouse;
    case MouseTrackingMode::AnyEvent:
      return std::string(kEnableAnyEventMouse) + kEnableSgrMouse;
  }
  return {};
}

std::string BuildMouseTrackingDisableSequence(MouseTrackingMode mode) {
  switch (mode) {
    case MouseTrackingMode::Disabled:
      return {};
    case MouseTrackingMode::ButtonEvent:
      return std::string(kDisableSgrMouse) + kDisableButtonEventMouse;
    case MouseTrackingMode::AnyEvent:
      return std::string(kDisableSgrMouse) + kDisableAnyEventMouse;
  }
  return {};
}

std::string BuildCursorPosition(int row, int column) {
  std::string output;
  AppendCursorPosition(output, row, column);
  return output;
}

std::string BuildRgbForeground(unsigned char red,
                               unsigned char green,
                               unsigned char blue) {
  std::string output;
  AppendRgbForeground(output, red, green, blue);
  return output;
}

std::string BuildRgbBackground(unsigned char red,
                               unsigned char green,
                               unsigned char blue) {
  std::string output;
  AppendRgbBackground(output, red, green, blue);
  return output;
}

std::string BuildIndexedForeground(unsigned char index) {
  std::string output;
  AppendIndexedForeground(output, index);
  return output;
}

std::string BuildIndexedBackground(unsigned char index) {
  std::string output;
  AppendIndexedBackground(output, index);
  return output;
}

void AppendCursorPosition(std::string& output, int row, int column) {
  output += "\x1b[";
  AppendNumber(output, static_cast<unsigned>(std::max(row, 1)));
  output.push_back(';');
  AppendNumber(output, static_cast<unsigned>(std::max(column, 1)));
  output.push_back('H');
}
void AppendRgbForeground(std::string& output, unsigned char red,
                         unsigned char green, unsigned char blue) {
  AppendRgb(output, red, green, blue, true);
}
void AppendRgbBackground(std::string& output, unsigned char red,
                         unsigned char green, unsigned char blue) {
  AppendRgb(output, red, green, blue, false);
}
void AppendIndexedForeground(std::string& output, unsigned char index) {
  output += "\x1b[38;5;";
  AppendNumber(output, index);
  output.push_back('m');
}
void AppendIndexedBackground(std::string& output, unsigned char index) {
  output += "\x1b[48;5;";
  AppendNumber(output, index);
  output.push_back('m');
}

}  // namespace asciiomium::terminal
