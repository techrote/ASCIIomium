#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>

#include "app/build_info.h"
#include "browser/browser_commands.h"
#include "browser/cef_pointer_translator.h"
#include "browser_interaction_probe.h"
#include "browser/cef_runtime_session.h"
#include "browser/private_process.h"
#include "browser/runtime_app.h"
#include "include/cef_request_context.h"
#include "include/cef_values.h"

namespace {
using namespace asciiomium::browser;
using Clock = std::chrono::steady_clock;

void WriteIdentityFields(std::ostream& out) {
  const auto info = asciiomium::GetBuildInfo();
  out << "\"source_revision\":\"" << info.source_revision
      << "\",\"source_tree\":\"" << info.source_tree
      << "\",\"source_identity_available\":" << (info.source_identity_available ? "true" : "false")
      << ",\"source_dirty\":" << (info.source_dirty ? "true" : "false")
      << ",\"build_configuration\":\"" << info.build_type
      << "\",\"cef_compile_version\":\"" << info.cef_compile_version
      << "\",\"cef_runtime_matches_headers\":" << (info.cef_runtime_matches_headers ? "true" : "false");
}

// Synthetic devices make the denial test independent of runner hardware.
// There is deliberately no fake-UI/permission-grant switch. Production live
// browsing never uses this probe-only app.
class ProbeApp final : public CefApp {
 public:
  void OnBeforeCommandLineProcessing(const CefString&,
      CefRefPtr<CefCommandLine> command_line) override {
    ApplyRuntimeCommandLinePolicy(command_line);
    command_line->AppendSwitch("use-fake-device-for-media-stream");
  }
 private:
  IMPLEMENT_REFCOUNTING(ProbeApp);
};

bool LoopbackOrigin(std::string_view origin) {
  constexpr std::string_view http = "http://127.0.0.1:";
  constexpr std::string_view https = "https://127.0.0.1:";
  if (origin.starts_with(http)) origin.remove_prefix(http.size());
  else if (origin.starts_with(https)) origin.remove_prefix(https.size());
  else return false;
  unsigned port = 0;
  const auto parsed = std::from_chars(origin.data(), origin.data() + origin.size(), port);
  return !origin.empty() && parsed.ec == std::errc{} &&
         parsed.ptr == origin.data() + origin.size() && port > 0 && port <= 65535;
}

void Require(bool condition, const std::string& message) {
  if (!condition) throw std::runtime_error(message);
}

bool PumpUntil(CefRefPtr<OsrClient> client, const std::function<bool()>& condition,
               int milliseconds = 12000) {
  const auto deadline = Clock::now() + std::chrono::milliseconds(milliseconds);
  while (Clock::now() < deadline) {
    CefDoMessageLoopWork();
    if (client->callback_failed()) return false;
    if (condition()) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  return false;
}

// Probe-only, bounded readiness handshake. Both loopback targets occupy the
// same known rectangle. Retry only non-activating pointer moves until the
// renderer acknowledges hit-test readiness. Send exactly one press/release
// pair and preserve partial observations even when qualification fails.
struct TrustedGesture {
  bool hover = false, press = false, click = false;
};

void ClickTrusted(CefRefPtr<OsrClient> client, std::string_view fixture,
                  TrustedGesture& observed,
                  const std::function<bool(std::string_view)>& clicked) {
  const std::string hover_title = "HOVER:" + std::string(fixture);
  const std::string press_title = "PRESS:" + std::string(fixture);
  CefPointerDispatch gesture{};
  gesture.kind = CefPointerDispatchKind::Move;
  auto next_move = Clock::now();
  bool alternate = false;
  observed.hover = PumpUntil(client, [&] {
    if (client->MainTitle() == hover_title) return true;
    if (Clock::now() >= next_move) {
      gesture.event.x = alternate ? 40 : 42;
      gesture.event.y = 30;
      alternate = !alternate;
      Require(client->SendPointerEvent(gesture), "trusted pointer move rejected");
      next_move = Clock::now() + std::chrono::milliseconds(100);
    }
    return false;
  });
  Require(observed.hover, std::string(fixture) + " did not acknowledge trusted pointer move");
  gesture.kind = CefPointerDispatchKind::Click;
  gesture.button = asciiomium::input::PointerButton::Left;
  gesture.click_count = 1;
  gesture.mouse_up = false;
  gesture.event.modifiers = EVENTFLAG_LEFT_MOUSE_BUTTON;
  Require(client->SendPointerEvent(gesture), "trusted pointer press rejected");
  observed.press = PumpUntil(client, [&] {
    return client->MainTitle() == press_title;
  });
  // Always release the single press, including the missing-ack case.
  gesture.mouse_up = true;
  gesture.event.modifiers = 0;
  Require(client->SendPointerEvent(gesture), "trusted pointer release rejected");
  Require(observed.press, std::string(fixture) + " did not acknowledge trusted pointer press");
  observed.click = PumpUntil(client, [&] { return clicked(client->MainTitle()); });
  Require(observed.click, std::string(fixture) + " did not acknowledge trusted click");
}

// Parse only the test fixture's bounded vocabulary. A page title is never
// copied into an evidence report, even when a permission request fails.
constexpr std::array<std::string_view, 4> kPolicyKeys{
    "popup=", "notification=", "geolocation=", "media="};
bool ReadPolicyResults(std::string_view title, std::array<std::string, 4>& results) {
  constexpr std::string_view prefix = "CLICK:policies:";
  if (!title.starts_with(prefix)) return false;
  title.remove_prefix(prefix.size());
  std::array<std::string, 4> next;
  for (std::size_t i = 0; i < kPolicyKeys.size(); ++i) {
    if (!title.starts_with(kPolicyKeys[i])) return false;
    title.remove_prefix(kPolicyKeys[i].size());
    const auto delimiter = title.find(';');
    if ((i + 1 == kPolicyKeys.size()) != (delimiter == std::string_view::npos)) return false;
    const auto value = title.substr(0, delimiter);
    if (value != "pending" && value != "denied" && value != "not-denied" &&
        value != "error" && value != "timeout") return false;
    next[i] = value;
    if (delimiter != std::string_view::npos) title.remove_prefix(delimiter + 1);
  }
  results = std::move(next);
  return true;
}

int Probe(int argc, char** argv, const CefMainArgs& main_args, CefRefPtr<CefApp> app) {
  std::filesystem::path profile_path, downloads, default_downloads, report;
  std::string origin, scenario, run_id;
  bool private_mode = false;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--private") { private_mode = true; continue; }
    Require(i + 1 < argc, "missing probe argument");
    const std::string value = argv[++i];
    if (arg == "--origin") origin = value;
    else if (arg == "--scenario") scenario = value;
    else if (arg == "--run-id") run_id = value;
    else if (arg == "--profile") profile_path = value;
    else if (arg == "--downloads") downloads = value;
    else if (arg == "--default-download-directory") default_downloads = value;
    else if (arg == "--report") report = value;
    else throw std::runtime_error("unknown probe argument");
  }
  if (!PrivateWorkerRoot().empty()) report = PrivateWorkerRoot() / kPrivateWorkerReportFilename;
  Require(LoopbackOrigin(origin),
          "qualification probe is restricted to loopback fixtures");
  Require(!scenario.empty() && !report.empty(), "scenario and report required");
  constexpr std::array<std::string_view, 16> scenarios{
      "storage-write", "storage-read", "storage-empty", "navigation", "policies",
      "download-deny", "download-allow", "creative", "interaction", "tls", "hold", "lifecycle-ready",
      "lifecycle-before-created", "lifecycle-navigation-requested", "lifecycle-held-load",
      "lifecycle-resize-requested"};
  Require(std::find(scenarios.begin(), scenarios.end(), std::string_view(scenario)) != scenarios.end(),
          "unknown probe scenario");
  if (scenario == "lifecycle-held-load") {
    Require(!run_id.empty() && run_id.size() <= 64 &&
            run_id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") == std::string::npos,
            "held-load requires a bounded ASCII run id");
  }
  ProfileSession profile(profile_path, private_mode, ASCIIOMIUM_SOURCE_DIR);
  CefRuntimeSession session(profile);
  CefSettings settings;
  settings.no_sandbox = true;
  settings.windowless_rendering_enabled = true;
  ConfigureProfile(profile, settings);
  Require(session.Initialize(main_args, settings, app), "CefInitialize failed");
  auto frames = std::make_shared<SourceFrameStore>();
  BrowserRuntimeOptions runtime;
  runtime.downloads = downloads;
  CefRefPtr<OsrClient> client(new OsrClient(frames, 640, 360, runtime));
  CefWindowInfo window;
  window.SetAsWindowless(nullptr);
  CefBrowserSettings browser_settings;
  browser_settings.windowless_frame_rate = 30;
  std::string path;
  if (scenario.starts_with("storage-")) path = "/storage?mode=" + scenario.substr(8);
  else if (scenario.starts_with("download-")) path = "/download-page";
  else if (scenario == "policies") path = "/policies";
  else if (scenario == "creative") path = "/creative-lab.html";
  else if (scenario == "interaction") path = "/interaction.html";
  else if (scenario == "lifecycle-held-load") path = "/lifecycle-held/" + run_id;
  else path = "/a";
  Require(CefBrowserHost::CreateBrowser(window, client, origin + path,
      browser_settings, nullptr, nullptr), "CreateBrowser failed");
  session.BrowserCreationStarted(client);
  bool passed = false;
  std::string failure;
  int verified_transitions = 0;
  // Probe-only evidence. Store bounded scalar observations, not URLs/titles
  // or error strings, and retain the final sample even on a timeout.
  bool recovery_attempted = false;
  bool recovery_title_matches = false, recovery_address_matches = false;
  bool recovery_load_complete = false, recovery_idle = false;
  bool recovery_error_text_empty = false, recovery_failed_url_empty = false;
  int recovery_previous_error = 0, recovery_http_status = 0, recovery_error_code = 0;
  std::uint64_t recovery_observations = 0;
  NavigationHttpStatus recovery_http_evidence;
  TrustedGesture download_gesture, policy_gesture;
  std::array<std::string, 4> policy_results{"not-run", "not-run", "not-run", "not-run"};
  std::string creative_result = "not-run";
  qualification::InteractionEvidence interaction;
  std::string lifecycle_phase;
  bool phase_reached = false;
  std::uint64_t resize_baseline_generation = 0;
  int resize_initial_width = 0;
  int resize_initial_height = 0;
  bool resize_requested = false;
  auto write_resize_evidence = [&](std::ostream& out) {
    if (lifecycle_phase != "resize-requested") return;
    out << ",\"resize\":{\"baseline_generation\":" << resize_baseline_generation
        << ",\"initial_width\":" << resize_initial_width
        << ",\"initial_height\":" << resize_initial_height
        << ",\"requested_width\":800,\"requested_height\":450"
        << ",\"request_accepted\":" << (resize_requested ? "true" : "false")
        << ",\"explicit_pump_before_shutdown\":false}";
  };
  try {
    auto wait_page = [&](std::string_view prefix, std::string_view previous = {}) {
      Require(PumpUntil(client, [&] {
        const auto title = client->MainTitle();
        return client->load_complete() && !client->Status().loading &&
               title.starts_with(prefix) && (previous.empty() || title != previous);
      }), "page marker timeout: " + std::string(prefix));
      ++verified_transitions;
    };
    auto navigate = [&](const std::string& text) {
      const auto command = BrowserCommands::Parse(text);
      Require(command.error.empty() && client->Navigate(command), "navigation command rejected");
    };
    if (scenario.starts_with("lifecycle-")) {
      lifecycle_phase = scenario.substr(10);
      if (lifecycle_phase == "before-created") {
        Require(!client->browser_created(), "browser creation unexpectedly completed before the first pump");
      } else if (lifecycle_phase == "held-load") {
        Require(PumpUntil(client, [&] {
          return client->MainTitle() == "LOADING:" + run_id &&
                 client->Status().loading && !client->load_complete();
        }), "held response did not reach an incomplete committed document");
        ++verified_transitions;
      } else {
        Require(lifecycle_phase == "ready" || lifecycle_phase == "navigation-requested" ||
                lifecycle_phase == "resize-requested",
                "unknown lifecycle phase");
        wait_page("PAGE:a:");
        if (lifecycle_phase == "navigation-requested") {
          // Shutdown follows this accepted request with no intervening pump.
          // This proves the queued-navigation path, not a network-start event.
          navigate("open " + origin + "/b");
        } else if (lifecycle_phase == "resize-requested") {
          Require(PumpUntil(client, [&] {
            return frames->SnapshotState().view_generation > 0;
          }), "resize shutdown has no initial paint");
          const auto initial = frames->SnapshotView();
          resize_baseline_generation = initial.generation;
          resize_initial_width = initial.width;
          resize_initial_height = initial.height;
          Require(initial.valid() && initial.width == 640 && initial.height == 360,
                  "resize shutdown has no valid initial viewport");
          resize_requested = client->Resize(800, 450);
          Require(resize_requested, "resize shutdown request was rejected");
          // No explicit CEF pump occurs between this request and Shutdown.
          // A target-size paint is deliberately not required for this phase.
        }
      }
      phase_reached = true;
    } else if (scenario.starts_with("storage-")) {
      Require(PumpUntil(client, [&] {
        return client->MainTitle().starts_with("PASS:") || client->MainTitle().starts_with("FAIL:");
      }), "storage page did not complete asynchronous IndexedDB transaction");
      Require(client->MainTitle() == "PASS:" + scenario, "storage fixture failed");
      ++verified_transitions;
    } else if (scenario == "navigation") {
      wait_page("PAGE:a:");
      navigate("open " + origin + "/b"); wait_page("PAGE:b:");
      navigate("back"); wait_page("PAGE:a:");
      Require(client->Status().can_go_forward, "forward history missing");
      navigate("forward"); wait_page("PAGE:b:");
      auto before = client->MainTitle();
      navigate("reload"); wait_page("PAGE:b:", before);
      before = client->MainTitle();
      navigate("hard-reload"); wait_page("PAGE:b:", before);
      navigate("open " + origin + "/slow");
      Require(PumpUntil(client, [&] { return client->Status().loading; }), "slow load never started");
      PumpUntil(client, [] { return false; }, 150);
      navigate("stop");
      Require(PumpUntil(client, [&] { return !client->Status().loading; }), "stop did not end loading");
      Require(client->load_error_code() == 0, "StopLoad incorrectly treated ERR_ABORTED as fatal");
      navigate("open " + origin + "/redirect"); wait_page("PAGE:a:");
      navigate("open " + origin + "/network-error");
      Require(PumpUntil(client, [&] { return client->load_error_code() != 0; }), "network failure not reported");
      // The distinct title, address notification, load completion and HTTP
      // result can become observable in different owner-pump iterations.
      // Require all former assertions together within the existing bounded
      // wait, not a title-only early return followed by a one-shot sample.
      recovery_previous_error = client->load_error_code();
      recovery_attempted = true;
      const std::string recovery_url = origin + "/recovered";
      navigate("open " + recovery_url);
      const bool recovered = PumpUntil(client, [&] {
        const auto state = client->Status();
        ++recovery_observations;
        recovery_title_matches = !state.title_truncated && state.title.starts_with("PAGE:recovered:");
        recovery_address_matches = !state.url_truncated && state.url == recovery_url;
        recovery_load_complete = client->load_complete();
        recovery_idle = !state.loading;
        recovery_http_status = client->http_status_code();
        recovery_http_evidence = client->http_status_evidence();
        recovery_error_code = client->load_error_code();
        recovery_error_text_empty = client->load_error_text().empty();
        recovery_failed_url_empty = client->failed_url().empty();
        return recovery_title_matches && recovery_address_matches &&
            recovery_load_complete && recovery_idle && recovery_http_status == 200 &&
            recovery_error_code == 0 && recovery_error_text_empty && recovery_failed_url_empty;
      });
      Require(recovered, "recovery did not converge to the expected committed successful page (see navigation_recovery evidence)");
      ++verified_transitions;
    } else if (scenario == "interaction") {
      qualification::InteractionProbe interaction_probe(client, frames, origin, interaction);
      interaction_probe.Run();
      verified_transitions += 1 + 2 * interaction.repeated_navigation_cycles;
    } else if (scenario == "policies") {
      wait_page("READY:policies");
      Require(PumpUntil(client, [&] { return frames->SnapshotState().view_generation > 0; }), "policy page has no paint");
      ClickTrusted(client, "policies", policy_gesture, [&](std::string_view title) {
        return ReadPolicyResults(title, policy_results);
      });
      Require(PumpUntil(client, [&] {
        if (!ReadPolicyResults(client->MainTitle(), policy_results)) return false;
        return std::none_of(policy_results.begin(), policy_results.end(),
                            [](const auto& result) { return result == "pending"; });
      }), "policy JS promises did not settle (see policy_results)");
      Require(std::all_of(policy_results.begin(), policy_results.end(),
                         [](const auto& result) { return result == "denied"; }),
              "page observed a policy grant or an unqualified denial (see policy_results)");
      Require(PumpUntil(client, [&] {
        const auto state = client->Status();
        return state.denied_popups > 0 && state.denied_permissions > 0 &&
               state.denied_media > 0;
      }), "required explicit host denial callbacks not all observed");
    } else if (scenario.starts_with("download-")) {
      wait_page("READY:download");
      if (!default_downloads.empty()) {
        // Bound Chromium's fallback directory so a broken default-deny policy
        // cannot pass by writing somewhere outside the evidence inventory.
        const auto value = CefValue::Create();
        value->SetString(std::filesystem::absolute(default_downloads).wstring());
        CefString error;
        Require(CefRequestContext::GetGlobalContext()->SetPreference(
            "download.default_directory", value, error), "cannot bound default download directory");
      }
      Require(PumpUntil(client, [&] { return frames->SnapshotState().view_generation > 0; }), "download page has no paint");
      ClickTrusted(client, "download", download_gesture, [](std::string_view title) {
        return title == "CLICK:download";
      });
      const bool allowed = scenario == "download-allow";
      Require(PumpUntil(client, [&] { const auto state = client->Status();
        return allowed ? state.completed_downloads > 0 : state.denied_downloads > 0;
      }), "download policy result missing");
      if (!allowed) {
        PumpUntil(client, [] { return false; }, 300);
        Require(client->Status().completed_downloads == 0, "denied download completed");
      }
      // Python additionally checks actual file contents and no writes on denial.
    } else if (scenario == "creative") {
      // Only this bounded loopback fixture can contribute capability evidence.
      Require(PumpUntil(client, [&] {
        return client->load_complete() && client->MainTitle().starts_with("CREATIVE:canvas=");
      }, 20000), "creative capability observations did not settle");
      const auto title = client->MainTitle();
      // Preserve a strict bounded vocabulary of all five capability outcomes,
      // including adverse evidence. Never serialize an arbitrary page title.
      std::string_view rest(title);
      bool syntax = rest.starts_with("CREATIVE:");
      if (syntax) rest.remove_prefix(9);
      bool valid = syntax;
      for (const auto* key : {"canvas=", "video=", "audio=", "webgl=", "webgpu="}) {
        if (!syntax || !rest.starts_with(key)) { syntax = false; break; }
        rest.remove_prefix(std::char_traits<char>::length(key));
        const auto delimiter = rest.find(';');
        const auto value = rest.substr(0, delimiter);
        if (value != "pass" && value != "fail" && value != "timeout" &&
            value != "unavailable") { syntax = false; break; }
        const bool gpu = std::string_view(key).starts_with("web");
        valid = valid && (value == "pass" || (gpu && value == "unavailable"));
        if (std::string_view(key) == "webgpu=") {
          if (delimiter != std::string_view::npos) syntax = false;
          rest = {};
        } else {
          if (delimiter == std::string_view::npos) { syntax = false; break; }
          rest.remove_prefix(delimiter + 1);
        }
      }
      creative_result = syntax ? title.substr(9) : "invalid-or-failed";
      Require(syntax && valid, "creative capability result: " + creative_result);
      Require(PumpUntil(client, [&] {
        return frames->SnapshotState().view_generation >= 3;
      }), "creative fixture did not produce successive OSR paints");
      ++verified_transitions;
    } else if (scenario == "tls") {
      Require(PumpUntil(client, [&] { return client->load_error_code() != 0; }), "invalid TLS certificate was not rejected");
      Require(!client->MainTitle().starts_with("PAGE:"), "untrusted HTTPS page executed");
      Require(client->Status().denied_certificates > 0, "certificate policy callback not exercised");
    } else if (scenario == "hold") {
      wait_page("PAGE:a:");
      // A bounded helper process lets Python verify real process ownership.
      std::ofstream(report.string() + ".ready") << "ready";
      PumpUntil(client, [] { return false; }, 6000);
    } else throw std::runtime_error("unknown scenario");
    passed = !client->callback_failed();
  } catch (const std::exception& error) { failure = error.what(); }
  const auto status = client->Status();
  const bool browser_created_before_shutdown = client->browser_created();
  if (!lifecycle_phase.empty()) {
    // Preserve the reached phase even if shutdown later exhausts its deadline.
    // The private supervisor finalizes cleanup only after the process tree exits.
    if (report.has_parent_path()) std::filesystem::create_directories(report.parent_path());
    std::ofstream checkpoint(report);
    Require(static_cast<bool>(checkpoint), "cannot open lifecycle checkpoint");
    checkpoint << "{\"schema\":\"asciiomium-runtime-probe-v1\",\"scenario\":\"" << scenario
        << "\",\"passed\":false,\"closed_cleanly\":false,\"profile_cleanup\":false"
        << ",\"profile_cleanup_deferred\":true,\"profile_cleanup_error\":0,\"profile_cleanup_attempts\":0"
        << ",\"private\":" << (private_mode ? "true" : "false")
        << ",\"probe_stage\":\"before-shutdown\",\"lifecycle_phase\":\"" << lifecycle_phase
        << "\",\"phase_reached\":" << (phase_reached ? "true" : "false")
        << ",\"browser_created_before_shutdown\":" << (browser_created_before_shutdown ? "true" : "false");
    write_resize_evidence(checkpoint);
    checkpoint << ',';
    checkpoint << "\"callbacks\":";
    WriteCallbackStatusJson(checkpoint, client->callback_status());
    checkpoint << ',';
    WriteIdentityFields(checkpoint);
    checkpoint << "}\n";
    checkpoint.close();
    Require(static_cast<bool>(checkpoint), "cannot finish lifecycle checkpoint");
  }
  client = nullptr;
  CallbackStatus callbacks;
  Require(session.Shutdown(&callbacks), "browser failed to close");
  passed = passed && !callbacks.failed();
  const bool cleaned = profile.Finish();
  Require(cleaned, "profile cleanup failed");
  if (report.has_parent_path()) std::filesystem::create_directories(report.parent_path());
  std::ofstream out(report);
  Require(static_cast<bool>(out), "cannot open probe report");
  out << "{\"schema\":\"asciiomium-runtime-probe-v1\",\"scenario\":\"" << scenario
      << "\",\"passed\":" << (passed ? "true" : "false")
      << ",\"probe_stage\":\"complete\",\"lifecycle_phase\":\"" << lifecycle_phase
      << "\",\"phase_reached\":" << (phase_reached ? "true" : "false")
      << ",\"browser_created_before_shutdown\":" << (browser_created_before_shutdown ? "true" : "false")
      << ",\"closed_cleanly\":true,\"profile_cleanup\":" << (profile.cleanup_deferred() ? "false" : "true")
      << ",\"profile_cleanup_deferred\":" << (profile.cleanup_deferred() ? "true" : "false")
      << ",\"profile_cleanup_error\":" << profile.cleanup_error_code()
      << ",\"private\":" << (private_mode ? "true" : "false")
      << ",\"profile_cleanup_attempts\":" << profile.cleanup_attempts()
      << ",\"verified_page_transitions\":" << verified_transitions
      << ",\"download_hover_observed\":" << (download_gesture.hover ? "true" : "false")
      << ",\"download_press_observed\":" << (download_gesture.press ? "true" : "false")
      << ",\"download_click_observed\":" << (download_gesture.click ? "true" : "false")
      << ",\"policy_hover_observed\":" << (policy_gesture.hover ? "true" : "false")
      << ",\"policy_press_observed\":" << (policy_gesture.press ? "true" : "false")
      << ",\"policy_click_observed\":" << (policy_gesture.click ? "true" : "false")
      << ",\"policy_results\":{\"popup\":\"" << policy_results[0]
      << "\",\"notification\":\"" << policy_results[1]
      << "\",\"geolocation\":\"" << policy_results[2]
      << "\",\"media\":\"" << policy_results[3] << "\"}"
      << ",\"creative_result\":\"" << creative_result << "\""
      << ",\"denied_popups\":" << status.denied_popups
      << ",\"denied_permissions\":" << status.denied_permissions
      << ",\"denied_media\":" << status.denied_media
      << ",\"denied_downloads\":" << status.denied_downloads
      << ",\"completed_downloads\":" << status.completed_downloads
      << ",\"denied_certificates\":" << status.denied_certificates;
  write_resize_evidence(out);
  if (scenario == "interaction") {
    out << ",\"interaction\":";
    interaction.WriteJson(out);
  }
  if (scenario == "navigation") {
    out << ",\"navigation_recovery\":{\"attempted\":" << (recovery_attempted ? "true" : "false")
        << ",\"previous_error_code\":" << recovery_previous_error
        << ",\"observations\":" << recovery_observations
        << ",\"title_matches\":" << (recovery_title_matches ? "true" : "false")
        << ",\"address_matches\":" << (recovery_address_matches ? "true" : "false")
        << ",\"load_complete\":" << (recovery_load_complete ? "true" : "false")
        << ",\"idle\":" << (recovery_idle ? "true" : "false")
        << ",\"http_status\":" << recovery_http_status
        << ",\"raw_load_end_status\":" << recovery_http_evidence.on_load_end
        << ",\"visible_entry_status\":" << recovery_http_evidence.visible_entry
        << ",\"visible_entry_valid\":" << (recovery_http_evidence.entry_valid ? "true" : "false")
        << ",\"visible_entry_matches_main_frame\":" << (recovery_http_evidence.entry_matches_main_frame ? "true" : "false")
        << ",\"used_visible_entry\":" << (UsesVisibleNavigationEntry(recovery_http_evidence) ? "true" : "false")
        << ",\"error_code\":" << recovery_error_code
        << ",\"error_text_empty\":" << (recovery_error_text_empty ? "true" : "false")
        << ",\"failed_url_empty\":" << (recovery_failed_url_empty ? "true" : "false") << "}";
  }
  out << ",\"callbacks\":";
  WriteCallbackStatusJson(out, callbacks);
  out << ',';
  WriteIdentityFields(out);
  out << "}\n";
  out.close();
  Require(static_cast<bool>(out), "cannot finish probe report");
  if (!failure.empty()) std::cerr << "runtime probe: " << failure << '\n';
  if (callbacks.failed()) std::cerr << "runtime probe callback failure: "
      << CallbackFailureName(callbacks.first_failure) << '\n';
  return passed ? 0 : 1;
}
}  // namespace

int main(int argc, char** argv) {
  CefMainArgs args(GetModuleHandle(nullptr));
  CefRefPtr<CefApp> app(new ProbeApp);
  const int child = CefExecuteProcess(args, app, nullptr);
  if (child >= 0) return child;
  try {
    if (argc == 2 && std::string_view(argv[1]) == "--identity") {
      std::cout << "{\"schema\":\"asciiomium-runtime-probe-identity-v1\",";
      WriteIdentityFields(std::cout);
      std::cout << "}\n";
      return 0;
    }
    InitializePrivateWorker();
    bool private_mode = false;
    std::filesystem::path report;
    for (int i = 1; i < argc; ++i) {
      if (std::string_view(argv[i]) == "--private") private_mode = true;
      if (std::string_view(argv[i]) == "--report" && i + 1 < argc) report = argv[++i];
    }
    if (private_mode && PrivateWorkerRoot().empty()) return RunPrivateProcess(report, ProcessArguments());
    return Probe(argc, argv, args, app);
  }
  catch (const std::exception& error) { std::cerr << "runtime probe: " << error.what() << '\n'; return 1; }
}
