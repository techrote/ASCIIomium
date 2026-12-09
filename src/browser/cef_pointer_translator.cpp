#include "browser/cef_pointer_translator.h"

#include <limits>
#include <sstream>

#include "include/internal/cef_types.h"

namespace asciiomium::browser {
namespace {

int CefModifiers(asciiomium::input::KeyModifiers modifiers,
                 asciiomium::input::PointerButtons buttons) {
  using namespace asciiomium::input;
  int flags = 0;
  if (HasModifier(modifiers, kModifierShift)) {
    flags |= EVENTFLAG_SHIFT_DOWN;
  }
  if (HasModifier(modifiers, kModifierControl)) {
    flags |= EVENTFLAG_CONTROL_DOWN;
  }
  if (HasModifier(modifiers, kModifierAlt)) {
    flags |= EVENTFLAG_ALT_DOWN;
  }
  if (HasPointerButton(buttons, kPointerButtonLeft)) {
    flags |= EVENTFLAG_LEFT_MOUSE_BUTTON;
  }
  if (HasPointerButton(buttons, kPointerButtonMiddle)) {
    flags |= EVENTFLAG_MIDDLE_MOUSE_BUTTON;
  }
  if (HasPointerButton(buttons, kPointerButtonRight)) {
    flags |= EVENTFLAG_RIGHT_MOUSE_BUTTON;
  }
  return flags;
}

bool SafeWheelScale(int logical, int scale, int* output) {
  if (scale <= 0 || output == nullptr) {
    return false;
  }
  const long long value =
      static_cast<long long>(logical) * static_cast<long long>(scale);
  if (value < std::numeric_limits<int>::min() ||
      value > std::numeric_limits<int>::max()) {
    return false;
  }
  *output = static_cast<int>(value);
  return true;
}

}  // namespace

namespace {
int ButtonIndex(asciiomium::input::PointerButton button) noexcept {
  using asciiomium::input::PointerButton;
  switch (button) {
    case PointerButton::Left: return 0;
    case PointerButton::Middle: return 1;
    case PointerButton::Right: return 2;
    case PointerButton::None: return -1;
  }
  return -1;
}
}  // namespace

std::optional<CefPointerDispatch> TranslatePointerEvent(
    const asciiomium::input::PointerEvent& input,
    const asciiomium::geometry::ViewportTransform& transform,
    int wheel_delta_per_notch) {
  using namespace asciiomium::input;

  const auto mapped =
      transform.TerminalCellToBrowser(input.column, input.row);
  if (!mapped.has_value()) {
    return std::nullopt;
  }

  CefPointerDispatch dispatch;
  dispatch.event.x = mapped->x;
  dispatch.event.y = mapped->y;
  dispatch.event.modifiers = CefModifiers(input.modifiers, input.buttons);

  switch (input.kind) {
    case PointerEventKind::Move:
      dispatch.kind = CefPointerDispatchKind::Move;
      dispatch.click_count = 0;
      return dispatch;

    case PointerEventKind::ButtonPress:
    case PointerEventKind::ButtonRelease:
      if (input.button == PointerButton::None) {
        return std::nullopt;
      }
      dispatch.kind = CefPointerDispatchKind::Click;
      dispatch.button = input.button;
      dispatch.mouse_up =
          input.kind == PointerEventKind::ButtonRelease;
      dispatch.click_count = 1;
      return dispatch;

    case PointerEventKind::Wheel:
      if (!SafeWheelScale(input.wheel_x, wheel_delta_per_notch,
                          &dispatch.delta_x) ||
          !SafeWheelScale(input.wheel_y, wheel_delta_per_notch,
                          &dispatch.delta_y)) {
        return std::nullopt;
      }
      dispatch.kind = CefPointerDispatchKind::Wheel;
      dispatch.click_count = 0;
      return dispatch;
  }

  return std::nullopt;
}


PointerInputAdmission ResolvePointerAdmission(
    const asciiomium::input::PointerEvent& input,
    const std::function<asciiomium::geometry::ViewportSnapshot()>& current_viewport,
    bool command_active, bool overlay_visible) {
  PointerInputAdmission result;
  result.viewport = current_viewport();
  result.blocked_by_host = command_active ||
      (overlay_visible && result.viewport.valid() &&
       input.row == result.viewport.transform->terminal_rows() - 1);
  return result;
}

std::optional<CefPointerDispatch> CefPointerController::Translate(
    const asciiomium::input::PointerEvent& input,
    const asciiomium::geometry::ViewportSnapshot& viewport,
    int wheel_delta_per_notch,
    std::uint64_t monotonic_milliseconds) noexcept {
  using namespace asciiomium::input;
  using asciiomium::geometry::BrowserPoint;
  const bool usable = viewport.valid() &&
      (!seen_geometry_ || viewport.generation >= geometry_generation_);
  if (usable && (!seen_geometry_ || viewport.generation != geometry_generation_)) {
    last_click_ = {};
    for (auto& press : presses_) press.click_eligible = false;
    geometry_generation_ = viewport.generation;
    seen_geometry_ = true;
  }
  last_modifiers_ = input.modifiers;
  const auto mapped = usable
      ? viewport.transform->TerminalCellToBrowser(input.column, input.row)
      : std::optional<BrowserPoint>{};
  const auto outside = [&] {
    return usable ? viewport.transform->ProjectTerminalCellToBrowser(
                        input.column, input.row).value_or(BrowserPoint{-1, -1})
                  : BrowserPoint{-1, -1};
  };
  CefPointerDispatch dispatch;
  const auto position = mapped.value_or(BrowserPoint{-1, -1});
  dispatch.event.x = position.x;
  dispatch.event.y = position.y;
  dispatch.click_count = 0;

  if (input.kind == PointerEventKind::ButtonRelease) {
    const auto index = ButtonIndex(input.button);
    const auto flag = PointerButtonFlag(input.button);
    if (index < 0 || !HasPointerButton(captured_buttons_, flag)) return std::nullopt;
    const auto press = presses_[static_cast<std::size_t>(index)];
    captured_buttons_ &= static_cast<PointerButtons>(~flag);
    presses_[static_cast<std::size_t>(index)] = {};
    if (!mapped) {
      const auto projected = outside();
      dispatch.event.x = projected.x;
      dispatch.event.y = projected.y;
    }
    dispatch.kind = CefPointerDispatchKind::Click;
    dispatch.button = input.button;
    dispatch.mouse_up = true;
    dispatch.click_count = press.click_count;
    dispatch.event.modifiers = CefModifiers(input.modifiers, captured_buttons_);
    hover_inside_ = mapped.has_value();
    last_click_ = {};
    if (mapped && press.click_eligible && captured_buttons_ == 0 &&
        input.column == press.column && input.row == press.row &&
        input.modifiers == press.modifiers && viewport.generation == press.generation) {
      last_click_ = Click{input.button, input.column, input.row, press.click_count,
                         viewport.generation, monotonic_milliseconds,
                         input.modifiers, true};
    }
    return dispatch;
  }

  if (input.kind == PointerEventKind::Move) {
    if (last_click_.valid && (input.column != last_click_.column ||
        input.row != last_click_.row || input.modifiers != last_click_.modifiers))
      last_click_ = {};
    for (auto& press : presses_)
      if (input.column != press.column || input.row != press.row)
        press.click_eligible = false;
    if (!mapped) {
      if (!captured_buttons_ && !hover_inside_) return std::nullopt;
      const auto projected = outside();
      dispatch.event.x = projected.x;
      dispatch.event.y = projected.y;
      dispatch.mouse_leave = !captured_buttons_ || !usable;
    }
    dispatch.kind = CefPointerDispatchKind::Move;
    dispatch.event.modifiers = CefModifiers(input.modifiers, captured_buttons_);
    hover_inside_ = mapped.has_value();
    return dispatch;
  }

  if (!mapped) {
    last_click_ = {};
    return std::nullopt;
  }
  if (input.kind == PointerEventKind::ButtonPress) {
    const auto index = ButtonIndex(input.button);
    const auto flag = PointerButtonFlag(input.button);
    if (index < 0 || HasPointerButton(captured_buttons_, flag)) return std::nullopt;
    int count = 1;
    if (captured_buttons_ == 0 && double_click_milliseconds_ != 0 &&
        last_click_.valid && last_click_.button == input.button &&
        last_click_.column == input.column && last_click_.row == input.row &&
        last_click_.generation == viewport.generation &&
        last_click_.modifiers == input.modifiers &&
        monotonic_milliseconds >= last_click_.released_at &&
        monotonic_milliseconds - last_click_.released_at <= double_click_milliseconds_ &&
        last_click_.count < 3) {
      count = last_click_.count + 1;
    }
    last_click_ = {};
    const bool lone_button = captured_buttons_ == 0;
    if (!lone_button) for (auto& press : presses_) press.click_eligible = false;
    captured_buttons_ |= flag;
    presses_[static_cast<std::size_t>(index)] = Press{
        input.column, input.row, count, viewport.generation, input.modifiers, lone_button};
    dispatch.kind = CefPointerDispatchKind::Click;
    dispatch.button = input.button;
    dispatch.click_count = count;
    dispatch.event.modifiers = CefModifiers(input.modifiers, captured_buttons_);
    hover_inside_ = true;
    return dispatch;
  }
  if (input.kind == PointerEventKind::Wheel) {
    last_click_ = {};
    if (!SafeWheelScale(input.wheel_x, wheel_delta_per_notch, &dispatch.delta_x) ||
        !SafeWheelScale(input.wheel_y, wheel_delta_per_notch, &dispatch.delta_y))
      return std::nullopt;
    dispatch.kind = CefPointerDispatchKind::Wheel;
    dispatch.event.modifiers = CefModifiers(input.modifiers, captured_buttons_);
    return dispatch;
  }
  return std::nullopt;
}

std::vector<CefPointerDispatch> CefPointerController::CancelCaptureIfReleased(
    const asciiomium::input::PointerEvent& input,
    const asciiomium::geometry::ViewportSnapshot& viewport) {
  using namespace asciiomium::input;
  if (!captured_buttons_ || input.kind != PointerEventKind::Move ||
      input.button != PointerButton::None || input.buttons != kPointerButtonNone ||
      !viewport.valid() ||
      (seen_geometry_ && viewport.generation < geometry_generation_) ||
      !viewport.transform->TerminalCellToBrowser(input.column, input.row)) {
    return {};
  }
  last_modifiers_ = input.modifiers;
  return CancelCapture();
}

std::vector<CefPointerDispatch> CefPointerController::CancelCapture() {
  std::vector<CefPointerDispatch> result;
  if (captured_buttons_ || hover_inside_) {
    // Allocate the fixed maximum before changing authority; allocation failure
    // must not silently discard captured-button state.
    result.reserve(4);
    CefPointerDispatch leave;
    leave.kind = CefPointerDispatchKind::Move;
    leave.event.x = leave.event.y = -1;
    leave.event.modifiers = CefModifiers(last_modifiers_, captured_buttons_);
    leave.mouse_leave = true;
    leave.click_count = 0;
    result.push_back(leave);
    for (const auto button : {asciiomium::input::PointerButton::Left,
                              asciiomium::input::PointerButton::Middle,
                              asciiomium::input::PointerButton::Right}) {
      const auto flag = asciiomium::input::PointerButtonFlag(button);
      if (!asciiomium::input::HasPointerButton(captured_buttons_, flag)) continue;
      captured_buttons_ &= static_cast<asciiomium::input::PointerButtons>(~flag);
      CefPointerDispatch release;
      release.kind = CefPointerDispatchKind::Click;
      release.event.x = release.event.y = -1;
      release.event.modifiers = CefModifiers(last_modifiers_, captured_buttons_);
      release.button = button;
      release.mouse_up = true;
      release.click_count = presses_[static_cast<std::size_t>(ButtonIndex(button))].click_count;
      result.push_back(release);
    }
  }
  captured_buttons_ = 0;
  presses_ = {};
  last_click_ = {};
  hover_inside_ = false;
  return result;
}

std::string DescribeCefPointerDispatch(
    const CefPointerDispatch& dispatch) {
  std::ostringstream out;
  switch (dispatch.kind) {
    case CefPointerDispatchKind::Move:
      out << (dispatch.mouse_leave ? "mouse-leave" : "mouse-move");
      break;
    case CefPointerDispatchKind::Click:
      out << "mouse-click "
          << asciiomium::input::PointerButtonName(dispatch.button)
          << (dispatch.mouse_up ? " up" : " down")
          << " count=" << dispatch.click_count;
      break;
    case CefPointerDispatchKind::Wheel:
      out << "mouse-wheel delta=" << dispatch.delta_x << ','
          << dispatch.delta_y;
      break;
  }
  out << " xy=" << dispatch.event.x << ',' << dispatch.event.y
      << " modifiers=" << dispatch.event.modifiers;
  return out.str();
}

}  // namespace asciiomium::browser
