#include "browser/browser_commands.h"
#include "input/vt_input_parser.h"

#include <iostream>
#include <stdexcept>

using namespace asciiomium::browser;
using namespace asciiomium::input;

void Require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}

int main() {
  try {
    BrowserCommands commands;
    VtInputParser parser;
    BrowserCommand command;
    auto feed = [&](std::string_view bytes) {
      bool consumed = false;
      for (const auto& event : parser.Feed(bytes)) {
        Require(!event.is_pointer(), "unexpected pointer in key test");
        consumed = commands.Handle(event.event, &command);
      }
      return consumed;
    };
    Require(!feed("x"), "page text must pass through");
    Require(!feed("\x03"), "Ctrl+C must pass through");
    Require(!feed("\x01"), "Ctrl+A must pass through");
    Require(feed("\x1b\x0f") && commands.active(), "Ctrl+Alt+O opens commands");
    Require(feed("open https://example.com/path?token=secret"), "command consumes text");
    Require(feed("\r") && command.action == BrowserAction::Open &&
            command.argument == "https://example.com/path?token=secret", "command URL preserved for navigation");
    Require(!commands.active(), "Enter dismisses overlay");
    Require(DiagnosticOrigin(command.argument) == "https://example.com", "report drops path/query");
    Require(DiagnosticOrigin("https://user:password@host.test:8443/a#token") ==
            "https://host.test:8443", "report drops credentials and fragment");
    Require(DiagnosticOrigin("file:///C:/private/secret.html") == "file://[local]", "local path redacted");
    Require(TerminalSafeText("a\x1b[2J\r\nb") == "a?[2J??b", "untrusted UI cannot inject VT");
    Require(!IsAllowedNavigation("javascript:alert(1)"), "javascript navigation blocked");
    Require(!IsAllowedNavigation("shell:AppsFolder"), "external protocol blocked");
    Require(!IsAllowedNavigation("https://a.test/\nsecret"), "control characters blocked");
    Require(!IsAllowedNavigation("https://a\\b"), "ambiguous slash blocked");
    Require(IsAllowedNavigation("https://example.com") && IsAllowedNavigation("file:///C:/a.html") &&
            IsAllowedNavigation("about:blank"), "supported URLs allowed");
    for (const auto* text : {"back", "forward", "reload", "hard-reload", "stop", "status", "repaint", "quit"})
      Require(BrowserCommands::Parse(text).action != BrowserAction::None, "command missing");
    Require(!BrowserCommands::Parse("open javascript:alert(1)").error.empty(), "bad open explained");
    Require(!BrowserCommands::Parse("wat").error.empty(), "unknown command explained");
    for (const auto* text : {"help", "find-next", "find-prev", "find-clear",
                             "zoom-in", "zoom-out", "zoom-reset", "copy", "cut", "paste", "select-all", "undo", "redo", "render", "perf"})
      Require(BrowserCommands::Parse(text).action != BrowserAction::None, "new browser command missing");
    Require(BrowserCommands::Parse("render glyph ui").action == BrowserAction::RenderSettings &&
            BrowserCommands::Parse("render glyph ui").argument == "glyph ui", "render settings remain host-owned");
    Require(BrowserCommands::Parse("perf").action == BrowserAction::Diagnostics, "perf remains host-owned");
    Require(!BrowserCommands::Parse("render glyph\nui").error.empty(), "render setting controls rejected");
    Require(BrowserCommands::Parse("find  Solid surfaces ").argument == "Solid surfaces", "find query trimmed");
    Require(!BrowserCommands::Parse("find").error.empty(), "empty find rejected");
    Require(!BrowserCommands::Parse("find " + std::string(513, 'x')).error.empty(), "oversized find rejected");
    Require(!BrowserCommands::Parse("find abc\nxyz").error.empty(), "control in find rejected");
    Require(feed("\x1b\x0f") && commands.active(), "find command row");
    Require(feed("find Solid surfaces") && feed("\r") && command.action == BrowserAction::Find &&
            command.argument == "Solid surfaces", "find query via real VT");
    Require(!commands.active(), "find submit dismisses command row");
    Require(feed("\x1b\x0f") && feed("zoom-in") && feed("\r") &&
            command.action == BrowserAction::ZoomIn, "zoom command via real VT");
    feed("\x1b\x0f");
    feed("find abc");
    feed("\x1b[D");
    feed("\xc3\xa9");
    Require(commands.text() == "find ab\xc3\xa9" "c" && commands.cursor_byte() == 9,
            "UTF-8 inserts at the selected scalar boundary");
    Require(commands.DisplayText(40) == "find ab?|c", "command display uses one safe cell per Unicode scalar");
    feed("\x1b[D"); feed("\x1b[3~");
    Require(commands.text() == "find abc" && commands.cursor_byte() == 7,
            "Delete removes the whole next Unicode scalar");
    feed("\x1b[H"); feed("\x1b[3~");
    Require(commands.text() == "ind abc", "Home and Delete edit at the beginning");
    feed("f"); feed("\x1b[F"); feed("\x17");
    Require(commands.text() == "find " && commands.cursor_byte() == 5,
            "Ctrl+W removes the previous word in command mode");
    feed("target"); feed("\r");
    Require(command.action == BrowserAction::Find && command.argument == "target", "edited command reaches parser intact");
    feed("\x1b\x0f"); feed("unsubmitted"); feed("\x1b[A");
    Require(commands.text() == "find target", "Up recalls the last successful command");
    feed("\x1b[B");
    Require(commands.text() == "unsubmitted", "Down restores the current unsent draft");
    feed("\x15");
    Require(commands.text().empty() && commands.cursor_byte() == 0, "Ctrl+U clears before command cursor");
    feed("find \xf0\x9f\x98\x80 tail");
    for (std::size_t width = 1; width < 16; ++width) {
      const auto visible = commands.DisplayText(width);
      Require(visible.size() <= width && visible.find('|') != std::string::npos,
              "narrow command view preserves a visible cursor");
      for (const unsigned char ch : visible)
        Require(ch >= 0x20 && ch < 0x7f, "command overlay emits safe single-width cells");
    }
    Require(commands.DisplayText(0).empty(), "zero-width command display is empty");
    feed("\x01"); feed("\x0b");
    Require(commands.text().empty(), "Ctrl+A and Ctrl+K edit only the command line");
    Require(parser.Feed("\x1b").empty(), "lone Escape waits for disambiguation");
    for (const auto& event : parser.FlushPending()) commands.Handle(event.event, &command);
    Require(!commands.active() && commands.text().empty(), "Escape cancels without saving unfinished command");
    Require(!feed("\x01"), "Ctrl+A returns to page after command cancellation");
    for (int i = 0; i < 24; ++i) {
      feed("\x1b\x0f"); feed("find term-" + std::to_string(i)); feed("\r");
    }
    feed("\x1b\x0f");
    for (int i = 0; i < 30; ++i) feed("\x1b[A");
    Require(commands.text() == "find term-8", "session history retains only the most recent 16 commands");
    feed("\x1b\x0f");
    feed("\x1b\x0f");
    feed("\xc3\xa9");
    feed("\x7f");
    Require(commands.text().empty(), "backspace removes complete UTF-8 codepoint");
    feed(std::string(5000, 'x'));
    Require(commands.text().size() == BrowserCommands::kMaximumBytes, "command memory bounded");
    feed("\x1b\x11");
    Require(command.action == BrowserAction::Quit, "quit works inside command mode");
    std::cout << "browser_commands: pass (real VT parser, shortcuts, bounds, URL/log policy)\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
