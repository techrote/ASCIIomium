#pragma once

#include <chrono>
#include <cstdint>

namespace asciiomium::runtime {

enum class PacingPolicy { CompletionDelay, StartDeadline };
[[nodiscard]] const char* PacingPolicyName(PacingPolicy policy) noexcept;

struct FrameSchedulerStats {
  std::uint64_t latest_source_generation = 0;
  std::uint64_t last_rendered_source_generation = 0;
  std::uint64_t rendered_frames = 0;
  std::uint64_t emitted_frames = 0;
  std::uint64_t coalesced_source_generations = 0;
  std::uint64_t forced_refreshes = 0;
};

// Main-loop frame pacing for an interactive newest-frame renderer.
//
// The scheduler stores only generation counters. It never owns browser frames
// and therefore cannot turn CEF callbacks into a growing FIFO. The caller polls
// SourceFrameStore metadata, observes the latest presentation generation and
// snapshots pixels only when Ready() is true.
class FrameScheduler {
 public:
  using Clock = std::chrono::steady_clock;
  using TimePoint = Clock::time_point;

  explicit FrameScheduler(int max_fps,
                          PacingPolicy policy = PacingPolicy::CompletionDelay);

  void ObserveSource(std::uint64_t generation) noexcept;
  void RequestRefresh() noexcept;

  [[nodiscard]] bool Ready(TimePoint now) const noexcept;
  [[nodiscard]] std::uint64_t latest_source_generation() const noexcept {
    return stats_.latest_source_generation;
  }
  [[nodiscard]] int max_fps() const noexcept { return max_fps_; }
  [[nodiscard]] PacingPolicy pacing_policy() const noexcept { return policy_; }
  [[nodiscard]] std::chrono::nanoseconds frame_interval() const noexcept {
    return frame_interval_;
  }

  // Pair ready render slots; an abandoned capture calls CancelRender without
  // consuming the source/refresh. Ready is false while rendering is active.
  void MarkRenderStarted(TimePoint started_at);
  void CancelRender() noexcept;

  // Commit only after output succeeds. Deadline next=max(start+interval,end),
  // with no catch-up debt. Missing start safely retains completion delay.
  void MarkRendered(TimePoint completed_at,
                    std::uint64_t rendered_source_generation) noexcept;
  void MarkEmitted() noexcept;

  // Live controls preserve generation/counters/refresh. Invalid settings and
  // active-render changes are rejected before any mutation.
  void Reconfigure(int max_fps, PacingPolicy policy, TimePoint now);

  [[nodiscard]] const FrameSchedulerStats& stats() const noexcept {
    return stats_;
  }

 private:
  int max_fps_ = 0;
  PacingPolicy policy_ = PacingPolicy::CompletionDelay;
  std::chrono::nanoseconds frame_interval_{};
  TimePoint next_allowed_render_{};
  TimePoint active_render_started_{};
  TimePoint last_render_started_{};
  TimePoint last_render_completed_{};
  bool has_rendered_ = false;
  bool render_active_ = false;
  bool have_last_start_ = false;
  bool forced_refresh_pending_ = false;
  FrameSchedulerStats stats_{};
};

}  // namespace asciiomium::runtime
