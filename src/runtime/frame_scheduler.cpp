#include "runtime/frame_scheduler.h"

#include <algorithm>
#include <stdexcept>

namespace asciiomium::runtime {

namespace {
void ValidateConfiguration(int max_fps, PacingPolicy policy) {
  if (max_fps <= 0 || max_fps > 240) {
    throw std::invalid_argument("frame scheduler max_fps must be in 1..240");
  }
  if (policy != PacingPolicy::CompletionDelay && policy != PacingPolicy::StartDeadline)
    throw std::invalid_argument("invalid frame pacing policy");
}
}  // namespace

const char* PacingPolicyName(PacingPolicy policy) noexcept {
  switch (policy) {
    case PacingPolicy::CompletionDelay: return "completion";
    case PacingPolicy::StartDeadline: return "deadline";
  }
  return "unknown";
}

FrameScheduler::FrameScheduler(int max_fps, PacingPolicy policy)
    : max_fps_(max_fps), policy_(policy) {
  ValidateConfiguration(max_fps_, policy_);
  frame_interval_ = std::chrono::nanoseconds(1'000'000'000LL / max_fps_);
}

void FrameScheduler::ObserveSource(std::uint64_t generation) noexcept {
  if (generation > stats_.latest_source_generation) {
    stats_.latest_source_generation = generation;
  }
}

void FrameScheduler::RequestRefresh() noexcept {
  if (!forced_refresh_pending_) {
    forced_refresh_pending_ = true;
    ++stats_.forced_refreshes;
  }
}

bool FrameScheduler::Ready(TimePoint now) const noexcept {
  if (render_active_) return false;
  const bool has_new_source = stats_.latest_source_generation >
                              stats_.last_rendered_source_generation;
  if (!has_new_source && !forced_refresh_pending_) {
    return false;
  }
  return !has_rendered_ || now >= next_allowed_render_;
}

void FrameScheduler::MarkRenderStarted(TimePoint started_at) {
  if (!Ready(started_at))
    throw std::logic_error("render start requires a ready scheduler slot");
  active_render_started_ = started_at;
  render_active_ = true;
}
void FrameScheduler::CancelRender() noexcept { render_active_ = false; }

void FrameScheduler::MarkRendered(
    TimePoint completed_at,
    std::uint64_t rendered_source_generation) noexcept {
  if (rendered_source_generation > stats_.last_rendered_source_generation) {
    const std::uint64_t previous = stats_.last_rendered_source_generation;
    if (rendered_source_generation > previous + 1) {
      stats_.coalesced_source_generations +=
          rendered_source_generation - previous - 1;
    }
    stats_.last_rendered_source_generation = rendered_source_generation;
  }

  ++stats_.rendered_frames;
  forced_refresh_pending_ = false;
  has_rendered_ = true;
  have_last_start_ = render_active_ && completed_at >= active_render_started_;
  last_render_started_ = have_last_start_ ? active_render_started_ : completed_at;
  last_render_completed_ = completed_at;
  next_allowed_render_ = policy_ == PacingPolicy::StartDeadline && have_last_start_
      ? std::max(last_render_started_ + frame_interval_, completed_at)
      : completed_at + frame_interval_;
  render_active_ = false;
}

void FrameScheduler::MarkEmitted() noexcept {
  ++stats_.emitted_frames;
}

void FrameScheduler::Reconfigure(int max_fps, PacingPolicy policy, TimePoint now) {
  ValidateConfiguration(max_fps, policy);
  if (render_active_)
    throw std::logic_error("cannot reconfigure frame pacing during a render");
  max_fps_ = max_fps;
  policy_ = policy;
  frame_interval_ = std::chrono::nanoseconds(1'000'000'000LL / max_fps_);
  const auto baseline = policy_ == PacingPolicy::StartDeadline && have_last_start_
      ? last_render_started_ : last_render_completed_;
  next_allowed_render_ = has_rendered_
      ? std::max(now, baseline + frame_interval_) : now;
}

}  // namespace asciiomium::runtime
