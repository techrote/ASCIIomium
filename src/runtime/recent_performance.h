#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace asciiomium::runtime {

struct RecentPerformanceSnapshot {
  bool initialized = false;
  bool clock_valid = true;
  bool warming_up = true;
  bool stale = false;
  bool capacity_limited = false;
  bool counters_overflowed = false;
  double window_seconds = 0.0;
  // These counts describe retained samples. Derived metrics stay unavailable
  // if any sample in the active window was lost to capacity or counters overflow.
  std::size_t retained_frames = 0;
  std::uint64_t serialized_bytes = 0;
  std::uint64_t sampled_cells = 0;
  std::uint64_t reused_cells = 0;
  std::optional<double> rendered_fps;
  std::optional<double> serialized_bytes_per_second;
  std::optional<double> cell_reuse_fraction;
  std::optional<double> frame_p95_ms;
};

// Single-owner diagnostics only; no scheduling or frame-authority decisions.
// AddFrame and Snapshot allocate no heap memory. Both use a monotonic observed
// clock. A regressing call is rejected without changing the retained history.
class RecentPerformanceWindow {
 public:
  using Clock = std::chrono::steady_clock;
  using TimePoint = Clock::time_point;
  static constexpr auto kWindow = std::chrono::milliseconds(2000);
  // The application admits 60 FPS; this also covers the scheduler's 240 FPS
  // bound over two seconds, with margin for boundary/completion clustering.
  static constexpr std::size_t kCapacity = 512;

  // Explicit reset anchors warm-up and discards the previous mode's history.
  void Reset(TimePoint now) noexcept;
  // Call only for a completed frame. Bytes mean the selected serialized VT
  // payload, including zero-byte unchanged frames; they do not claim a flush.
  // Invalid timing/clock returns false without publishing a sample.
  [[nodiscard]] bool AddFrame(TimePoint completed_at, std::uint64_t serialized_bytes,
                              double complete_frame_ms, std::uint64_t sampled_cells,
                              std::uint64_t reused_cells) noexcept;
  // Interval is (now-2s, now], shortened to time since Reset during warm-up.
  // A frame exactly at Reset is retained until the first complete 2s window.
  // Before any elapsed time, rates are unavailable. With no recent frames,
  // rates are zero and p95/reuse are unavailable; stale distinguishes this
  // from a window that has never observed a frame.
  [[nodiscard]] RecentPerformanceSnapshot Snapshot(TimePoint now) noexcept;

 private:
  struct Sample {
    TimePoint completed_at{};
    std::uint64_t serialized_bytes = 0;
    double frame_ms = 0.0;
    std::uint64_t sampled_cells = 0;
    std::uint64_t reused_cells = 0;
  };
  void Prune(TimePoint now) noexcept;

  std::array<Sample, kCapacity> samples_{};
  std::size_t first_ = 0, size_ = 0;
  bool initialized_ = false;
  TimePoint started_at_{}, observed_at_{};
  std::optional<TimePoint> last_frame_at_;
  std::optional<TimePoint> last_capacity_loss_at_;
};

}  // namespace asciiomium::runtime
