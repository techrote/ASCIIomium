#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "input/keyboard_event.h"

namespace asciiomium::browser {

enum class BrowserAction {
  None, Open, Back, Forward, Reload, HardReload, Stop, Status, Repaint, Quit,
  Help, Find, FindNext, FindPrevious, FindClear, ZoomIn, ZoomOut, ZoomReset,
  Copy, Cut, Paste, SelectAll, Undo, Redo, RenderSettings, Diagnostics,
};

struct BrowserCommand {
  BrowserAction action = BrowserAction::None;
  std::string argument;
  std::string error;
};

// Only explicit browser command mode consumes ordinary text. Page shortcuts
// continue through the existing VT parser/CEF translator unchanged.
class BrowserCommands {
 public:
  static constexpr std::size_t kMaximumBytes = 2048;
  static constexpr std::size_t kMaximumFindBytes = 512;
  static constexpr std::size_t kMaximumHistoryEntries = 16;
  bool Handle(const input::KeyboardEvent& event, BrowserCommand* command);
  [[nodiscard]] bool active() const noexcept { return active_; }
  [[nodiscard]] const std::string& text() const noexcept { return text_; }
  [[nodiscard]] std::size_t cursor_byte() const noexcept { return cursor_; }
  // Bounded printable-ASCII editor view with a visible '|' cursor. Non-ASCII
  // scalars become one '?'; submitted command text remains exact UTF-8.
  [[nodiscard]] std::string DisplayText(std::size_t maximum_cells) const;
  [[nodiscard]] static BrowserCommand Parse(std::string_view text);

 private:
  void ClearEditor();
  void Recall(bool previous);
  void Remember();
  bool active_ = false;
  std::string text_;
  std::size_t cursor_ = 0;
  // Session-local only. Never serialized into reports, profiles or settings.
  std::vector<std::string> history_;
  std::size_t history_index_ = 0;
  std::string draft_;
};

// Browser policy and diagnostics helpers. Reports retain only an origin, never
// URL credentials/path/query/fragment or page titles. UI text is ASCII-only so
// untrusted titles/URLs cannot inject VT, bidi controls or wide glyphs.
[[nodiscard]] bool IsAllowedNavigation(std::string_view url);
// CEF-native inputs are bounded before conversion and are never accepted by
// validating a truncated prefix.
[[nodiscard]] bool IsAllowedNavigationUtf16(std::u16string_view url);
[[nodiscard]] std::string DiagnosticOrigin(std::string_view url,
                                           bool complete = true);
[[nodiscard]] std::string TerminalSafeText(std::string_view text,
                                         std::size_t maximum = 2048);

}  // namespace asciiomium::browser
