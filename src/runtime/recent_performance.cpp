#include "runtime/recent_performance.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace asciiomium::runtime {
namespace {

// Avoid subtracting two widely separated time_points or underflowing near the
// clock's minimum. Every elapsed subtraction below is then bounded by 2s.
bool Expired(RecentPerformanceWindow::TimePoint sample,
             RecentPerformanceWindow::TimePoint now) noexcept {
  using Window = RecentPerformanceWindow;
  return now >= Window::TimePoint::min() + Window::kWindow &&
         sample <= now - Window::kWindow;
}

void AddCount(std::uint64_t value, std::uint64_t& total, bool& overflowed) noexcept {
  const auto maximum = std::numeric_limits<std::uint64_t>::max();
  if (value > maximum - total) {
    total = maximum;
    overflowed = true;
  } else {
    total += value;
  }
}

}  // namespace

void RecentPerformanceWindow::Reset(TimePoint now) noexcept {
  first_ = size_ = 0;
  initialized_ = true;
  started_at_ = observed_at_ = now;
  last_frame_at_.reset();
  last_capacity_loss_at_.reset();
}

void RecentPerformanceWindow::Prune(TimePoint now) noexcept {
  while (size_ && Expired(samples_[first_].completed_at, now)) {
    first_ = (first_ + 1) % kCapacity;
    --size_;
  }
  if (last_capacity_loss_at_ && Expired(*last_capacity_loss_at_, now))
    last_capacity_loss_at_.reset();
}

bool RecentPerformanceWindow::AddFrame(TimePoint completed_at,
    std::uint64_t serialized_bytes, double complete_frame_ms,
    std::uint64_t sampled_cells, std::uint64_t reused_cells) noexcept {
  if (!std::isfinite(complete_frame_ms) || complete_frame_ms < 0.0 ||
      (initialized_ && completed_at < observed_at_)) return false;
  if (!initialized_) Reset(completed_at);
  Prune(completed_at);
  if (size_ == kCapacity) {
    // Keep the latest lost timestamp. Once it expires, every older lost sample
    // is outside the window and the retained history becomes complete again.
    last_capacity_loss_at_ = samples_[first_].completed_at;
    first_ = (first_ + 1) % kCapacity;
    --size_;
  }
  samples_[(first_ + size_) % kCapacity] =
      {completed_at, serialized_bytes, complete_frame_ms, sampled_cells, reused_cells};
  ++size_;
  observed_at_ = completed_at;
  last_frame_at_ = completed_at;
  return true;
}

RecentPerformanceSnapshot RecentPerformanceWindow::Snapshot(TimePoint now) noexcept {
  RecentPerformanceSnapshot result;
  result.initialized = initialized_;
  if (!initialized_) return result;
  if (now < observed_at_) {
    result.clock_valid = false;
    return result;
  }
  Prune(now);
  observed_at_ = now;
  result.warming_up = !Expired(started_at_, now);
  result.window_seconds = result.warming_up
      ? std::chrono::duration<double>(now - started_at_).count()
      : std::chrono::duration<double>(kWindow).count();
  result.stale = last_frame_at_ && Expired(*last_frame_at_, now);
  result.capacity_limited = last_capacity_loss_at_.has_value();
  result.retained_frames = size_;
  std::array<double, kCapacity> timings{};
  for (std::size_t i = 0; i < size_; ++i) {
    const auto& sample = samples_[(first_ + i) % kCapacity];
    AddCount(sample.serialized_bytes, result.serialized_bytes, result.counters_overflowed);
    AddCount(sample.sampled_cells, result.sampled_cells, result.counters_overflowed);
    AddCount(sample.reused_cells, result.reused_cells, result.counters_overflowed);
    timings[i] = sample.frame_ms;
  }
  if (result.capacity_limited || result.counters_overflowed) return result;
  if (result.window_seconds > 0.0) {
    result.rendered_fps = static_cast<double>(size_) / result.window_seconds;
    result.serialized_bytes_per_second =
        static_cast<double>(result.serialized_bytes) / result.window_seconds;
  }
  const long double cells = static_cast<long double>(result.sampled_cells) +
                            static_cast<long double>(result.reused_cells);
  if (cells > 0.0L)
    result.cell_reuse_fraction = static_cast<double>(result.reused_cells / cells);
  if (size_) {
    // Heap operations use only the supplied fixed array; no temporary vector.
    auto end = timings.begin() + static_cast<std::ptrdiff_t>(size_);
    std::make_heap(timings.begin(), end);
    std::sort_heap(timings.begin(), end);
    const auto rank = (95u * (size_ - 1u) + 99u) / 100u;  // ceil(.95*(N-1))
    result.frame_p95_ms = timings[rank];
  }
  return result;
}

}  // namespace asciiomium::runtime
