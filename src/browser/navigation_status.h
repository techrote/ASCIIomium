#pragma once

namespace asciiomium::browser {

// Bounded scalar evidence only. URL comparison is performed on the CEF UI
// thread and no navigation entry or page text is retained.
struct NavigationHttpStatus {
  int on_load_end = 0;
  int visible_entry = 0;
  int load_error = 0;
  bool entry_valid = false;
  bool entry_matches_main_frame = false;
  bool load_complete = false;
  bool idle = false;
};

// CEF may report OnLoadEnd(..., 0) without a response head, including a
// back/forward-cache restore. Only a completed, idle, error-free navigation
// may use an actual response code from its matching visible entry. Never
// manufacture success from a title, a URL, a paint, or an unknown status.
[[nodiscard]] constexpr int ResolveNavigationHttpStatus(
    const NavigationHttpStatus& observed) noexcept {
  if (observed.on_load_end != 0) return observed.on_load_end;
  if (observed.load_complete && observed.idle && observed.load_error == 0 &&
      observed.entry_valid && observed.entry_matches_main_frame &&
      observed.visible_entry >= 100 && observed.visible_entry <= 599) {
    return observed.visible_entry;
  }
  return 0;
}

[[nodiscard]] constexpr bool UsesVisibleNavigationEntry(
    const NavigationHttpStatus& observed) noexcept {
  return observed.on_load_end == 0 && ResolveNavigationHttpStatus(observed) != 0;
}

}  // namespace asciiomium::browser
