#pragma once

#include <array>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <ostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include "browser/browser_commands.h"
#include "browser/cef_key_translator.h"
#include "browser/cef_pointer_translator.h"
#include "browser/osr_client.h"
#include "include/cef_app.h"
#include "input/vt_input_parser.h"

namespace asciiomium::browser::qualification {

// Loopback fixture-only scalar ledger. Never exports selected/entered text;
// the browser's visual pixel pipeline never consumes these observations.
enum InteractionField : std::size_t {
  Ready, Moves, Downs, Ups, Clicks, DoubleClicks, SelectedWord, Target,
  X, Y, Buttons, FrameReady, FrameFocused, FrameSelectAll, FrameValue,
  FrameInputs, FrameTrustedInputs, FrameUndo, FrameRedo, Untrusted, FieldCount,
};
using InteractionState = std::array<int, FieldCount>;
inline constexpr std::array<std::string_view, FieldCount> kInteractionKeys{
    "r=", "m=", "d=", "u=", "c=", "dc=", "s=", "t=", "x=", "y=", "b=",
    "fr=", "ff=", "fs=", "fv=", "fi=", "ft=", "fu=", "fd=", "ut="};

inline bool ReadInteractionState(std::string_view text, InteractionState& output) {
  if (text.size() > 1024 || !text.starts_with("I003:")) return false;
  text.remove_prefix(5);
  InteractionState next{};
  for (std::size_t i = 0; i < kInteractionKeys.size(); ++i) {
    if (!text.starts_with(kInteractionKeys[i])) return false;
    text.remove_prefix(kInteractionKeys[i].size());
    const auto delimiter = text.find(';');
    if ((i + 1 == kInteractionKeys.size()) != (delimiter == std::string_view::npos)) return false;
    const auto value = text.substr(0, delimiter);
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), next[i]);
    if (value.empty() || parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() ||
        next[i] < ((i == X || i == Y) ? -32768 : 0) || next[i] > 60000) return false;
    if (delimiter != std::string_view::npos) text.remove_prefix(delimiter + 1);
  }
  output = next;
  return true;
}

struct InteractionMapping {
  int columns = 0, rows = 0;
  double cell_aspect = 0;
  int column = 0, row = 0, expected_x = 0, expected_y = 0, observed_x = 0, observed_y = 0;
  std::uint64_t geometry_generation = 0;
  bool matched = false;
};

struct InteractionEvidence {
  std::array<InteractionMapping, 4> mappings{};
  InteractionState last_observed{}, editing_observed{};
  std::uint64_t pointer_events = 0, keyboard_events = 0;
  std::uint64_t source_generation_before = 0, source_generation_after = 0;
  int mappings_verified = 0, repeated_navigation_cycles = 0;
  bool ready = false, outside_release = false, capture_cancelled = false;
  bool lost_release_recovered = false;
  bool double_click_selection = false, focused_frame_selection = false;
  bool focused_frame_typing = false, focused_frame_undo = false, focused_frame_redo = false;
  bool input_rejected_after_close = false;

  void WriteJson(std::ostream& out) const {
    const auto yes = [](bool value) { return value ? "true" : "false"; };
    out << "{\"ready\":" << yes(ready)
        << ",\"outside_release\":" << yes(outside_release)
        << ",\"capture_cancelled\":" << yes(capture_cancelled)
        << ",\"lost_release_recovered\":" << yes(lost_release_recovered)
        << ",\"double_click_selection\":" << yes(double_click_selection)
        << ",\"focused_frame_selection\":" << yes(focused_frame_selection)
        << ",\"focused_frame_typing\":" << yes(focused_frame_typing)
        << ",\"focused_frame_undo\":" << yes(focused_frame_undo)
        << ",\"focused_frame_redo\":" << yes(focused_frame_redo)
        << ",\"input_rejected_after_close\":" << yes(input_rejected_after_close)
        << ",\"mappings_verified\":" << mappings_verified
        << ",\"repeated_navigation_cycles\":" << repeated_navigation_cycles
        << ",\"pointer_events\":" << pointer_events
        << ",\"keyboard_events\":" << keyboard_events
        << ",\"source_generation_before\":" << source_generation_before
        << ",\"source_generation_after\":" << source_generation_after
        << ",\"mappings\":[";
    for (std::size_t i = 0; i < mappings.size(); ++i) {
      const auto& value = mappings[i];
      if (i) out << ',';
      out << "{\"columns\":" << value.columns << ",\"rows\":" << value.rows
          << ",\"cell_aspect\":" << value.cell_aspect
          << ",\"column\":" << value.column << ",\"row\":" << value.row
          << ",\"expected_x\":" << value.expected_x << ",\"expected_y\":" << value.expected_y
          << ",\"observed_x\":" << value.observed_x << ",\"observed_y\":" << value.observed_y
          << ",\"geometry_generation\":" << value.geometry_generation
          << ",\"matched\":" << yes(value.matched) << '}';
    }
    const auto ledger = [&](const char* name, const InteractionState& values) {
      out << ",\"" << name << "\":{";
      for (std::size_t i = 0; i < kInteractionKeys.size(); ++i) {
        if (i) out << ',';
        out << '"' << kInteractionKeys[i].substr(0, kInteractionKeys[i].size() - 1)
            << "\":" << values[i];
      }
      out << '}';
    };
    out << ']';
    ledger("editing_observed", editing_observed);
    ledger("last_observed", last_observed);
    out << '}';
  }
};

class InteractionProbe {
 public:
  InteractionProbe(CefRefPtr<OsrClient> client, std::shared_ptr<SourceFrameStore> frames,
                   std::string origin, InteractionEvidence& evidence)
      : client_(std::move(client)), frames_(std::move(frames)),
        origin_(std::move(origin)), evidence_(evidence) {}

  void Run() {
    Wait([&] { return Read() && state_[Ready] == 1 && client_->load_complete() &&
                     frames_->SnapshotState().view_generation > 0; }, "interaction fixture did not become ready");
    evidence_.ready = true;
    evidence_.source_generation_before = frames_->SnapshotState().view_generation;
    const std::array<geometry::ViewportConfig, 4> configurations{
        geometry::ViewportConfig{80, 40, 0, 640, 360, 0.5, geometry::FitMode::Contain},
        geometry::ViewportConfig{81, 23, 0, 640, 360, 0.61, geometry::FitMode::Contain},
        geometry::ViewportConfig{103, 37, 0, 640, 360, 0.37, geometry::FitMode::Contain},
        geometry::ViewportConfig{127, 43, 0, 640, 360, 0.73, geometry::FitMode::Stretch}};
    for (std::size_t i = 0; i < configurations.size(); ++i) {
      viewport_ = geometry_.Publish(geometry::ViewportTransform::Create(configurations[i])).snapshot;
      const auto cell = Hover(64, 40, 1);
      const auto expected = viewport_.transform->TerminalCellToBrowser(cell.column, cell.row);
      Check(expected.has_value(), "known mapping target was rejected");
      auto& mapped = evidence_.mappings[i];
      mapped = {configurations[i].terminal_columns, configurations[i].terminal_rows,
                configurations[i].cell_aspect, cell.column, cell.row, expected->x, expected->y,
                state_[X], state_[Y], viewport_.generation,
                state_[X] == expected->x && state_[Y] == expected->y};
      Check(mapped.matched, "trusted DOM pointer coordinate differs from viewport projection");
      ++evidence_.mappings_verified;
    }

    // An admitted down followed by a release in actual contain letterbox space.
    // The next trusted DOM move must show no held button and no target click.
    viewport_ = geometry_.Publish(geometry::ViewportTransform::Create(configurations[0])).snapshot;
    auto cell = Hover(64, 40, 1);
    const int clicks_before = state_[Clicks], downs_before = state_[Downs];
    Mouse(0, cell, false);
    Wait([&] { return Read() && state_[Downs] == downs_before + 1 && state_[Buttons] == 1; },
         "button down not acknowledged");
    const geometry::TerminalPoint letterbox{cell.column, 0};
    const auto projected = viewport_.transform->ProjectTerminalCellToBrowser(letterbox.column, letterbox.row);
    Check(projected && projected->y < 0 &&
              !viewport_.transform->TerminalCellToBrowser(letterbox.column, letterbox.row),
          "outside-release test did not select actual letterbox space");
    Mouse(32, letterbox, false);
    Mouse(0, letterbox, true);
    cell = Hover(64, 40, 1);
    evidence_.outside_release = state_[Clicks] == clicks_before && state_[Buttons] == 0 &&
                               pointers_.captured_buttons() == 0;
    Check(evidence_.outside_release, "outside release created a click or left a button held");

    const int cancellation_downs = state_[Downs];
    Mouse(0, cell, false);
    Wait([&] { return Read() && state_[Downs] == cancellation_downs + 1; },
         "cancel test press not acknowledged");
    for (const auto& dispatch : pointers_.CancelCapture()) Send(dispatch);
    // Late physical up still traverses the real parser and must be ignored
    // because admitted CEF capture has already been explicitly drained.
    Mouse(0, cell, true, false);
    cell = Hover(64, 40, 1);
    evidence_.capture_cancelled = state_[Clicks] == clicks_before && state_[Buttons] == 0 &&
                                 pointers_.captured_buttons() == 0;
    Check(evidence_.capture_cancelled, "capture cancellation produced an unintended click");
    Mouse(0, cell, false); Mouse(0, cell, true);
    Wait([&] { return Read() && state_[Clicks] == clicks_before + 1; },
         "normal click did not recover after capture cancellation");

    // Deliberately omit a terminal up packet. A later admitted SGR no-button
    // hover is explicit physical-state evidence; production recovery must
    // release outside, then resume hover and allow the next normal click.
    const int lost_downs = state_[Downs], lost_clicks = state_[Clicks];
    Mouse(0, cell, false);
    Wait([&] { return Read() && state_[Downs] == lost_downs + 1; },
         "lost-release test press not acknowledged");
    cell = Hover(64, 40, 1);
    Check(state_[Clicks] == lost_clicks && state_[Buttons] == 0 &&
              pointers_.captured_buttons() == 0,
          "explicit no-button recovery created a click or retained capture");
    Mouse(0, cell, false); Mouse(0, cell, true);
    Wait([&] { return Read() && state_[Clicks] == lost_clicks + 1; },
         "normal click did not recover after a lost release packet");
    evidence_.lost_release_recovered = true;

    viewport_ = geometry_.Publish(geometry::ViewportTransform::Create(configurations[1])).snapshot;
    cell = Hover(64, 110, 2);
    Mouse(0, cell, false); Mouse(0, cell, true);
    Mouse(0, cell, false); Mouse(0, cell, true);
    Wait([&] { return Read() && state_[DoubleClicks] == 1 && state_[SelectedWord] == 1; },
         "native double-click did not select the expected whole word");
    evidence_.double_click_selection = true;

    // This input lives in a genuine child frame. Pointer focus, command-row
    // editing and keyboard text all use production native input APIs.
    const auto child = viewport_.transform->BrowserPixelToTerminal(64, 200);
    Check(child.has_value(), "child-frame target cannot be mapped");
    Mouse(35, *child, false); Mouse(0, *child, false); Mouse(0, *child, true);
    Wait([&] { return Read() && state_[FrameFocused] == 1 && state_[FrameValue] == 1; },
         "native pointer did not focus the child-frame editor");
    Command("select-all");
    Wait([&] { return Read() && state_[FrameSelectAll] == 1; },
         "focused-frame select-all did not select its seed value");
    evidence_.focused_frame_selection = true;
    const auto keys = parser_.Feed("Z");
    Check(keys.size() == 1 && !keys.front().is_pointer(), "native typing fixture parser mismatch");
    const auto translated = TranslateKeyboardEvent(keys.front().event);
    evidence_.keyboard_events += client_->SendKeyEvents(translated);
    Wait([&] { return Read() && state_[FrameValue] == 2 && state_[FrameInputs] >= 1 &&
                     state_[FrameTrustedInputs] == state_[FrameInputs]; },
         "trusted native typing did not replace selected child-frame value");
    evidence_.focused_frame_typing = true;
    Command("undo");
    Wait([&] { return Read() && state_[FrameValue] == 1 && state_[FrameUndo] == 1; },
         "focused-frame undo did not restore original value");
    evidence_.focused_frame_undo = true;
    Command("redo");
    Wait([&] { return Read() && state_[FrameValue] == 2 && state_[FrameRedo] == 1; },
         "focused-frame redo did not restore typed value");
    evidence_.focused_frame_redo = true;
    Check(state_[Untrusted] == 0 && state_[FrameTrustedInputs] == state_[FrameInputs],
          "fixture observed untrusted synthetic DOM input");
    evidence_.editing_observed = state_;

    // Real navigation and fresh document state, without injected DOM resets.
    for (int i = 0; i < 3; ++i) {
      Command("open " + origin_ + "/b");
      Wait([&] { return client_->load_complete() && !client_->Status().loading &&
                       client_->MainTitle().starts_with("PAGE:b:"); }, "repeated navigation away failed");
      const auto url = origin_ + "/interaction.html?cycle=" + std::to_string(i);
      Command("open " + url);
      Wait([&] { return Read() && state_[Ready] == 1 && state_[FrameValue] == 1 &&
                       client_->load_complete() && !client_->Status().loading && client_->Status().url == url; },
           "repeated navigation did not recover a fresh interaction fixture");
      ++evidence_.repeated_navigation_cycles;
    }
    evidence_.source_generation_after = frames_->SnapshotState().view_generation;
    Check(evidence_.source_generation_after > evidence_.source_generation_before,
          "interaction did not produce newer source paints");
    for (const auto& dispatch : pointers_.CancelCapture()) Send(dispatch);
    client_->CloseBrowser();
    CefPointerDispatch late_pointer;
    const bool pointer_rejected = !client_->SendPointerEvent(late_pointer);
    const bool key_rejected = client_->SendKeyEvents(translated) == 0;
    const bool resize_rejected = !client_->Resize(800, 450);
    const bool command_rejected = !client_->Navigate(BrowserCommands::Parse("reload"));
    const bool script_rejected = !client_->ExecuteMainFrameJavaScript("void 0");
    evidence_.input_rejected_after_close = pointer_rejected && key_rejected && resize_rejected &&
                                          command_rejected && script_rejected;
    Check(evidence_.input_rejected_after_close, "new browser work was admitted after close request");
  }

 private:
  using Clock = std::chrono::steady_clock;
  static void Check(bool condition, const char* message) { if (!condition) throw std::runtime_error(message); }
  bool Read() {
    if (!ReadInteractionState(client_->MainTitle(), state_)) return false;
    evidence_.last_observed = state_;
    return true;
  }
  void Wait(const std::function<bool()>& condition, const char* message) {
    const auto deadline = Clock::now() + std::chrono::seconds(12);
    while (Clock::now() < deadline) {
      CefDoMessageLoopWork();
      Check(!client_->callback_failed(), "interaction callback failed");
      if (condition()) return;
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    throw std::runtime_error(message);
  }
  void Send(const CefPointerDispatch& dispatch) {
    Check(client_->SendPointerEvent(dispatch), "native pointer dispatch rejected");
    ++evidence_.pointer_events;
  }
  void Mouse(int code, geometry::TerminalPoint cell, bool up, bool admitted = true) {
    const auto bytes = "\x1b[<" + std::to_string(code) + ";" + std::to_string(cell.column + 1) +
                       ";" + std::to_string(cell.row + 1) + (up ? "m" : "M");
    const auto decoded = parser_.Feed(bytes);
    Check(decoded.size() == 1 && decoded.front().is_pointer(),
          "SGR input fixture did not decode exactly one pointer");
    const auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(
        Clock::now().time_since_epoch()).count();
    for (const auto& recovered : pointers_.CancelCaptureIfReleased(decoded.front().pointer, viewport_))
      Send(recovered);
    const auto dispatch = pointers_.Translate(decoded.front().pointer, viewport_, 120,
                                              static_cast<std::uint64_t>(milliseconds));
    Check(dispatch.has_value() == admitted, "pointer admission differed from declared fixture expectation");
    if (dispatch) Send(*dispatch);
  }
  geometry::TerminalPoint Hover(int x, int y, int target) {
    const auto cell = viewport_.transform->BrowserPixelToTerminal(x, y);
    Check(cell.has_value(), "hover target has no terminal cell");
    const auto expected = viewport_.transform->TerminalCellToBrowser(cell->column, cell->row);
    Check(expected.has_value(), "hover cell was not admitted by the exact transform");
    Read();
    const int before = state_[Moves];
    auto next = Clock::now();
    bool alternate = true;
    Wait([&] {
      if (Read() && state_[Moves] > before && state_[Target] == target &&
          state_[X] == expected->x && state_[Y] == expected->y && state_[Buttons] == 0) return true;
      if (Clock::now() >= next) {
        auto destination = *cell;
        if (alternate && destination.column + 1 < viewport_.transform->terminal_columns()) ++destination.column;
        Mouse(35, destination, false);
        alternate = !alternate;
        next = Clock::now() + std::chrono::milliseconds(100);
      }
      return false;
    }, "trusted pointer did not acknowledge the mapped hover target");
    return *cell;
  }
  void Command(std::string_view text) {
    const auto decoded = parser_.Feed("\x1b\x0f" + std::string(text) + "\r");
    int actions = 0;
    for (const auto& event : decoded) {
      Check(!event.is_pointer(), "command fixture unexpectedly decoded a pointer");
      BrowserCommand command;
      Check(commands_.Handle(event.event, &command), "command fixture bypassed the command row");
      Check(command.error.empty(), "command fixture parse failed");
      if (command.action != BrowserAction::None) {
        Check(client_->Navigate(command), "native browser command rejected");
        ++actions;
      }
    }
    Check(actions == 1 && !commands_.active(), "command did not execute exactly once");
  }
  CefRefPtr<OsrClient> client_;
  std::shared_ptr<SourceFrameStore> frames_;
  std::string origin_;
  InteractionEvidence& evidence_;
  InteractionState state_{};
  geometry::ViewportState geometry_;
  geometry::ViewportSnapshot viewport_;
  input::VtInputParser parser_;
  BrowserCommands commands_;
  CefPointerController pointers_;
};

}  // namespace asciiomium::browser::qualification
