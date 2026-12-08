#include "browser/browser_commands.h"
#include "browser/bounded_text.h"

#include <algorithm>
#include <cctype>

namespace asciiomium::browser {
namespace {
std::string Lower(std::string_view text) {
  std::string result(text);
  std::transform(result.begin(), result.end(), result.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return result;
}

void AppendUtf8(std::string& out, char32_t cp) {
  if (cp < 0x20 || cp == 0x7f || cp > 0x10ffff ||
      (cp >= 0xd800 && cp <= 0xdfff)) return;
  if (cp <= 0x7f) out += static_cast<char>(cp);
  else if (cp <= 0x7ff) {
    out += static_cast<char>(0xc0 | (cp >> 6));
    out += static_cast<char>(0x80 | (cp & 63));
  } else if (cp <= 0xffff) {
    out += static_cast<char>(0xe0 | (cp >> 12));
    out += static_cast<char>(0x80 | ((cp >> 6) & 63));
    out += static_cast<char>(0x80 | (cp & 63));
  } else {
    out += static_cast<char>(0xf0 | (cp >> 18));
    out += static_cast<char>(0x80 | ((cp >> 12) & 63));
    out += static_cast<char>(0x80 | ((cp >> 6) & 63));
    out += static_cast<char>(0x80 | (cp & 63));
  }
}
}  // namespace

namespace {
std::size_t PreviousScalar(std::string_view text, std::size_t cursor) {
  if (cursor == 0) return 0;
  --cursor;
  while (cursor > 0 && (static_cast<unsigned char>(text[cursor]) & 0xc0) == 0x80) --cursor;
  return cursor;
}

std::size_t NextScalar(std::string_view text, std::size_t cursor) {
  if (cursor >= text.size()) return text.size();
  ++cursor;
  while (cursor < text.size() && (static_cast<unsigned char>(text[cursor]) & 0xc0) == 0x80) ++cursor;
  return cursor;
}
}  // namespace

bool IsAllowedNavigation(std::string_view url) {
  if (url.empty() || url.size() > 8192) return false;
  for (const unsigned char c : url) {
    if (c <= 0x20 || c == 0x7f || c == '\\') return false;
  }
  const auto colon = url.find(':');
  if (colon == std::string_view::npos) return false;
  const auto scheme = Lower(url.substr(0, colon));
  if (scheme == "about") return url.substr(colon + 1) == "blank";
  if (scheme == "file") return url.substr(colon + 1).starts_with("///");
  if (scheme != "http" && scheme != "https") return false;
  const auto rest = url.substr(colon + 1);
  return rest.starts_with("//") && rest.size() > 2 &&
         rest[2] != '/' && rest[2] != '?' && rest[2] != '#';
}

bool IsAllowedNavigationUtf16(std::u16string_view url) {
  if (url.size() > 8192) return false;
  const auto converted = BoundedUtf16Text(url, 8192);
  return !converted.truncated && IsAllowedNavigation(converted.text);
}

std::string DiagnosticOrigin(std::string_view url, bool complete) {
  // A clipped authority can hide a later '@' and turn credentials into what
  // looks like a host. Only complete input is eligible for origin extraction.
  if (!complete) return "[redacted]";
  const auto separator = url.find("://");
  if (separator == std::string_view::npos) return "[redacted]";
  const auto scheme = Lower(url.substr(0, separator));
  if (scheme != "http" && scheme != "https") return scheme == "file" ? "file://[local]" : "[redacted]";
  auto authority = url.substr(separator + 3);
  authority = authority.substr(0, authority.find_first_of("/?#\\"));
  const auto at = authority.rfind('@');
  if (at != std::string_view::npos) authority.remove_prefix(at + 1);
  return scheme + "://" + TerminalSafeText(authority, 256);
}

std::string TerminalSafeText(std::string_view text, std::size_t maximum) {
  std::string result;
  for (const unsigned char c : text) {
    if (result.size() >= maximum) break;
    result += c >= 0x20 && c < 0x7f ? static_cast<char>(c) : '?';
  }
  return result;
}

BrowserCommand BrowserCommands::Parse(std::string_view text) {
  while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
  while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
  if (text == "back") return {BrowserAction::Back, {}, {}};
  if (text == "forward") return {BrowserAction::Forward, {}, {}};
  if (text == "reload") return {BrowserAction::Reload, {}, {}};
  if (text == "hard-reload") return {BrowserAction::HardReload, {}, {}};
  if (text == "stop") return {BrowserAction::Stop, {}, {}};
  if (text == "status") return {BrowserAction::Status, {}, {}};
  if (text == "repaint") return {BrowserAction::Repaint, {}, {}};
  if (text == "quit") return {BrowserAction::Quit, {}, {}};
  if (text == "help") return {BrowserAction::Help, {}, {}};
  if (text == "find-next") return {BrowserAction::FindNext, {}, {}};
  if (text == "find-prev") return {BrowserAction::FindPrevious, {}, {}};
  if (text == "find-clear") return {BrowserAction::FindClear, {}, {}};
  if (text == "zoom-in") return {BrowserAction::ZoomIn, {}, {}};
  if (text == "zoom-out") return {BrowserAction::ZoomOut, {}, {}};
  if (text == "zoom-reset") return {BrowserAction::ZoomReset, {}, {}};
  if (text == "copy") return {BrowserAction::Copy, {}, {}};
  if (text == "cut") return {BrowserAction::Cut, {}, {}};
  if (text == "paste") return {BrowserAction::Paste, {}, {}};
  if (text == "select-all") return {BrowserAction::SelectAll, {}, {}};
  if (text == "undo") return {BrowserAction::Undo, {}, {}};
  if (text == "redo") return {BrowserAction::Redo, {}, {}};
  if (text == "perf") return {BrowserAction::Diagnostics, {}, {}};
  if (text == "render" || text.starts_with("render ")) {
    text.remove_prefix(6);
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    if (text.size() > kMaximumBytes ||
        std::any_of(text.begin(), text.end(), [](unsigned char c) {
          return c < 0x20 || c == 0x7f;
        })) {
      return {BrowserAction::None, {}, "Render settings contain invalid or excessive text."};
    }
    return {BrowserAction::RenderSettings, std::string(text), {}};
  }
  if (text == "find" || text.starts_with("find ")) {
    text.remove_prefix(4);
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    if (text.empty() || text.size() > kMaximumFindBytes ||
        std::any_of(text.begin(), text.end(), [](unsigned char c) {
          return c < 0x20 || c == 0x7f;
        })) {
      return {BrowserAction::None, {}, "Find requires 1..512 bytes of text."};
    }
    return {BrowserAction::Find, std::string(text), {}};
  }
  if (text.starts_with("open ")) {
    text.remove_prefix(5);
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    if (IsAllowedNavigation(text)) return {BrowserAction::Open, std::string(text), {}};
    return {BrowserAction::None, {}, "Open requires http://, https://, file:/// or about:blank"};
  }
  return {BrowserAction::None, {}, "Unknown command. Type help; see --help for the complete command list."};
}

bool BrowserCommands::Handle(const input::KeyboardEvent& event,
                             BrowserCommand* command) {
  using namespace input;
  *command = {};
  const bool chord = event.kind == KeyboardEventKind::Key &&
      event.key == KeyCode::Character &&
      HasModifier(event.modifiers, kModifierControl) &&
      HasModifier(event.modifiers, kModifierAlt);
  if (chord && (event.codepoint == U'q' || event.codepoint == U'Q')) {
    *command = {BrowserAction::Quit, {}, {}};
    return true;
  }
  if (chord && (event.codepoint == U'o' || event.codepoint == U'O')) {
    active_ = !active_;
    ClearEditor();
    return true;
  }
  if (!active_) return false;
  if (event.key == KeyCode::Escape) {
    active_ = false;
    ClearEditor();
  } else if (event.key == KeyCode::Enter) {
    *command = Parse(text_);
    if (command->error.empty() && command->action != BrowserAction::None) Remember();
    active_ = false;
    ClearEditor();
  } else if (event.key == KeyCode::Backspace && cursor_ > 0) {
    const auto previous = PreviousScalar(text_, cursor_);
    text_.erase(previous, cursor_ - previous);
    cursor_ = previous;
  } else if (event.key == KeyCode::Delete && cursor_ < text_.size()) {
    text_.erase(cursor_, NextScalar(text_, cursor_) - cursor_);
  } else if (event.key == KeyCode::ArrowLeft) {
    cursor_ = PreviousScalar(text_, cursor_);
  } else if (event.key == KeyCode::ArrowRight) {
    cursor_ = NextScalar(text_, cursor_);
  } else if (event.key == KeyCode::Home) {
    cursor_ = 0;
  } else if (event.key == KeyCode::End) {
    cursor_ = text_.size();
  } else if (event.key == KeyCode::ArrowUp) {
    Recall(true);
  } else if (event.key == KeyCode::ArrowDown) {
    Recall(false);
  } else if (event.kind == KeyboardEventKind::Key && event.key == KeyCode::Character &&
             HasModifier(event.modifiers, kModifierControl) && !HasModifier(event.modifiers, kModifierAlt)) {
    switch (event.codepoint) {
      case U'a': case U'A': cursor_ = 0; break;
      case U'e': case U'E': cursor_ = text_.size(); break;
      case U'u': case U'U': text_.erase(0, cursor_); cursor_ = 0; break;
      case U'k': case U'K': text_.erase(cursor_); break;
      case U'w': case U'W': {
        auto first = cursor_;
        while (first > 0 && text_[first - 1] == ' ') --first;
        while (first > 0 && text_[first - 1] != ' ') first = PreviousScalar(text_, first);
        text_.erase(first, cursor_ - first);
        cursor_ = first;
        break;
      }
      default: break;
    }
  } else if (event.kind == KeyboardEventKind::Text &&
             !HasModifier(event.modifiers, kModifierControl) &&
             !HasModifier(event.modifiers, kModifierAlt)) {
    std::string encoded;
    AppendUtf8(encoded, event.codepoint);
    if (text_.size() + encoded.size() <= kMaximumBytes) {
      text_.insert(cursor_, encoded);
      cursor_ += encoded.size();
    }
  }
  return true;
}

void BrowserCommands::ClearEditor() {
  text_.clear();
  cursor_ = 0;
  history_index_ = history_.size();
  draft_.clear();
}

void BrowserCommands::Remember() {
  if (text_.empty() || (!history_.empty() && history_.back() == text_)) return;
  if (history_.size() == kMaximumHistoryEntries) history_.erase(history_.begin());
  history_.push_back(text_);
}

void BrowserCommands::Recall(bool previous) {
  if (previous) {
    if (history_index_ == 0) return;
    if (history_index_ == history_.size()) draft_ = text_;
    text_ = history_[--history_index_];
  } else {
    if (history_index_ == history_.size()) return;
    ++history_index_;
    text_ = history_index_ == history_.size() ? draft_ : history_[history_index_];
  }
  cursor_ = text_.size();
}

std::string BrowserCommands::DisplayText(std::size_t maximum_cells) const {
  if (maximum_cells == 0) return {};
  std::string visible;
  visible.reserve(text_.size() + 1);
  std::size_t cursor_cell = 0;
  for (std::size_t i = 0; i < text_.size(); i = NextScalar(text_, i)) {
    if (i == cursor_) cursor_cell = visible.size();
    const auto ch = static_cast<unsigned char>(text_[i]);
    visible += ch >= 0x20 && ch < 0x7f ? static_cast<char>(ch) : '?';
  }
  if (cursor_ == text_.size()) cursor_cell = visible.size();
  visible.insert(cursor_cell, 1, '|');
  if (visible.size() <= maximum_cells) return visible;
  if (maximum_cells == 1) return "|";
  const auto start = cursor_cell < maximum_cells ? 0 : cursor_cell - maximum_cells + 1;
  auto result = visible.substr(start, maximum_cells);
  if (start > 0 && cursor_cell != start) result.front() = '<';
  if (start + maximum_cells < visible.size() && cursor_cell != start + maximum_cells - 1)
    result.back() = '>';
  return result;
}
}  // namespace asciiomium::browser
