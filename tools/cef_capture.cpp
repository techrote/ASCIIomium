#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "app/resource_paths.h"
#include "app/build_info.h"

#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

#include "browser/osr_client.h"
#include "browser/runtime_app.h"
#include "browser/source_frame.h"
#include "include/cef_app.h"
#include "include/cef_browser.h"
#include "include/cef_version.h"
#include "include/cef_version_info.h"

namespace {

struct Options {
  std::string fixture = "colour-ramps";
  std::string url;
  int width = 640;
  int height = 360;
  int resize_width = 0;
  int resize_height = 0;
  int min_paints = 1;
  int min_rgb_span = 0;
  int timeout_ms = 12000;
  int frame_rate = 30;
  bool freeze = false;
  std::filesystem::path output = "cef-capture.bmp";
  std::filesystem::path report = "cef-capture.json";
};

bool ParsePositiveInt(std::string_view text, int* value) {
  int parsed = 0;
  const auto result =
      std::from_chars(text.data(), text.data() + text.size(), parsed);
  if (result.ec != std::errc{} || result.ptr != text.data() + text.size() ||
      parsed <= 0) {
    return false;
  }
  *value = parsed;
  return true;
}

void PrintUsage() {
  std::cout
      << "Usage: asciiomium_cef_capture [options]\n"
      << "  --fixture NAME          index|flat-ui|colour-ramps|raster-imagery|motion-scroll|input-focus|creative-lab\n"
      << "  --url URL               load an explicit URL instead of a bundled fixture\n"
      << "  --width N --height N    initial OSR view size (default 640x360)\n"
      << "  --resize-width N --resize-height N\n"
      << "                         request one resize after page load completes\n"
      << "  --min-paints N          require at least N PET_VIEW paints (default 1)\n"
      << "  --min-rgb-span N        require colour span 1..255 (default disabled)\n"
      << "  --frame-rate N          CEF windowless frame-rate cap (default 30)\n"
      << "  --timeout-ms N          capture timeout (default 12000)\n"
      << "  --freeze                append ?freeze=1 to bundled fixture URL\n"
      << "  --output FILE.bmp       source-frame diagnostic image\n"
      << "  --report FILE.json      machine-readable capture report\n";
}

bool ParseArgs(int argc, char** argv, Options* options) {
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg(argv[i]);
    if (arg == "--help" || arg == "-h") {
      PrintUsage();
      std::exit(0);
    }
    auto take_string = [&](std::string* destination) -> bool {
      if (i + 1 >= argc) {
        return false;
      }
      *destination = argv[++i];
      return true;
    };
    auto take_path = [&](std::filesystem::path* destination) -> bool {
      if (i + 1 >= argc) {
        return false;
      }
      *destination = std::filesystem::path(argv[++i]);
      return true;
    };
    auto take_int = [&](int* destination) -> bool {
      if (i + 1 >= argc || !ParsePositiveInt(argv[i + 1], destination)) {
        return false;
      }
      ++i;
      return true;
    };

    if (arg == "--fixture") {
      if (!take_string(&options->fixture)) return false;
    } else if (arg == "--url") {
      if (!take_string(&options->url)) return false;
    } else if (arg == "--width") {
      if (!take_int(&options->width)) return false;
    } else if (arg == "--height") {
      if (!take_int(&options->height)) return false;
    } else if (arg == "--resize-width") {
      if (!take_int(&options->resize_width)) return false;
    } else if (arg == "--resize-height") {
      if (!take_int(&options->resize_height)) return false;
    } else if (arg == "--min-paints") {
      if (!take_int(&options->min_paints)) return false;
    } else if (arg == "--min-rgb-span") {
      if (!take_int(&options->min_rgb_span) || options->min_rgb_span > 255)
        return false;
    } else if (arg == "--frame-rate") {
      if (!take_int(&options->frame_rate)) return false;
    } else if (arg == "--timeout-ms") {
      if (!take_int(&options->timeout_ms)) return false;
    } else if (arg == "--output") {
      if (!take_path(&options->output)) return false;
    } else if (arg == "--report") {
      if (!take_path(&options->report)) return false;
    } else if (arg == "--freeze") {
      options->freeze = true;
    } else {
      return false;
    }
  }

  const bool any_resize = options->resize_width > 0 || options->resize_height > 0;
  const bool complete_resize =
      options->resize_width > 0 && options->resize_height > 0;
  return !any_resize || complete_resize;
}

std::string FixtureFileName(std::string_view fixture) {
  if (fixture == "index") return "index.html";
  if (fixture == "flat-ui") return "flat-ui.html";
  if (fixture == "colour-ramps") return "colour-ramps.html";
  if (fixture == "raster-imagery") return "raster-imagery.html";
  if (fixture == "motion-scroll") return "motion-scroll.html";
  if (fixture == "input-focus") return "input-focus.html";
  if (fixture == "creative-lab") return "creative-lab.html";
  return {};
}

bool IsUrlSafeByte(unsigned char ch) {
  return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
         (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.' ||
         ch == '~' || ch == '/' || ch == ':';
}

std::string FileUrl(const std::filesystem::path& path) {
  const auto absolute = std::filesystem::absolute(path);
  const auto u8 = absolute.generic_u8string();
  std::ostringstream encoded;
  encoded << "file:///";
  encoded << std::uppercase << std::hex;
  for (const char8_t byte : u8) {
    const auto ch = static_cast<unsigned char>(byte);
    if (IsUrlSafeByte(ch)) {
      encoded << static_cast<char>(ch);
    } else {
      encoded << '%' << std::setw(2) << std::setfill('0')
              << static_cast<unsigned>(ch) << std::setfill(' ');
    }
  }
  return encoded.str();
}

std::string ResolveUrl(const Options& options) {
  if (!options.url.empty()) {
    return options.url;
  }
  const std::string file = FixtureFileName(options.fixture);
  if (file.empty()) {
    throw std::runtime_error("unknown bundled fixture: " + options.fixture);
  }
  const auto path = asciiomium::BundledFixture(file);
  std::string url = FileUrl(path);
  if (options.freeze) {
    url += "?freeze=1";
  }
  return url;
}

std::string JsonEscape(std::string_view text) {
  std::ostringstream out;
  for (const unsigned char ch : text) {
    switch (ch) {
      case '\"': out << "\\\""; break;
      case '\\': out << "\\\\"; break;
      case '\n': out << "\\n"; break;
      case '\r': out << "\\r"; break;
      case '\t': out << "\\t"; break;
      default:
        if (ch < 0x20) {
          out << "\\u" << std::hex << std::setw(4) << std::setfill('0')
              << static_cast<unsigned>(ch) << std::dec << std::setfill(' ');
        } else {
          out << static_cast<char>(ch);
        }
    }
  }
  return out.str();
}

std::string JoinVersion(int a, int b, int c, int d) {
  std::ostringstream out;
  out << a << '.' << b << '.' << c << '.' << d;
  return out.str();
}

std::string CefRuntimeVersion() {
  std::ostringstream out;
  out << cef_version_info(0) << '.' << cef_version_info(1) << '.'
      << cef_version_info(2);
  return out.str();
}

std::string ChromiumRuntimeVersion() {
  return JoinVersion(cef_version_info(4), cef_version_info(5),
                     cef_version_info(6), cef_version_info(7));
}

void EnsureParentDirectory(const std::filesystem::path& path) {
  if (path.has_parent_path()) {
    std::filesystem::create_directories(path.parent_path());
  }
}

void WriteBmp32(const std::filesystem::path& path,
                const asciiomium::browser::SourceFrameSnapshot& frame) {
  if (!frame.valid()) {
    throw std::runtime_error("cannot write invalid source frame");
  }
  EnsureParentDirectory(path);

  BITMAPFILEHEADER file_header{};
  BITMAPINFOHEADER info_header{};
  info_header.biSize = sizeof(BITMAPINFOHEADER);
  info_header.biWidth = frame.width;
  info_header.biHeight = -frame.height;  // top-down, matching CEF's origin.
  info_header.biPlanes = 1;
  info_header.biBitCount = 32;
  info_header.biCompression = BI_RGB;
  info_header.biSizeImage = static_cast<DWORD>(frame.bgra.size());

  file_header.bfType = 0x4D42;
  file_header.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
  file_header.bfSize = file_header.bfOffBits + info_header.biSizeImage;

  std::ofstream output(path, std::ios::binary);
  if (!output) {
    throw std::runtime_error("unable to open BMP output");
  }
  output.write(reinterpret_cast<const char*>(&file_header), sizeof(file_header));
  output.write(reinterpret_cast<const char*>(&info_header), sizeof(info_header));
  output.write(reinterpret_cast<const char*>(frame.bgra.data()),
               static_cast<std::streamsize>(frame.bgra.size()));
  if (!output) {
    throw std::runtime_error("failed while writing BMP output");
  }
}

struct CaptureEvidence {
  asciiomium::browser::CallbackStatus callback_status;
  bool load_complete = false;
  bool post_load_paint_observed = false;
  bool post_load_request_accepted = false;
  bool repaint_rejected_before_create = false;
  bool repaint_rejected_after_close_request = false;
  const char* post_load_requested_action = "none";
  bool closed_cleanly = false;
  bool resize_requested = false;
  bool resize_observed = false;
  std::uint64_t post_load_baseline_generation = 0;
  int http_status = 0;
  int load_error = 0;
  std::string load_error_text;
  std::string failed_url;
  std::string url;
  asciiomium::browser::SourceFrameSnapshot view;
  asciiomium::browser::PopupFrameSnapshot popup;
  std::size_t view_capacity = 0;
  std::size_t popup_capacity = 0;
};

void WriteReport(const std::filesystem::path& path,
                 const Options& options,
                 const CaptureEvidence& evidence) {
  EnsureParentDirectory(path);
  std::ofstream output(path, std::ios::binary);
  if (!output) {
    throw std::runtime_error("unable to open capture report output");
  }

  const auto build = asciiomium::GetBuildInfo();
  output << "{\n"
         << "  \"schema\":\"asciiomium-cef-capture-v1\",\n"
         << "  \"source_revision\":\"" << JsonEscape(build.source_revision) << "\",\n"
         << "  \"source_tree\":\"" << JsonEscape(build.source_tree) << "\",\n"
         << "  \"source_identity_available\":" << (build.source_identity_available ? "true" : "false") << ",\n"
         << "  \"source_dirty\":" << (build.source_dirty ? "true" : "false") << ",\n"
         << "  \"build_configuration\":\"" << JsonEscape(build.build_type) << "\",\n"
         << "  \"cef_runtime_matches_headers\":" << (build.cef_runtime_matches_headers ? "true" : "false") << ",\n"
         << "  \"cef_compile\":\"" << JsonEscape(CEF_VERSION) << "\",\n"
         << "  \"cef_runtime\":\"" << CefRuntimeVersion() << "\",\n"
         << "  \"chromium_runtime\":\"" << ChromiumRuntimeVersion() << "\",\n"
         << "  \"callbacks\":";
  asciiomium::browser::WriteCallbackStatusJson(output, evidence.callback_status);
  output << ",\n  \"url\":\"" << JsonEscape(evidence.url) << "\",\n"
         << "  \"sandbox\":\"disabled-temporary-direct-executable-bootstrap\",\n"
         << "  \"pixel_contract\":\"BGRA8, tightly packed width*height*4, upper-left origin\",\n"
         << "  \"device_scale_factor\":1.0,\n"
         << "  \"load\":{\"complete\":"
         << (evidence.load_complete ? "true" : "false")
         << ",\"http_status\":" << evidence.http_status
         << ",\"error_code\":" << evidence.load_error
         << ",\"error_text\":\"" << JsonEscape(evidence.load_error_text)
         << "\",\"failed_url\":\"" << JsonEscape(evidence.failed_url)
         << "\"},\n"
         << "  \"repaint_admission\":{\"rejected_before_create\":"
         << (evidence.repaint_rejected_before_create ? "true" : "false")
         << ",\"rejected_after_close_request\":"
         << (evidence.repaint_rejected_after_close_request ? "true" : "false") << "},\n"
         << "  \"post_load_refresh\":{\"baseline_generation\":"
         << evidence.post_load_baseline_generation
         << ",\"requested_action\":\"" << evidence.post_load_requested_action << "\""
         << ",\"request_accepted\":" << (evidence.post_load_request_accepted ? "true" : "false")
         << ",\"observed\":"
         << (evidence.post_load_paint_observed ? "true" : "false") << "},\n"
         << "  \"view\":{\"width\":" << evidence.view.width
         << ",\"height\":" << evidence.view.height
         << ",\"generation\":" << evidence.view.generation
         << ",\"paint_count\":" << evidence.view.paint_count
         << ",\"dirty_rect_count\":" << evidence.view.dirty_rects.size()
         << ",\"rgb_byte_min\":"
         << static_cast<unsigned>(evidence.view.rgb_byte_min)
         << ",\"rgb_byte_max\":"
         << static_cast<unsigned>(evidence.view.rgb_byte_max)
         << ",\"rgb_byte_span\":" << evidence.view.rgb_byte_span()
         << ",\"alpha_min\":" << static_cast<unsigned>(evidence.view.alpha_min)
         << ",\"alpha_max\":" << static_cast<unsigned>(evidence.view.alpha_max)
         << ",\"storage_capacity_bytes\":" << evidence.view_capacity << "},\n"
         << "  \"popup\":{\"visible\":"
         << (evidence.popup.visible ? "true" : "false")
         << ",\"x\":" << evidence.popup.bounds.x
         << ",\"y\":" << evidence.popup.bounds.y
         << ",\"width\":" << evidence.popup.width
         << ",\"height\":" << evidence.popup.height
         << ",\"generation\":" << evidence.popup.generation
         << ",\"paint_count\":" << evidence.popup.paint_count
         << ",\"storage_capacity_bytes\":" << evidence.popup_capacity << "},\n"
         << "  \"resize\":{\"requested\":"
         << (evidence.resize_requested ? "true" : "false")
         << ",\"observed\":" << (evidence.resize_observed ? "true" : "false")
         << ",\"target_width\":" << options.resize_width
         << ",\"target_height\":" << options.resize_height << "},\n"
         << "  \"bounded_frame_model\":\"one newest view buffer plus one newest popup buffer; no frame queue\",\n"
         << "  \"closed_cleanly\":"
         << (evidence.closed_cleanly ? "true" : "false") << "\n"
         << "}\n";
  output.close();
  if (!output) throw std::runtime_error("failed while writing capture report");
}

bool PumpUntil(CefRefPtr<asciiomium::browser::OsrClient> client,
               std::chrono::steady_clock::time_point deadline,
               const std::function<bool()>& predicate) {
  while (std::chrono::steady_clock::now() < deadline) {
    CefDoMessageLoopWork();
    if (client->callback_failed()) return false;
    if (predicate()) {
      return true;
    }
    if (client->load_error_code() != 0) {
      return false;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  return !client->callback_failed() && predicate();
}

int BrowserProcessMain(const Options& options, const CefMainArgs& main_args,
                       CefRefPtr<CefApp> app) {
  CefSettings settings;
  settings.windowless_rendering_enabled = true;
  settings.multi_threaded_message_loop = false;
  settings.external_message_pump = false;

  // Issue #2 intentionally established a direct libcef executable rather than
  // CEF 151's optional Windows bootstrap/client-DLL architecture. The official
  // CEF CMake integration therefore builds this diagnostic with USE_SANDBOX=OFF
  // and the matching runtime setting is required here. This is a documented
  // milestone exception, not the intended long-term security posture.
  settings.no_sandbox = true;
  settings.log_severity = LOGSEVERITY_DISABLE;

  if (!CefInitialize(main_args, settings, app, nullptr)) {
    std::cerr << "CefInitialize failed with exit code " << CefGetExitCode() << '\n';
    return 3;
  }

  int result = 0;
  CaptureEvidence evidence;
  evidence.url = ResolveUrl(options);
  evidence.resize_requested = options.resize_width > 0;

  auto frame_store = std::make_shared<asciiomium::browser::SourceFrameStore>();
  CefRefPtr<asciiomium::browser::OsrClient> client(
      new asciiomium::browser::OsrClient(frame_store, options.width,
                                         options.height));

  asciiomium::browser::BrowserCommand repaint;
  repaint.action = asciiomium::browser::BrowserAction::Repaint;
  evidence.repaint_rejected_before_create = !client->Navigate(repaint);

  CefWindowInfo window_info;
  window_info.SetAsWindowless(nullptr);

  CefBrowserSettings browser_settings;
  browser_settings.windowless_frame_rate = options.frame_rate;
  // Opaque background makes alpha semantics explicit for the baseline. Pages
  // may still paint transparent subcontent, but the final view is expected to
  // be opaque and the captured alpha range is reported for verification.
  browser_settings.background_color = CefColorSetARGB(255, 16, 20, 26);

  if (!CefBrowserHost::CreateBrowser(window_info, client, evidence.url,
                                     browser_settings, nullptr, nullptr)) {
    std::cerr << "CefBrowserHost::CreateBrowser failed\n";
    client = nullptr;
    CefShutdown();
    return 4;
  }

  const auto deadline = std::chrono::steady_clock::now() +
                        std::chrono::milliseconds(options.timeout_ms);

  // A paint can arrive for the empty browser background before navigation has
  // completed. Do not let a later OnLoadEnd retroactively bless that stale
  // image as capture evidence. First wait for main-frame load completion and an
  // initial view paint, then request a fresh paint (or the requested resize).
  // Requiring the first paint before invalidation also makes the two-paint
  // frozen-fixture contract independent of a later animation or idle repaint.
  const bool loaded = PumpUntil(client, deadline, [&]() {
    return client->load_complete() &&
           frame_store->SnapshotState().view_generation > 0;
  });

  evidence.load_complete = client->load_complete();
  evidence.http_status = client->http_status_code();
  evidence.load_error = client->load_error_code();
  evidence.load_error_text = client->load_error_text();
  evidence.failed_url = client->failed_url();

  const auto at_load = frame_store->SnapshotView();
  evidence.post_load_baseline_generation = at_load.generation;

  const int target_width =
      evidence.resize_requested ? options.resize_width : options.width;
  const int target_height =
      evidence.resize_requested ? options.resize_height : options.height;

  if (loaded) {
    // Resize intentionally ignores unchanged geometry. Frozen documents need
    // an explicit CEF invalidation, not an incidental later animation paint,
    // to establish the independent post-load source-frame barrier.
    if (target_width != options.width || target_height != options.height) {
      evidence.post_load_requested_action = "resize";
      evidence.post_load_request_accepted = client->Resize(target_width, target_height);
    } else {
      evidence.post_load_requested_action = "repaint";
      evidence.post_load_request_accepted = client->Navigate(repaint);
    }
  }

  const bool captured = loaded && evidence.post_load_request_accepted && PumpUntil(
      client, deadline,
      [&]() {
        const auto frame = frame_store->SnapshotView();
        const bool fresh_after_load =
            frame.generation > evidence.post_load_baseline_generation;
        const bool correct_size = frame.valid() &&
                                  frame.width == target_width &&
                                  frame.height == target_height;
        return fresh_after_load && correct_size &&
               frame.paint_count >= static_cast<std::uint64_t>(options.min_paints) &&
               frame.rgb_byte_span() >= options.min_rgb_span;
      });

  evidence.view = frame_store->SnapshotView();
  evidence.popup = frame_store->SnapshotPopup();
  evidence.view_capacity = frame_store->ViewStorageCapacityBytes();
  evidence.popup_capacity = frame_store->PopupStorageCapacityBytes();
  evidence.post_load_paint_observed =
      evidence.view.generation > evidence.post_load_baseline_generation;
  evidence.resize_observed =
      !evidence.resize_requested ||
      (evidence.view.valid() && evidence.view.width == target_width &&
       evidence.view.height == target_height &&
       evidence.post_load_paint_observed);

  if (!captured || evidence.load_error != 0 || !evidence.view.valid()) {
    std::cerr << "CEF capture did not reach the requested state"
              << " load_error=" << evidence.load_error
              << " paints=" << evidence.view.paint_count
              << " generation=" << evidence.view.generation
              << " post_load_baseline="
              << evidence.post_load_baseline_generation
              << " size=" << evidence.view.width << 'x' << evidence.view.height
              << " rgb_span=" << evidence.view.rgb_byte_span()
              << " min_rgb_span=" << options.min_rgb_span
              << '\n';
    result = 5;
  } else {
    try {
      WriteBmp32(options.output, evidence.view);
    } catch (const std::exception& error) {
      std::cerr << "Failed to write capture image: " << error.what() << '\n';
      result = 6;
    }
  }

  client->CloseBrowser();
  evidence.repaint_rejected_after_close_request = !client->Navigate(repaint);
  if (!evidence.repaint_rejected_before_create ||
      !evidence.repaint_rejected_after_close_request) {
    std::cerr << "CEF repaint was admitted outside the live browser lifetime\n";
    if (result == 0) result = 10;
  }
  const auto close_deadline = std::chrono::steady_clock::now() +
                              std::chrono::seconds(5);
  while (!client->closed() && std::chrono::steady_clock::now() < close_deadline) {
    CefDoMessageLoopWork();
    client->CloseBrowser();  // Service pending creation after its stack unwinds.
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  evidence.closed_cleanly = client->closed();
  evidence.callback_status = client->callback_status();
  if (!evidence.closed_cleanly) {
    std::cerr << "CEF browser did not close before shutdown deadline\n";
    // CefShutdown is invalid while a browser remains alive. Retain the failure
    // report, then terminate without destroying active CEF-owned state.
    try {
      WriteReport(options.report, options, evidence);
    } catch (const std::exception& error) {
      std::cerr << "Failed to write capture timeout report: " << error.what() << '\n';
    }
    std::_Exit(7);
  }

  const auto callbacks = client->callback_state();
  client = nullptr;
  CefShutdown();
  evidence.callback_status = callbacks->Snapshot();
  if (evidence.callback_status.failed()) {
    std::cerr << "CEF callback failed: "
              << asciiomium::browser::CallbackFailureName(evidence.callback_status.first_failure)
              << "; rejected paints=" << evidence.callback_status.paint_failures
              << ", suppressed paints=" << evidence.callback_status.suppressed_paints << '\n';
    if (result == 0) result = 9;
  }

  try {
    WriteReport(options.report, options, evidence);
  } catch (const std::exception& error) {
    std::cerr << "Failed to write capture report: " << error.what() << '\n';
    if (result == 0) {
      result = 8;
    }
  }

  if (result == 0) {
    std::cout << "CEF OSR capture passed: " << evidence.view.width << 'x'
              << evidence.view.height << " BGRA, paints="
              << evidence.view.paint_count << ", generation="
              << evidence.view.generation << ", post_load_baseline="
              << evidence.post_load_baseline_generation << ", rgb_span="
              << evidence.view.rgb_byte_span() << ", alpha="
              << static_cast<unsigned>(evidence.view.alpha_min) << ".."
              << static_cast<unsigned>(evidence.view.alpha_max)
              << ", popup_paints=" << evidence.popup.paint_count << '\n';
  }
  return result;
}

}  // namespace

int main(int argc, char** argv) {
  CefMainArgs main_args(GetModuleHandle(nullptr));
  CefRefPtr<CefApp> app(new asciiomium::browser::RuntimeApp);

  // The same executable services Chromium renderer/GPU/utility subprocesses.
  const int subprocess_exit = CefExecuteProcess(main_args, app, nullptr);
  if (subprocess_exit >= 0) {
    return subprocess_exit;
  }

  Options options;
  if (!ParseArgs(argc, argv, &options)) {
    PrintUsage();
    return 2;
  }

  try {
    return BrowserProcessMain(options, main_args, app);
  } catch (const std::exception& error) {
    std::cerr << "CEF capture failed: " << error.what() << '\n';
    return 1;
  }
}
