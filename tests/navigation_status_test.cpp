#include <iostream>

#include "browser/navigation_status.h"

namespace {
using namespace asciiomium::browser;
int failures = 0;
void Require(bool condition, const char* message) {
  if (!condition) { std::cerr << "FAIL: " << message << '\n'; ++failures; }
}

void StatusAuthority() {
  const NavigationHttpStatus recovery{0, 200, 0, true, true, true, true};
  Require(ResolveNavigationHttpStatus(recovery) == 200 &&
          UsesVisibleNavigationEntry(recovery),
          "completed recovery uses actual matching navigation response");

  // These differ in exactly the authority that is absent. In particular a
  // previous successful entry cannot repair a new pending or failed load.
  for (int missing = 0; missing < 5; ++missing) {
    auto observed = recovery;
    if (missing == 0) observed.entry_valid = false;
    if (missing == 1) observed.entry_matches_main_frame = false;
    if (missing == 2) observed.load_complete = false;
    if (missing == 3) observed.idle = false;
    if (missing == 4) observed.load_error = -324;
    Require(ResolveNavigationHttpStatus(observed) == 0 &&
            !UsesVisibleNavigationEntry(observed),
            "missing, stale, pending or failed authority cannot imply success");
  }
  for (const int unknown : {-324, -1, 0, 99, 600, 1000}) {
    auto observed = recovery;
    observed.visible_entry = unknown;
    Require(ResolveNavigationHttpStatus(observed) == 0 &&
            !UsesVisibleNavigationEntry(observed),
            "unknown or invalid visible status remains unknown");
  }
  for (const int response : {100, 204, 301, 404, 500, 599}) {
    auto observed = recovery;
    observed.visible_entry = response;
    Require(ResolveNavigationHttpStatus(observed) == response,
            "visible entry preserves the actual response including HTTP failure");
  }
  for (const int response : {-324, 200, 404, 500}) {
    auto observed = recovery;
    observed.on_load_end = response;
    observed.visible_entry = response == 200 ? 404 : 200;
    Require(ResolveNavigationHttpStatus(observed) == response &&
            !UsesVisibleNavigationEntry(observed),
            "known OnLoadEnd result never changes because of another entry");
  }
  Require(ResolveNavigationHttpStatus({}) == 0 &&
          !UsesVisibleNavigationEntry({}), "new/reset navigation has no status");
}
}  // namespace

int main() {
  StatusAuthority();
  if (failures != 0) return 1;
  std::cout << "navigation HTTP authority tests passed\n";
  return 0;
}
