#include "runtime/recent_performance.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>
#include <stdexcept>

namespace {
bool forbid_allocations = false;
}

void* operator new(std::size_t bytes) {
  if (forbid_allocations) throw std::bad_alloc();
  if (void* result = std::malloc(bytes ? bytes : 1)) return result;
  throw std::bad_alloc();
}
void* operator new[](std::size_t bytes) { return ::operator new(bytes); }
void operator delete(void* pointer) noexcept { std::free(pointer); }
void operator delete[](void* pointer) noexcept { std::free(pointer); }
void operator delete(void* pointer, std::size_t) noexcept { std::free(pointer); }
void operator delete[](void* pointer, std::size_t) noexcept { std::free(pointer); }

namespace {
using Window = asciiomium::runtime::RecentPerformanceWindow;
using Snapshot = asciiomium::runtime::RecentPerformanceSnapshot;
using namespace std::chrono_literals;

Window::TimePoint At(int milliseconds) {
  return Window::TimePoint{} + std::chrono::milliseconds(milliseconds);
}
void Require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}
void Near(const std::optional<double>& value, double expected, const char* message) {
  Require(value.has_value() && std::abs(*value - expected) < 1e-9, message);
}
void Unavailable(const Snapshot& value) {
  Require(!value.rendered_fps && !value.serialized_bytes_per_second &&
          !value.cell_reuse_fraction && !value.frame_p95_ms,
          "incomplete window published derived metrics");
}

void CountsWarmupAndStale() {
  Window window;
  auto s = window.Snapshot(At(0));
  Require(!s.initialized && s.clock_valid && s.warming_up && !s.stale, "uninitialized state");
  Unavailable(s);
  window.Reset(At(0));
  Require(!window.Snapshot(At(0)).rendered_fps, "zero interval manufactured a rate");
  Require(window.AddFrame(At(100), 1000, 4.0, 3, 7), "first frame rejected");
  s = window.Snapshot(At(500));
  Require(s.warming_up && s.retained_frames == 1 && !s.stale, "warm-up counts");
  Near(s.rendered_fps, 2.0, "warm-up denominator");
  Near(s.serialized_bytes_per_second, 2000.0, "warm-up bytes");
  Near(s.cell_reuse_fraction, 0.7, "cell-weighted reuse");
  Require(window.AddFrame(At(600), 0, 8.0, 10, 0), "zero-byte frame rejected");
  s = window.Snapshot(At(1000));
  Require(s.retained_frames == 2 && s.serialized_bytes == 1000, "zero-byte rendered frame lost");
  Near(s.rendered_fps, 2.0, "warm-up completed frames");
  Near(s.cell_reuse_fraction, 0.35, "reuse averaged frames instead of cells");
  Near(s.frame_p95_ms, 8.0, "two-frame p95");
  s = window.Snapshot(At(2000));
  Require(!s.warming_up && s.window_seconds == 2.0, "full-window boundary");
  Near(s.rendered_fps, 1.0, "full-window denominator");
  s = window.Snapshot(At(2100));
  Require(s.retained_frames == 1 && s.serialized_bytes == 0, "left boundary must be excluded");
  Near(s.frame_p95_ms, 8.0, "old timing survived expiry");
  s = window.Snapshot(At(2600));
  Require(s.stale && s.retained_frames == 0 && !s.warming_up, "stale state not explicit");
  Near(s.rendered_fps, 0.0, "stale FPS must be zero");
  Near(s.serialized_bytes_per_second, 0.0, "stale bandwidth must be zero");
  Require(!s.frame_p95_ms && !s.cell_reuse_fraction, "stale p95/reuse must be unavailable");
}

void PercentileMatchesDeclaredRank() {
  Window window;
  window.Reset(At(0));
  for (int i = 0; i < 101; ++i)
    Require(window.AddFrame(At(i * 10), 1, static_cast<double>(101 - i), 1, 0), "percentile sample");
  const auto s = window.Snapshot(At(1500));
  Require(s.retained_frames == 101, "percentile sample count");
  Near(s.frame_p95_ms, 96.0, "p95 must use ceil(.95*(N-1))");
}

void ResetDiscardsPriorMode() {
  Window window;
  window.Reset(At(0));
  Require(window.AddFrame(At(1000), 9000, 100.0, 0, 100), "old mode sample");
  window.Reset(At(2000));
  auto s = window.Snapshot(At(2000));
  Require(s.initialized && s.warming_up && !s.stale && s.retained_frames == 0, "reset state");
  Unavailable(s);
  Require(window.AddFrame(At(2500), 20, 2.0, 8, 2), "new mode sample");
  s = window.Snapshot(At(3000));
  Near(s.rendered_fps, 1.0, "reset rate denominator");
  Near(s.frame_p95_ms, 2.0, "old mode p95 leaked");
  Near(s.cell_reuse_fraction, 0.2, "old mode reuse leaked");
  Require(s.serialized_bytes == 20, "old mode bytes leaked");
  window.Reset(At(-100));
  Require(window.AddFrame(At(-99), 1, 0.0, 0, 0), "reset must allow a new clock origin");
  Require(window.Snapshot(At(-98)).clock_valid, "negative epoch is not a regressing clock");
}

void InvalidClockAndTimingPreserveHistory() {
  Window window;
  window.Reset(At(100));
  Require(window.AddFrame(At(150), 10, 3.0, 1, 0), "valid frame");
  Require(!window.AddFrame(At(149), 100, 99.0, 0, 100), "regressing completion accepted");
  auto s = window.Snapshot(At(140));
  Require(!s.clock_valid, "regressing snapshot accepted");
  Unavailable(s);
  s = window.Snapshot(At(200));
  Require(s.retained_frames == 1 && s.serialized_bytes == 10, "clock error mutated history");
  Require(!window.AddFrame(At(199), 1, 1.0, 0, 0), "completion predating observed clock accepted");
  Require(window.AddFrame(At(201), 20, 4.0, 1, 0), "recovery after rejected clock");
  for (double value : {-1.0, std::numeric_limits<double>::infinity(),
                       -std::numeric_limits<double>::infinity(),
                       std::numeric_limits<double>::quiet_NaN()})
    Require(!window.AddFrame(At(300), 999, value, 0, 999), "invalid timing accepted");
  Require(window.AddFrame(At(299), 30, 5.0, 1, 0), "rejected timing advanced the clock");
  s = window.Snapshot(At(300));
  Require(s.retained_frames == 3 && s.serialized_bytes == 60, "invalid sample changed totals");
  Near(s.frame_p95_ms, 5.0, "invalid sample changed p95");
}

void CapacityLossIsVisibleAndExpires() {
  Window window;
  window.Reset(At(0));
  for (std::size_t i = 0; i < Window::kCapacity; ++i)
    Require(window.AddFrame(At(0), 1, 1.0, 1, 0), "capacity fill");
  Require(!window.Snapshot(At(100)).capacity_limited, "exact capacity is complete");
  Require(window.AddFrame(At(1000), 10, 10.0, 1, 1), "capacity overwrite");
  auto s = window.Snapshot(At(1000));
  Require(s.capacity_limited && s.retained_frames == Window::kCapacity, "capacity loss hidden");
  Unavailable(s);
  Require(window.AddFrame(At(1500), 20, 12.0, 1, 1), "second capacity overwrite");
  Require(window.Snapshot(At(1999)).capacity_limited, "capacity recovered too early");
  s = window.Snapshot(At(2000));
  Require(!s.capacity_limited && s.retained_frames == 2 && !s.stale, "capacity loss did not age out");
  Near(s.rendered_fps, 1.0, "recovered window frame count");
  Near(s.serialized_bytes_per_second, 15.0, "recovered window bytes");
  Near(s.frame_p95_ms, 12.0, "recovered window timing");
}

void SchedulerMaximumFits() {
  static_assert(Window::kCapacity >= 2u * 240u + 2u);
  Window window;
  window.Reset(At(0));
  for (int i = 1; i <= 480; ++i) {
    const auto time = Window::TimePoint{} + std::chrono::nanoseconds(i * (1'000'000'000LL / 240));
    Require(window.AddFrame(time, 1, 1.0, 1, 0), "240 FPS sample");
  }
  const auto s = window.Snapshot(At(2000));
  Require(s.retained_frames == 480 && !s.capacity_limited, "validated FPS limit overflowed window");
  Near(s.rendered_fps, 240.0, "240 FPS count");
}

void CounterOverflowIsExplicitAndRecovers() {
  Window window;
  window.Reset(At(0));
  constexpr auto maximum = std::numeric_limits<std::uint64_t>::max();
  Require(window.AddFrame(At(100), maximum, 1.0, maximum, maximum), "maximum counters rejected");
  auto s = window.Snapshot(At(200));
  Require(!s.counters_overflowed, "single uint64 counter should fit");
  Near(s.cell_reuse_fraction, 0.5, "reuse denominator overflowed");
  Require(window.AddFrame(At(300), 1, 2.0, 1, 1), "overflow witness");
  s = window.Snapshot(At(400));
  Require(s.counters_overflowed && s.serialized_bytes == maximum, "overflow wrapped or was hidden");
  Unavailable(s);
  s = window.Snapshot(At(2300));
  Require(!s.counters_overflowed && s.retained_frames == 0, "overflow did not expire with samples");
  Near(s.rendered_fps, 0.0, "empty recovered window");
}

void ExtremeClockEndpointsDoNotOverflow() {
  Window window;
  const auto earliest = Window::TimePoint::min();
  window.Reset(earliest);
  Require(window.AddFrame(earliest, 1, 0.0, 0, 0), "minimum clock sample");
  Near(window.Snapshot(earliest + 1ms).rendered_fps, 1000.0, "minimum clock interval");
  const auto latest = Window::TimePoint::max();
  auto s = window.Snapshot(latest);
  Require(s.clock_valid && s.stale && !s.warming_up, "wide clock interval overflow");
  Near(s.rendered_fps, 0.0, "wide clock stale rate");
  window.Reset(latest);
  Require(window.AddFrame(latest, 1, 1.0, 0, 0), "maximum clock sample");
  s = window.Snapshot(latest);
  Require(s.clock_valid && s.warming_up && !s.rendered_fps, "zero interval at maximum clock");
}

void NoHeapAllocationInWindowOperations() {
  bool accepted = true;
  Snapshot result;
  forbid_allocations = true;
  {
    Window window;
    window.Reset(At(0));
    for (int i = 0; i < 128; ++i)
      accepted = window.AddFrame(At(i * 5), 100, static_cast<double>(i), 3, 7) && accepted;
    result = window.Snapshot(At(1000));
    window.Reset(At(2000));
  }
  forbid_allocations = false;
  Require(accepted && result.retained_frames == 128, "allocation-free sample collection failed");
  Near(result.frame_p95_ms, 121.0, "allocation-free percentile rank");
}

}  // namespace

int main() {
  try {
    CountsWarmupAndStale();
    PercentileMatchesDeclaredRank();
    ResetDiscardsPriorMode();
    InvalidClockAndTimingPreserveHistory();
    CapacityLossIsVisibleAndExpires();
    SchedulerMaximumFits();
    CounterOverflowIsExplicitAndRecovers();
    ExtremeClockEndpointsDoNotOverflow();
    NoHeapAllocationInWindowOperations();
    std::cout << "recent_performance: 9/9 groups passed; fixed window bytes="
              << sizeof(Window) << '\n';
    return 0;
  } catch (const std::exception& error) {
    forbid_allocations = false;
    std::cerr << "recent_performance: " << error.what() << '\n';
    return 1;
  }
}
