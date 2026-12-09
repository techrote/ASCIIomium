#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

#include "browser/popup_compositor.h"
#include "browser/source_frame.h"
#include "runtime/frame_scheduler.h"
#include "runtime/timing_series.h"

namespace {

int failures = 0;

void Require(bool condition, const char* message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
  }
}

void TestPacing(int fps) {
  using namespace std::chrono_literals;
  asciiomium::runtime::FrameScheduler scheduler(fps);
  auto now = asciiomium::runtime::FrameScheduler::TimePoint{};

  for (std::uint64_t millisecond = 0; millisecond < 1000; ++millisecond) {
    scheduler.ObserveSource(millisecond + 1);
    if (scheduler.Ready(now)) {
      scheduler.MarkRendered(now, millisecond + 1);
      scheduler.MarkEmitted();
    }
    now += 1ms;
  }

  const auto rendered = scheduler.stats().rendered_frames;
  Require(rendered >= static_cast<std::uint64_t>(fps - 1) &&
              rendered <= static_cast<std::uint64_t>(fps + 1),
          "one-second synthetic pacing stays close to configured FPS");
  Require(scheduler.stats().emitted_frames == rendered,
          "emitted count follows rendered count");
  Require(scheduler.stats().coalesced_source_generations > 0,
          "fast source updates are coalesced rather than queued");
}

void TestStaticAndForcedRefresh() {
  using namespace std::chrono_literals;
  asciiomium::runtime::FrameScheduler scheduler(20);
  auto now = asciiomium::runtime::FrameScheduler::TimePoint{};

  scheduler.ObserveSource(1);
  Require(scheduler.Ready(now), "first source generation is immediately ready");
  scheduler.MarkRendered(now, 1);
  scheduler.MarkEmitted();

  now += 500ms;
  Require(!scheduler.Ready(now),
          "static source does not schedule redundant terminal frames");

  scheduler.RequestRefresh();
  Require(scheduler.Ready(now), "explicit refresh can repaint a static source");
  scheduler.MarkRendered(now, 1);
  scheduler.MarkEmitted();
  Require(scheduler.stats().rendered_frames == 2,
          "forced refresh produces exactly one additional render");
  Require(scheduler.stats().coalesced_source_generations == 0,
          "forced refresh does not invent dropped source generations");
}

void TestRenderedWithoutPayload() {
  using namespace std::chrono_literals;
  asciiomium::runtime::FrameScheduler scheduler(20);
  auto now = asciiomium::runtime::FrameScheduler::TimePoint{};
  scheduler.ObserveSource(1);
  scheduler.MarkRendered(now, 1);
  scheduler.MarkEmitted();
  now += 50ms;
  scheduler.ObserveSource(2);  // A new CEF paint quantizes to the same cells.
  Require(scheduler.Ready(now), "new source still gets converted");
  scheduler.MarkRendered(now, 2);
  Require(scheduler.stats().rendered_frames == 2 &&
              scheduler.stats().emitted_frames == 1,
          "empty differential payload need not count as an emitted frame");
  now += 50ms;
  Require(!scheduler.Ready(now), "empty payload does not leave a render backlog");
  scheduler.RequestRefresh();
  Require(scheduler.Ready(now), "forced repaint is eligible without a new paint");
}

void TestGenerationCoalescing() {
  using namespace std::chrono_literals;
  asciiomium::runtime::FrameScheduler scheduler(10);
  auto now = asciiomium::runtime::FrameScheduler::TimePoint{};

  scheduler.ObserveSource(1);
  scheduler.MarkRendered(now, 1);
  scheduler.MarkEmitted();

  scheduler.ObserveSource(2);
  scheduler.ObserveSource(3);
  scheduler.ObserveSource(4);
  scheduler.ObserveSource(5);
  now += 100ms;
  Require(scheduler.Ready(now), "newest generation becomes ready at next slot");
  scheduler.MarkRendered(now, 5);
  scheduler.MarkEmitted();
  Require(scheduler.stats().coalesced_source_generations == 3,
          "intermediate generations are counted as coalesced");
  Require(scheduler.stats().last_rendered_source_generation == 5,
          "scheduler advances directly to newest rendered generation");
}

void TestPopupComposition() {
  using asciiomium::browser::ComposeViewAndPopup;
  using asciiomium::browser::DirtyRect;
  using asciiomium::browser::FitPopupBoundsToView;
  using asciiomium::browser::PopupFrameSnapshot;
  using asciiomium::browser::SourceFrameSnapshot;

  SourceFrameSnapshot view;
  view.width = 4;
  view.height = 2;
  view.bgra.assign(4u * 2u * 4u, 0);
  for (std::size_t i = 3; i < view.bgra.size(); i += 4) {
    view.bgra[i] = 255;
  }

  PopupFrameSnapshot popup;
  popup.visible = true;
  popup.bounds = DirtyRect{3, 0, 2, 1};
  popup.width = 2;
  popup.height = 1;
  popup.bgra = {
      0, 0, 255, 255,
      0, 128, 0, 128,
  };

  const auto fitted = FitPopupBoundsToView(popup.bounds, popup.width, popup.height,
                                           view.width, view.height);
  Require(fitted == DirtyRect{2, 0, 2, 1},
          "popup is repositioned to remain inside the view");

  const int maximum = std::numeric_limits<int>::max();
  const int minimum = std::numeric_limits<int>::min();
  Require(FitPopupBoundsToView({maximum, maximum, 1, 1}, 1, 1, 2, 2) ==
              DirtyRect{1, 1, 1, 1},
          "INT_MAX popup coordinates fit without signed overflow");
  Require(FitPopupBoundsToView({minimum, minimum, 1, 1}, 1, 1, 1, 1) ==
              DirtyRect{0, 0, 1, 1},
          "INT_MIN popup coordinates clamp to one-pixel view");
  Require(FitPopupBoundsToView({maximum, maximum, 1, 1}, maximum, maximum,
                               1, 1) == DirtyRect{0, 0, maximum, maximum},
          "oversized popup dimensions remain safe for clipping");
  Require(FitPopupBoundsToView({maximum, maximum, 1, 1}, 1, 1,
                               maximum, maximum) ==
              DirtyRect{maximum - 1, maximum - 1, 1, 1},
          "maximum view dimensions preserve fitting semantics");

  const auto composed = ComposeViewAndPopup(view, popup);
  Require(composed.valid() && composed.popup_composited,
          "visible popup produces a valid composited frame");
  Require(composed.popup_bounds == fitted, "reported popup bounds are fitted bounds");

  const std::size_t opaque_offset = (0u * 4u + 2u) * 4u;
  Require(composed.bgra[opaque_offset + 0] == 0 &&
              composed.bgra[opaque_offset + 1] == 0 &&
              composed.bgra[opaque_offset + 2] == 255 &&
              composed.bgra[opaque_offset + 3] == 255,
          "opaque popup pixel overwrites destination BGRA");

  const std::size_t translucent_offset = (0u * 4u + 3u) * 4u;
  Require(composed.bgra[translucent_offset + 0] == 0 &&
              composed.bgra[translucent_offset + 1] == 128 &&
              composed.bgra[translucent_offset + 2] == 0 &&
              composed.bgra[translucent_offset + 3] == 255,
          "premultiplied popup alpha uses source-over composition");

  popup.visible = false;
  const auto hidden = ComposeViewAndPopup(view, popup);
  Require(!hidden.popup_composited && hidden.bgra == view.bgra,
          "hidden popup leaves base view unchanged");
}

void TestDeadlinePacingAndOverruns() {
  using namespace std::chrono_literals;
  using asciiomium::runtime::FrameScheduler;
  using asciiomium::runtime::PacingPolicy;
  const auto origin = FrameScheduler::TimePoint{};
  for (const auto policy : {PacingPolicy::CompletionDelay, PacingPolicy::StartDeadline}) {
    FrameScheduler scheduler(60, policy);
    auto now = origin;
    auto last_start = origin;
    bool started = false;
    std::uint64_t generation = 0;
    while (now < origin + 1s) {
      scheduler.ObserveSource(++generation);
      if (!scheduler.Ready(now)) { now += 100us; continue; }
      if (started)
        Require(now - last_start >= scheduler.frame_interval(), "deadline never exceeds start cap");
      last_start = now;
      started = true;
      scheduler.MarkRenderStarted(now);
      Require(!scheduler.Ready(now + 10s), "in-flight conversion cannot start twice");
      now += 7ms;  // Identical virtual source-to-output cost for both policies.
      scheduler.MarkRendered(now, generation);
    }
    const auto count = scheduler.stats().rendered_frames;
    Require(policy == PacingPolicy::StartDeadline ? count == 60 : count == 43,
            "matched virtual work explains completion-delay cap ceiling");
  }
  FrameScheduler slow(60, PacingPolicy::StartDeadline);
  slow.ObserveSource(1);
  slow.MarkRenderStarted(origin);  // Zero is a valid start, not a sentinel.
  slow.ObserveSource(3);
  slow.MarkRendered(origin + 40ms, 1);
  Require(slow.Ready(origin + 40ms), "overrun can present newest source at completion");
  slow.MarkRenderStarted(origin + 40ms);
  slow.MarkRendered(origin + 41ms, 3);
  slow.ObserveSource(4);
  Require(!slow.Ready(origin + 41ms) && !slow.Ready(origin + 55ms) &&
              slow.Ready(origin + 40ms + slow.frame_interval()),
          "overrun creates no catch-up burst when cheap frames return");
  Require(slow.stats().coalesced_source_generations == 1, "intermediate generation is counted");
  FrameScheduler legacy_caller(60, PacingPolicy::StartDeadline);
  legacy_caller.ObserveSource(1);
  legacy_caller.MarkRendered(origin + 7ms, 1);
  legacy_caller.ObserveSource(2);
  Require(!legacy_caller.Ready(origin + legacy_caller.frame_interval()) &&
              legacy_caller.Ready(origin + 7ms + legacy_caller.frame_interval()),
          "unpaired legacy calls retain conservative completion delay");
}

void TestPacingLifecycleAndReconfigure() {
  using namespace std::chrono_literals;
  using asciiomium::runtime::FrameScheduler;
  using asciiomium::runtime::PacingPolicy;
  const auto origin = FrameScheduler::TimePoint{};
  FrameScheduler scheduler(30, PacingPolicy::StartDeadline);
  bool threw = false;
  try { scheduler.MarkRenderStarted(origin); }
  catch (const std::logic_error&) { threw = true; }
  Require(threw, "render start without source/refresh rejected");
  scheduler.ObserveSource(1);
  scheduler.RequestRefresh();
  scheduler.MarkRenderStarted(origin);
  threw = false;
  try { scheduler.MarkRenderStarted(origin + 1ms); }
  catch (const std::logic_error&) { threw = true; }
  Require(threw, "double start rejected");
  threw = false;
  try { scheduler.Reconfigure(120, PacingPolicy::CompletionDelay, origin + 1ms); }
  catch (const std::logic_error&) { threw = true; }
  Require(threw && scheduler.max_fps() == 30 &&
              scheduler.pacing_policy() == PacingPolicy::StartDeadline,
          "in-flight settings rejected before mutation");
  scheduler.ObserveSource(5);
  scheduler.CancelRender();
  Require(scheduler.Ready(origin + 2ms) && scheduler.stats().rendered_frames == 0 &&
              scheduler.latest_source_generation() == 5,
          "cancel preserves pending source/refresh and does not invent a frame");
  scheduler.MarkRenderStarted(origin + 2ms);
  scheduler.MarkRendered(origin + 4ms, 5);
  scheduler.MarkEmitted();
  scheduler.ObserveSource(6);
  const auto stats = scheduler.stats();
  scheduler.Reconfigure(60, PacingPolicy::StartDeadline, origin + 6ms);
  Require(!scheduler.Ready(origin + 10ms) &&
              scheduler.Ready(origin + 2ms + scheduler.frame_interval()),
          "new deadline cap uses actual preceding start");
  Require(scheduler.stats().rendered_frames == stats.rendered_frames &&
              scheduler.stats().emitted_frames == stats.emitted_frames &&
              scheduler.stats().coalesced_source_generations == stats.coalesced_source_generations &&
              scheduler.latest_source_generation() == 6,
          "reconfigure preserves counters and generation authority");
  for (int invalid : {0, -1, 241}) {
    threw = false;
    try { scheduler.Reconfigure(invalid, PacingPolicy::CompletionDelay, origin); }
    catch (const std::invalid_argument&) { threw = true; }
    Require(threw && scheduler.max_fps() == 60 &&
                scheduler.pacing_policy() == PacingPolicy::StartDeadline,
            "invalid cap cannot partially mutate settings");
  }
  scheduler.Reconfigure(20, PacingPolicy::CompletionDelay, origin + 6ms);
  Require(!scheduler.Ready(origin + 53ms) && scheduler.Ready(origin + 54ms),
          "restored completion policy delays from actual completion");
  scheduler.MarkRenderStarted(origin + 54ms);
  scheduler.MarkRendered(origin + 56ms, 6);
  Require(!scheduler.Ready(origin + 1s), "static source idles after policy changes");
}

void TestTimingSeries() {
  asciiomium::runtime::TimingSeries timing;
  for (int value = 1; value <= 100; ++value) {
    timing.AddMilliseconds(static_cast<double>(value));
  }
  Require(std::abs(timing.average_ms() - 50.5) < 0.0001,
          "timing average is cumulative and deterministic");
  Require(std::abs(timing.percentile_ms(0.95) - 96.0) < 0.0001,
          "timing p95 uses nearest-rank ceiling over retained samples");

  for (std::size_t i = 0; i < asciiomium::runtime::TimingSeries::kCapacity + 100;
       ++i) {
    timing.AddMilliseconds(1.0);
  }
  Require(timing.retained_count() == asciiomium::runtime::TimingSeries::kCapacity,
          "timing percentile history remains fixed-capacity");
}

}  // namespace

int main() {
  TestPacing(10);
  TestPacing(15);
  TestPacing(20);
  TestPacing(30);
  TestStaticAndForcedRefresh();
  TestGenerationCoalescing();
  TestRenderedWithoutPayload();
  TestPopupComposition();
  TestTimingSeries();
  TestDeadlinePacingAndOverruns();
  TestPacingLifecycleAndReconfigure();

  if (failures != 0) {
    std::cerr << failures << " live-runtime assertion(s) failed\n";
    return 1;
  }

  std::cout << "live runtime tests passed\n";
  return 0;
}
