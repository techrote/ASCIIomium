#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "geometry/viewport_transform.h"
#include "include/cef_browser.h"
#include "input/pointer_event.h"

namespace asciiomium::browser {

enum class CefPointerDispatchKind {
  Move,
  Click,
  Wheel,
};

struct CefPointerDispatch {
  CefPointerDispatchKind kind = CefPointerDispatchKind::Move;
  CefMouseEvent event{};
  asciiomium::input::PointerButton button =
      asciiomium::input::PointerButton::None;
  bool mouse_up = false;
  bool mouse_leave = false;
  int click_count = 1;
  int delta_x = 0;
  int delta_y = 0;
};

// Converts one canonical cell-granular pointer event through the authoritative
// #10 viewport transform. nullopt means the terminal cell is outside browser
// content (for example contain-mode letterbox space) or the event is invalid.
[[nodiscard]] std::optional<CefPointerDispatch> TranslatePointerEvent(
    const asciiomium::input::PointerEvent& input,
    const asciiomium::geometry::ViewportTransform& transform,
    int wheel_delta_per_notch);

struct PointerInputAdmission {
  asciiomium::geometry::ViewportSnapshot viewport;
  bool blocked_by_host = false;
};
// Resolve authority at the actual event, not once before a batch that can
// itself contain a geometry-changing host command. Host-covered cells block
// releases too: the caller drains CancelCapture outside instead of clicking
// browser content hidden behind the command/status row.
[[nodiscard]] PointerInputAdmission ResolvePointerAdmission(
    const asciiomium::input::PointerEvent& input,
    const std::function<asciiomium::geometry::ViewportSnapshot()>& current_viewport,
    bool command_active, bool overlay_visible);

[[nodiscard]] std::string DescribeCefPointerDispatch(
    const CefPointerDispatch& dispatch);

// Main-thread owner for capture and cell-granular multi-click recognition.
// Trusts only button presses actually admitted to CEF, never parser button
// state left over from a rejected letterbox/overlay press.
class CefPointerController {
 public:
  explicit CefPointerController(std::uint32_t double_click_milliseconds = 500) noexcept
      : double_click_milliseconds_(double_click_milliseconds) {}
  [[nodiscard]] std::optional<CefPointerDispatch> Translate(
      const asciiomium::input::PointerEvent& input,
      const asciiomium::geometry::ViewportSnapshot& viewport,
      int wheel_delta_per_notch,
      std::uint64_t monotonic_milliseconds) noexcept;
  // At most one leave and three releases, explicitly outside the browser.
  // Drain before command entry/suspension; never turn a held press into a click.
  [[nodiscard]] std::vector<CefPointerDispatch> CancelCapture();
  // Recover an up packet lost outside the terminal, but only when an admitted
  // current-geometry motion explicitly reports that no buttons remain down.
  // Call after host-overlay admission, before Translate; drain returned events.
  [[nodiscard]] std::vector<CefPointerDispatch> CancelCaptureIfReleased(
      const asciiomium::input::PointerEvent& input,
      const asciiomium::geometry::ViewportSnapshot& viewport);
  [[nodiscard]] asciiomium::input::PointerButtons captured_buttons() const noexcept {
    return captured_buttons_;
  }

 private:
  struct Press {
    int column = 0, row = 0, click_count = 1;
    std::uint64_t generation = 0;
    asciiomium::input::KeyModifiers modifiers = 0;
    bool click_eligible = false;
  };
  struct Click {
    asciiomium::input::PointerButton button = asciiomium::input::PointerButton::None;
    int column = 0, row = 0, count = 0;
    std::uint64_t generation = 0, released_at = 0;
    asciiomium::input::KeyModifiers modifiers = 0;
    bool valid = false;
  };
  std::uint32_t double_click_milliseconds_ = 500;
  asciiomium::input::PointerButtons captured_buttons_ = 0;
  asciiomium::input::KeyModifiers last_modifiers_ = 0;
  std::array<Press, 3> presses_{};
  Click last_click_{};
  std::uint64_t geometry_generation_ = 0;
  bool seen_geometry_ = false;
  bool hover_inside_ = false;
};

}  // namespace asciiomium::browser
