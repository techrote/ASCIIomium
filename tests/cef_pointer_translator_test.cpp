#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <iostream>
#include <limits>

#include "browser/cef_pointer_translator.h"
#include "browser/browser_commands.h"
#include "geometry/viewport_transform.h"
#include "include/internal/cef_types.h"
#include "input/pointer_event.h"
#include "input/vt_input_parser.h"

namespace {

int failures = 0;

void Require(bool condition, const char* message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
  }
}

asciiomium::geometry::ViewportTransform MakeStretch(int columns = 4) {
  asciiomium::geometry::ViewportConfig config;
  config.terminal_columns = columns;
  config.terminal_rows = 2;
  config.browser_width = 400;
  config.browser_height = 200;
  config.fit_mode = asciiomium::geometry::FitMode::Stretch;
  return asciiomium::geometry::ViewportTransform::Create(config);
}

void TestClickAndModifiers() {
  using namespace asciiomium::input;
  PointerEvent pointer;
  pointer.kind = PointerEventKind::ButtonPress;
  pointer.button = PointerButton::Left;
  pointer.column = 0;
  pointer.row = 0;
  pointer.modifiers = kModifierShift | kModifierControl;
  pointer.buttons = kPointerButtonLeft;

  const auto dispatch = asciiomium::browser::TranslatePointerEvent(
      pointer, MakeStretch(), 120);
  Require(dispatch.has_value(), "left press translates");
  if (!dispatch.has_value()) return;

  Require(dispatch->kind ==
              asciiomium::browser::CefPointerDispatchKind::Click,
          "left press becomes CEF click dispatch");
  Require(dispatch->button == PointerButton::Left && !dispatch->mouse_up,
          "left press preserves button/down state");
  Require(dispatch->event.x == 50 && dispatch->event.y == 50,
          "cell centre maps through authoritative transform");
  Require((dispatch->event.modifiers & EVENTFLAG_SHIFT_DOWN) != 0 &&
              (dispatch->event.modifiers & EVENTFLAG_CONTROL_DOWN) != 0 &&
              (dispatch->event.modifiers & EVENTFLAG_LEFT_MOUSE_BUTTON) != 0,
          "CEF modifiers include keyboard and pressed-button state");

  pointer.kind = PointerEventKind::ButtonRelease;
  pointer.buttons = kPointerButtonNone;
  const auto release = asciiomium::browser::TranslatePointerEvent(
      pointer, MakeStretch(), 120);
  Require(release.has_value() && release->mouse_up,
          "left release becomes mouse-up dispatch");
  if (release.has_value()) {
    Require((release->event.modifiers & EVENTFLAG_LEFT_MOUSE_BUTTON) == 0,
            "released button is absent from CEF modifier state");
  }
}

void TestMoveAndWheel() {
  using namespace asciiomium::input;
  PointerEvent move;
  move.kind = PointerEventKind::Move;
  move.button = PointerButton::Right;
  move.column = 3;
  move.row = 1;
  move.buttons = kPointerButtonRight;
  move.modifiers = kModifierAlt;

  const auto move_dispatch = asciiomium::browser::TranslatePointerEvent(
      move, MakeStretch(), 120);
  Require(move_dispatch.has_value() &&
              move_dispatch->kind ==
                  asciiomium::browser::CefPointerDispatchKind::Move,
          "motion translates to CEF mouse move");
  if (move_dispatch.has_value()) {
    Require(move_dispatch->event.x == 350 &&
                move_dispatch->event.y == 150,
            "motion maps final terminal cell centre");
    Require((move_dispatch->event.modifiers &
             EVENTFLAG_RIGHT_MOUSE_BUTTON) != 0 &&
                (move_dispatch->event.modifiers & EVENTFLAG_ALT_DOWN) != 0,
            "motion carries button and Alt flags");
  }

  PointerEvent wheel;
  wheel.kind = PointerEventKind::Wheel;
  wheel.column = 1;
  wheel.row = 1;
  wheel.wheel_y = -1;
  wheel.wheel_x = 1;
  const auto wheel_dispatch = asciiomium::browser::TranslatePointerEvent(
      wheel, MakeStretch(), 120);
  Require(wheel_dispatch.has_value() &&
              wheel_dispatch->kind ==
                  asciiomium::browser::CefPointerDispatchKind::Wheel,
          "wheel translates to CEF wheel dispatch");
  if (wheel_dispatch.has_value()) {
    Require(wheel_dispatch->delta_x == 120 &&
                wheel_dispatch->delta_y == -120,
            "logical wheel notches use configured CEF scale");
  }
}

void TestLetterboxAndResizeMapping() {
  using namespace asciiomium::input;
  asciiomium::geometry::ViewportConfig config;
  config.terminal_columns = 80;
  config.terminal_rows = 40;
  config.browser_width = 1600;
  config.browser_height = 900;
  config.cell_aspect = 0.5;
  config.fit_mode = asciiomium::geometry::FitMode::Contain;
  const auto contained =
      asciiomium::geometry::ViewportTransform::Create(config);

  PointerEvent pointer;
  pointer.kind = PointerEventKind::Move;
  pointer.column = 40;
  pointer.row = 8;
  Require(!asciiomium::browser::TranslatePointerEvent(
               pointer, contained, 120)
               .has_value(),
          "letterbox cell is rejected rather than fabricated");

  pointer.row = 9;
  Require(asciiomium::browser::TranslatePointerEvent(
              pointer, contained, 120)
              .has_value(),
          "first clickable contain row maps to browser");

  pointer.column = 0;
  pointer.row = 0;
  const auto before = asciiomium::browser::TranslatePointerEvent(
      pointer, MakeStretch(4), 120);
  const auto after = asciiomium::browser::TranslatePointerEvent(
      pointer, MakeStretch(8), 120);
  Require(before.has_value() && after.has_value() &&
              before->event.x == 50 && after->event.x == 25,
          "pointer mapping follows the supplied post-resize transform");
}

void TestOddCornerAndCentreMapping() {
  using namespace asciiomium::input;
  asciiomium::geometry::ViewportConfig config;
  config.terminal_columns = 5;
  config.terminal_rows = 3;
  config.browser_width = 501;
  config.browser_height = 301;
  config.fit_mode = asciiomium::geometry::FitMode::Stretch;
  const auto transform =
      asciiomium::geometry::ViewportTransform::Create(config);

  struct Case {
    int column;
    int row;
    int expected_x;
    int expected_y;
    const char* message;
  };
  const Case cases[] = {
      {0, 0, 50, 50, "odd top-left"},
      {4, 0, 450, 50, "odd top-right"},
      {0, 2, 50, 250, "odd bottom-left"},
      {4, 2, 450, 250, "odd bottom-right"},
      {2, 1, 250, 150, "odd centre"},
  };

  for (const auto& test : cases) {
    PointerEvent pointer;
    pointer.kind = PointerEventKind::Move;
    pointer.column = test.column;
    pointer.row = test.row;
    const auto dispatch = asciiomium::browser::TranslatePointerEvent(
        pointer, transform, 120);
    Require(dispatch.has_value(), test.message);
    if (dispatch.has_value()) {
      Require(dispatch->event.x == test.expected_x &&
                  dispatch->event.y == test.expected_y,
              test.message);
    }
  }
}

void TestInvalidTranslation() {
  using namespace asciiomium::input;
  PointerEvent click;
  click.kind = PointerEventKind::ButtonPress;
  click.button = PointerButton::None;
  click.column = 0;
  click.row = 0;
  Require(!asciiomium::browser::TranslatePointerEvent(
               click, MakeStretch(), 120)
               .has_value(),
          "button event without button is rejected");

  PointerEvent wheel;
  wheel.kind = PointerEventKind::Wheel;
  wheel.column = 0;
  wheel.row = 0;
  wheel.wheel_y = 1;
  Require(!asciiomium::browser::TranslatePointerEvent(
               wheel, MakeStretch(), 0)
               .has_value(),
          "non-positive wheel scale is rejected");
}


void TestAdmittedCaptureAndOutsideRelease() {
  using namespace asciiomium::input;
  using namespace asciiomium::browser;
  asciiomium::geometry::ViewportState geometry;
  const auto viewport = geometry.Publish(asciiomium::geometry::ViewportTransform::Create(
      {80, 40, 0, 1600, 900, 0.5, asciiomium::geometry::FitMode::Contain})).snapshot;
  CefPointerController controller;
  VtInputParser parser;
  std::uint64_t now = 100;
  auto feed = [&](std::string_view bytes) -> std::optional<CefPointerDispatch> {
    const auto events = parser.Feed(bytes);
    Require(events.size() == 1 && events[0].is_pointer(), "capture fixture has one real SGR pointer report");
    if (events.size() != 1 || !events[0].is_pointer()) return std::nullopt;
    return controller.Translate(events[0].pointer, viewport, 120, now++);
  };
  Require(!feed("\x1b[<0;41;9M"), "letterbox press does not acquire capture");
  const auto phantom = feed("\x1b[<32;41;11M");
  Require(phantom && (phantom->event.modifiers & EVENTFLAG_LEFT_MOUSE_BUTTON) == 0,
          "rejected parser button state cannot create a phantom CEF drag");
  Require(!feed("\x1b[<0;41;11m"), "unadmitted release never becomes an in-content click");
  const auto down = feed("\x1b[<0;41;11M");
  Require(down && !down->mouse_up && controller.captured_buttons() == kPointerButtonLeft,
          "admitted content press acquires capture");
  const auto drag = feed("\x1b[<32;41;9M");
  Require(drag && drag->event.y < 0 && !drag->mouse_leave &&
              (drag->event.modifiers & EVENTFLAG_LEFT_MOUSE_BUTTON) != 0,
          "captured drag into letterbox uses a real outside coordinate");
  const auto up = feed("\x1b[<0;41;9m");
  Require(up && up->mouse_up && up->event.y < 0 && controller.captured_buttons() == 0 &&
              (up->event.modifiers & EVENTFLAG_LEFT_MOUSE_BUTTON) == 0,
          "letterbox release reaches Chromium and drains capture without a fabricated click");
  Require(!feed("\x1b[<0;41;9m"), "duplicate release is ignored");
  const auto move = feed("\x1b[<35;41;11M");
  Require(move && move->event.modifiers == 0 && !move->mouse_leave, "hover resumes without stuck buttons");
  const auto leave = feed("\x1b[<35;41;9M");
  Require(leave && leave->mouse_leave && leave->event.y < 0, "ordinary hover sends an explicit mouse leave");
  Require(!feed("\x1b[<35;41;8M"), "repeated outside hover is coalesced without new CEF input");
}

void TestMultiClickAndGeometryReset() {
  using namespace asciiomium::input;
  using namespace asciiomium::browser;
  asciiomium::geometry::ViewportState geometry;
  auto viewport = geometry.Publish(MakeStretch()).snapshot;
  CefPointerController controller(400);
  PointerEvent event;
  event.column = 1; event.row = 1; event.button = PointerButton::Left;
  std::uint64_t time = 1000;
  auto click = [&](int expected) {
    event.kind = PointerEventKind::ButtonPress;
    const auto down = controller.Translate(event, viewport, 120, time);
    Require(down && down->click_count == expected && !down->mouse_up, "multi-click down count is deterministic");
    event.kind = PointerEventKind::ButtonRelease;
    const auto up = controller.Translate(event, viewport, 120, time + 10);
    Require(up && up->click_count == expected && up->mouse_up, "multi-click release retains the admitted down count");
    time += 100;
  };
  click(1); click(2); click(3); click(1);
  time += 1000; click(1);
  event.kind = PointerEventKind::Move; event.column = 2;
  Require(controller.Translate(event, viewport, 120, time).has_value(), "motion admitted");
  event.column = 1; click(1);
  const auto stale = viewport;
  viewport = geometry.Publish(MakeStretch(8)).snapshot;
  click(1);
  event.kind = PointerEventKind::ButtonPress;
  Require(!controller.Translate(event, stale, 120, time), "new presses cannot use a superseded geometry generation");
  time = 2; click(1);
  event.kind = PointerEventKind::ButtonPress;
  Require(controller.Translate(event, viewport, 120, 10000).has_value(), "capture before rapid resize");
  viewport = geometry.Publish(MakeStretch(7)).snapshot;
  event.kind = PointerEventKind::ButtonRelease;
  const auto resized = controller.Translate(event, viewport, 120, 10010);
  const auto expected = viewport.transform->TerminalCellToBrowser(event.column, event.row);
  Require(resized && expected && resized->event.x == expected->x && resized->event.y == expected->y &&
              controller.captured_buttons() == 0,
          "release after resize uses the current authoritative mapping and drains capture");
}

void TestCaptureCancellationAndInvalidGeometry() {
  using namespace asciiomium::input;
  using namespace asciiomium::browser;
  asciiomium::geometry::ViewportState geometry;
  const auto viewport = geometry.Publish(MakeStretch()).snapshot;
  CefPointerController controller;
  PointerEvent event;
  event.kind = PointerEventKind::ButtonPress; event.button = PointerButton::Left;
  Require(controller.Translate(event, viewport, 120, 1).has_value(), "left capture before cancellation");
  event.button = PointerButton::Right;
  Require(controller.Translate(event, viewport, 120, 2).has_value(), "right capture before cancellation");
  const auto cancel = controller.CancelCapture();
  Require(cancel.size() == 3 && cancel[0].mouse_leave, "two captures drain with one leave and two releases");
  for (std::size_t i = 1; i < cancel.size(); ++i)
    Require(cancel[i].mouse_up && cancel[i].event.x < 0 && cancel[i].event.y < 0,
            "cancellation releases cannot activate an in-content target");
  Require(!cancel.empty() && cancel.back().event.modifiers == 0 && controller.captured_buttons() == 0,
          "cancelled button flags are fully drained");
  Require(controller.CancelCapture().empty(), "repeat cancellation emits nothing");
  event.kind = PointerEventKind::ButtonRelease;
  Require(!controller.Translate(event, viewport, 120, 3), "late release after cancellation is ignored");
  event.kind = PointerEventKind::ButtonPress;
  Require(controller.Translate(event, viewport, 120, 4).has_value(), "new capture starts normally");
  event.kind = PointerEventKind::ButtonRelease;
  const auto suspended = controller.Translate(event, {}, 120, 5);
  Require(suspended && suspended->mouse_up && suspended->event.x == -1 && suspended->event.y == -1 &&
              controller.captured_buttons() == 0,
          "release during invalid geometry cancels outside instead of being dropped");
  event.kind = PointerEventKind::ButtonPress;
  Require(!controller.Translate(event, {}, 120, 6), "invalid geometry cannot admit a new press");
  event.kind = PointerEventKind::Wheel;
  event.wheel_y = std::numeric_limits<int>::max();
  Require(!controller.Translate(event, viewport, 120, 7), "wheel arithmetic overflow is rejected");
}


void TestSameBatchPublishedGeometryAdmission() {
  using namespace asciiomium::input;
  using namespace asciiomium::browser;
  using namespace asciiomium::geometry;
  ViewportState geometry;
  ViewportConfig config{80, 40, 0, 1600, 900, 0.5, FitMode::Contain};
  const auto before = geometry.Publish(ViewportTransform::Create(config)).snapshot;
  CefPointerController pointer;
  BrowserCommands commands;
  VtInputParser parser;
  int snapshots = 0, publications = 0, pointers = 0;
  const std::function<ViewportSnapshot()> current = [&] { ++snapshots; return geometry.Snapshot(); };
  // All events are decoded together, just like one native console mailbox
  // drain. Geometry changes within this batch before the following SGR press.
  const auto events = parser.Feed("\x1b\x0f" "render aspect 0.61\r\x1b[<0;41;16M");
  for (const auto& decoded : events) {
    if (!decoded.is_pointer()) {
      BrowserCommand command;
      Require(commands.Handle(decoded.event, &command), "host geometry command intercepted through real VT parser");
      if (command.action == BrowserAction::RenderSettings) {
        Require(command.argument == "aspect 0.61", "geometry-changing command payload is exact");
        config.cell_aspect = 0.61;
        const auto changed = geometry.Publish(ViewportTransform::Create(config));
        Require(changed.changed, "host geometry command publishes a new transform");
        ++publications;
      }
      continue;
    }
    const auto admission = ResolvePointerAdmission(decoded.pointer, current, commands.active(), false);
    Require(!admission.blocked_by_host && admission.viewport.generation == before.generation + 1,
            "actual pointer admission resolves the newly published geometry inside the same batch");
    const auto dispatch = pointer.Translate(decoded.pointer, admission.viewport, 120, 1000);
    const auto expected = geometry.Snapshot().transform->TerminalCellToBrowser(40, 15);
    const auto stale = before.transform->TerminalCellToBrowser(40, 15);
    Require(dispatch && expected && stale && *expected != *stale &&
                dispatch->event.x == expected->x && dispatch->event.y == expected->y,
            "same-batch pointer uses current mapping, with an adversarial different stale mapping");
    ++pointers;
  }
  Require(publications == 1 && pointers == 1 && snapshots == 1,
          "one render command and one pointer resolve authority at the point of dispatch");
  const auto cancelled = pointer.CancelCapture();
  Require(cancelled.size() == 2 && pointer.captured_buttons() == 0, "same-batch regression drains its admitted capture");
}

void TestHostOverlayReleaseAdmission() {
  using namespace asciiomium::input;
  using namespace asciiomium::browser;
  using namespace asciiomium::geometry;
  ViewportState geometry;
  const auto published = geometry.Publish(MakeStretch()).snapshot;
  const std::function<ViewportSnapshot()> current = [&] { return geometry.Snapshot(); };
  CefPointerController pointer;
  PointerEvent event;
  event.kind = PointerEventKind::ButtonPress; event.button = PointerButton::Left;
  event.column = 1; event.row = published.transform->terminal_rows() - 1;
  const auto first = ResolvePointerAdmission(event, current, false, false);
  Require(!first.blocked_by_host && pointer.Translate(event, first.viewport, 120, 1).has_value(),
          "visible browser cell admits the initial press before a host overlay appears");
  event.kind = PointerEventKind::ButtonRelease;
  const auto overlay = ResolvePointerAdmission(event, current, false, true);
  Require(overlay.blocked_by_host, "visible status row blocks a release as well as a new press");
  const auto cancelled = pointer.CancelCapture();
  Require(cancelled.size() == 2 && cancelled[0].mouse_leave && cancelled[1].mouse_up &&
              cancelled[1].event.x < 0 && cancelled[1].event.y < 0 &&
              pointer.captured_buttons() == 0,
          "hidden-overlay release cancels outside and cannot activate the covered browser cell");
  Require(!pointer.Translate(event, overlay.viewport, 120, 2),
          "late release after host cancellation cannot resurrect the hidden click");
  event.row = 0;
  Require(!ResolvePointerAdmission(event, current, false, true).blocked_by_host,
          "a status overlay does not block unrelated visible content rows");
  Require(ResolvePointerAdmission(event, current, true, false).blocked_by_host,
          "active command mode blocks releases anywhere");
  const std::function<ViewportSnapshot()> suspended = [] { return ViewportSnapshot{}; };
  Require(ResolvePointerAdmission(event, suspended, true, false).blocked_by_host,
          "command admission remains blocked during invalid geometry");
}

void TestExplicitNoButtonMotionRecoversLostRelease() {
  using namespace asciiomium::input;
  using namespace asciiomium::browser;
  using namespace asciiomium::geometry;
  ViewportState geometry;
  const auto viewport = geometry.Publish(ViewportTransform::Create(
      {80, 40, 0, 1600, 900, 0.5, FitMode::Contain})).snapshot;
  CefPointerController pointer;
  VtInputParser parser;
  const auto decode = [&](std::string_view bytes) {
    const auto events = parser.Feed(bytes);
    Require(events.size() == 1 && events.front().is_pointer(),
            "lost-release fixture uses one actual SGR pointer report");
    return events.size() == 1 ? events.front().pointer : PointerEvent{};
  };
  const auto down = decode("\x1b[<0;41;16M");
  Require(pointer.Translate(down, viewport, 120, 10).has_value(),
          "lost-release fixture admits its original button down");
  const auto other = decode("\x1b[<2;41;16M");
  Require(pointer.Translate(other, viewport, 120, 11).has_value(),
          "lost-release fixture also admits a second button");
  const auto drag = decode("\x1b[<34;41;17M");
  Require(pointer.CancelCaptureIfReleased(drag, viewport).empty() &&
              pointer.captured_buttons() == (kPointerButtonLeft | kPointerButtonRight),
          "single-button motion cannot infer release of other admitted buttons");
  const auto wheel = decode("\x1b[<65;41;17M");
  Require(pointer.CancelCaptureIfReleased(wheel, viewport).empty(),
          "wheel with no reported button does not cancel capture");
  const auto outside = decode("\x1b[<35;41;1M");
  Require(pointer.CancelCaptureIfReleased(outside, viewport).empty(),
          "unadmitted letterbox motion cannot claim current pointer authority");
  const auto hover = decode("\x1b[<35;41;16M");
  Require(pointer.CancelCaptureIfReleased(hover, {}).empty(),
          "unknown geometry cannot recover capture from an unadmitted hover");
  auto stale = viewport; stale.generation = 0;
  Require(pointer.CancelCaptureIfReleased(hover, stale).empty(),
          "superseded geometry cannot recover capture from a stale hover");
  const auto cancellation = pointer.CancelCaptureIfReleased(hover, viewport);
  Require(cancellation.size() == 3 && cancellation.front().mouse_leave &&
              pointer.captured_buttons() == 0,
          "explicit admitted no-button motion drains both lost releases");
  for (std::size_t i = 1; i < cancellation.size(); ++i)
    Require(cancellation[i].mouse_up && cancellation[i].event.x < 0 &&
                cancellation[i].event.y < 0,
            "lost-release recovery cannot synthesize an in-content click");
  const auto resumed = pointer.Translate(hover, viewport, 120, 12);
  Require(resumed && resumed->event.modifiers == 0 && !resumed->mouse_leave &&
              resumed->event.x >= 0 && resumed->event.y >= 0,
          "the same physical hover then resumes at the actual mapped coordinate");
  const auto late_up = decode("\x1b[<0;41;16m");
  Require(!pointer.Translate(late_up, viewport, 120, 13),
          "late explicit up after no-button recovery is ignored");
  const auto next = pointer.Translate(down, viewport, 120, 14);
  Require(next && next->click_count == 1,
          "the next admitted press starts a fresh click sequence");
  Require(pointer.Translate(late_up, viewport, 120, 15).has_value(),
          "new click releases normally after a lost-release recovery");
  Require(pointer.CancelCaptureIfReleased(hover, viewport).empty(),
          "ordinary no-button hover does not erase a completed click sequence");
  const auto twice = pointer.Translate(down, viewport, 120, 16);
  Require(twice && twice->click_count == 2,
          "no-button recovery does not interfere with legitimate double-clicks");
  (void)pointer.CancelCapture();
}

}  // namespace

int main() {
  TestClickAndModifiers();
  TestMoveAndWheel();
  TestLetterboxAndResizeMapping();
  TestOddCornerAndCentreMapping();
  TestInvalidTranslation();
  TestAdmittedCaptureAndOutsideRelease();
  TestMultiClickAndGeometryReset();
  TestCaptureCancellationAndInvalidGeometry();
  TestSameBatchPublishedGeometryAdmission();
  TestHostOverlayReleaseAdmission();
  TestExplicitNoButtonMotionRecoversLostRelease();

  if (failures != 0) {
    std::cerr << failures << " CEF pointer translator assertion(s) failed\n";
    return 1;
  }

  std::cout << "CEF pointer translator tests passed\n";
  return 0;
}
