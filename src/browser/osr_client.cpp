#include "browser/osr_client.h"

#include "browser/cef_pointer_translator.h"
#include "browser/profile_session.h"
#include "browser/bounded_text.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "browser/fixture_observation.h"
#include "include/cef_browser.h"
#include "include/cef_frame.h"
#include "include/cef_navigation_entry.h"

namespace asciiomium::browser {
namespace {

std::u16string_view Utf16View(const CefString& text) noexcept {
  return text.empty() ? std::u16string_view{} :
                       std::u16string_view(text.c_str(), text.length());
}

}  // namespace

OsrClient::OsrClient(std::shared_ptr<SourceFrameStore> frame_store,
                     int initial_width,
                     int initial_height,
                     BrowserRuntimeOptions runtime)
    : frame_store_(std::move(frame_store)),
      width_(std::max(1, initial_width)),
      height_(std::max(1, initial_height)),
      runtime_(std::move(runtime)),
      callback_state_(std::make_shared<CallbackState>()) {}

void OsrClient::GetViewRect(CefRefPtr<CefBrowser>, CefRect& rect) {
  rect = CefRect(0, 0, width_.load(std::memory_order_relaxed),
                 height_.load(std::memory_order_relaxed));
}

bool OsrClient::GetRootScreenRect(CefRefPtr<CefBrowser>, CefRect& rect) {
  GetViewRect(nullptr, rect);
  return true;
}

bool OsrClient::GetScreenPoint(CefRefPtr<CefBrowser>,
                               int view_x,
                               int view_y,
                               int& screen_x,
                               int& screen_y) {
  screen_x = view_x;
  screen_y = view_y;
  return true;
}

bool OsrClient::GetScreenInfo(CefRefPtr<CefBrowser>, CefScreenInfo& screen_info) {
  const int width = width_.load(std::memory_order_relaxed);
  const int height = height_.load(std::memory_order_relaxed);
  screen_info.device_scale_factor = 1.0F;
  screen_info.depth = 32;
  screen_info.depth_per_component = 8;
  screen_info.is_monochrome = false;
  screen_info.rect = CefRect(0, 0, width, height);
  screen_info.available_rect = screen_info.rect;
  return true;
}

void OsrClient::OnPopupShow(CefRefPtr<CefBrowser>, bool show) {
  frame_store_->SetPopupVisible(show);
}

void OsrClient::OnPopupSize(CefRefPtr<CefBrowser>, const CefRect& rect) {
  frame_store_->SetPopupBounds(
      DirtyRect{rect.x, rect.y, rect.width, rect.height});
}

void OsrClient::OnPaint(CefRefPtr<CefBrowser>,
                        PaintElementType type,
                        const RectList& dirty_rects,
                        const void* buffer,
                        int width,
                        int height) {
  callback_state_->Paint([&] {
    if (type != PET_VIEW && type != PET_POPUP)
      throw std::invalid_argument("unsupported CEF paint element");
    const auto converted = ConvertDirtyRects(dirty_rects, width, height);
    if (type == PET_VIEW) {
      // CEF documents CPU OnPaint as width*height*4 bytes, BGRA channel order,
      // tightly packed rows and an upper-left origin. Keep that representation
      // unchanged here; conversion belongs to the renderer boundary.
      frame_store_->UpdateView(buffer, width, height, converted);
    } else {
      frame_store_->UpdatePopup(buffer, width, height, converted);
    }
  });
}

void OsrClient::OnAfterCreated(CefRefPtr<CefBrowser> browser) {
  browser_ = browser;
  browser_created_.store(true, std::memory_order_release);
  // Alloy creation continues using its platform delegate after this callback.
  // CloseBrowser(true) may destroy that delegate synchronously. Preserve an
  // early close request for the owner's next call after the CEF pump returns.
  if (!closing_) browser_->GetHost()->SetFocus(true);
}

void OsrClient::OnBeforeClose(CefRefPtr<CefBrowser>) {
  browser_ = nullptr;
  closed_.store(true, std::memory_order_release);
}

void OsrClient::ResetMainNavigationState() {
  load_complete_.store(false, std::memory_order_release);
  load_error_code_.store(0, std::memory_order_release);
  http_status_code_.store(0, std::memory_order_release);
  {
    std::lock_guard lock(load_error_mutex_);
    load_error_text_.clear();
    failed_url_.clear();
    http_status_evidence_ = {};
  }
  find_query_.clear();
  std::lock_guard lock(display_mutex_);
  status_.notice.clear();
  status_.find_active = false;
  status_.find_final = false;
  status_.find_identifier = status_.find_count = status_.find_ordinal = -1;
  ++status_.revision;
}

void OsrClient::OnLoadStart(CefRefPtr<CefBrowser>,
                            CefRefPtr<CefFrame> frame,
                            cef_transition_type_t) {
  callback_state_->Diagnostic([&] {
    if (frame->IsMain()) ResetMainNavigationState();
  });
}

void OsrClient::OnLoadEnd(CefRefPtr<CefBrowser>,
                          CefRefPtr<CefFrame> frame,
                          int http_status_code) {
  if (!frame || !frame->IsMain()) return;
  callback_state_->Diagnostic([&] {
    {
      std::lock_guard lock(load_error_mutex_);
      http_status_evidence_ = {};
      http_status_evidence_.on_load_end = http_status_code;
      http_status_evidence_.load_complete = true;
      http_status_evidence_.load_error = load_error_code();
    }
    http_status_code_.store(http_status_code, std::memory_order_release);
    load_complete_.store(true, std::memory_order_release);
  });
}

NavigationHttpStatus OsrClient::http_status_evidence() const {
  std::lock_guard lock(load_error_mutex_);
  return http_status_evidence_;
}

void OsrClient::RefreshNavigationHttpStatus(CefRefPtr<CefBrowser> browser) {
  // UI thread, only after OnLoadingStateChange(false). CEF's OnLoadEnd status
  // comes from RenderFrameHost::GetLastResponseHead and can legitimately be 0.
  // The visible navigation entry has Chromium's actual response status. Read
  // it immediately, bind it to the completed main frame, and retain scalars.
  auto observed = http_status_evidence();
  observed.visible_entry = 0;
  observed.entry_valid = false;
  observed.entry_matches_main_frame = false;
  observed.load_complete = load_complete();
  observed.idle = true;
  observed.load_error = load_error_code();
  if (!closing_ && !closed() && browser && observed.load_complete &&
      observed.load_error == 0) {
    const auto frame = browser->GetMainFrame();
    const auto entry = browser->GetHost()->GetVisibleNavigationEntry();
    if (frame && frame->IsMain() && entry && entry->IsValid()) {
      observed.entry_valid = true;
      observed.visible_entry = entry->GetHttpStatusCode();
      const auto entry_url = entry->GetURL();
      const auto frame_url = frame->GetURL();
      observed.entry_matches_main_frame =
          !entry_url.empty() && entry_url.length() <= 8192 &&
          frame_url.length() <= 8192 &&
          Utf16View(entry_url) == Utf16View(frame_url);
    }
  }
  const int effective = ResolveNavigationHttpStatus(observed);
  {
    std::lock_guard lock(load_error_mutex_);
    http_status_evidence_ = observed;
  }
  http_status_code_.store(effective, std::memory_order_release);
}

void OsrClient::OnLoadError(CefRefPtr<CefBrowser>,
                            CefRefPtr<CefFrame> frame,
                            ErrorCode error_code,
                            const CefString& error_text,
                            const CefString& failed_url) {
  if (!frame->IsMain() || error_code == ERR_ABORTED) {
    return;
  }
  load_error_code_.store(static_cast<int>(error_code),
                         std::memory_order_release);
  callback_state_->Diagnostic([&] {
    auto bounded_error = BoundedUtf16Text(Utf16View(error_text), 2048);
    auto bounded_url = BoundedUtf16Text(Utf16View(failed_url), 8192);
    // A clipped authority could conceal a later credential delimiter. Never
    // feed that partial URL to origin extraction or a diagnostic report.
    if (bounded_url.truncated) bounded_url.text.clear();
    std::lock_guard lock(load_error_mutex_);
    load_error_text_.swap(bounded_error.text);
    failed_url_.swap(bounded_url.text);
  });
  callback_state_->Diagnostic([&] {
    Notice("Navigation failed (network/TLS error " +
           std::to_string(static_cast<int>(error_code)) + "). Use Ctrl+Alt+O to open another URL.");
  });
}

void OsrClient::OnTitleChange(CefRefPtr<CefBrowser>,
                              const CefString& title) {
  callback_state_->Diagnostic([&] {
    auto bounded = BoundedUtf16Text(Utf16View(title), 4096);
    std::lock_guard lock(display_mutex_);
    status_.title.swap(bounded.text);
    status_.title_truncated = bounded.truncated;
    ++status_.revision;
    // Titles may subsequently change (focus/scroll), so retain both signals.
    pointer_click_center_observed_ |=
        status_.title.find("pointer-click-center") != std::string::npos;
    pointer_scroll_observed_ |=
        status_.title.find("pointer-scroll") != std::string::npos;
  });
}

bool OsrClient::OnConsoleMessage(CefRefPtr<CefBrowser>,
                                 cef_log_severity_t,
                                 const CefString& message,
                                 const CefString&,
                                 int) {
  // Discard normal page output before allocation or conversion. Both the native
  // input and encoded output must fit, and only the exact complete fixture URL
  // can supply observations. A clipped address cannot acquire that trust.
  if (!runtime_.fixture_observations || message.length() > 16384) return true;
  callback_state_->Diagnostic([&] {
    std::lock_guard lock(display_mutex_);
    if (status_.url_truncated || status_.url != runtime_.fixture_url) return;
    auto bounded = BoundedUtf16Text(Utf16View(message), 16384);
    if (!bounded.truncated && bounded.text.starts_with(kFixtureObservationPrefix))
      latest_fixture_observation_.swap(bounded.text);
  });
  return true;
}

bool OsrClient::Resize(int width, int height) {
  if (closing_ || callback_failed()) return false;
  const int next_width = std::max(1, width);
  const int next_height = std::max(1, height);
  const int previous_width = width_.load(std::memory_order_relaxed);
  const int previous_height = height_.load(std::memory_order_relaxed);
  if (previous_width == next_width && previous_height == next_height) {
    return false;
  }

  width_.store(next_width, std::memory_order_relaxed);
  height_.store(next_height, std::memory_order_relaxed);
  if (browser_) {
    browser_->GetHost()->NotifyScreenInfoChanged();
    browser_->GetHost()->WasResized();
  }
  return true;
}

void OsrClient::SetFocus(bool focused) {
  if (browser_ && !closing_ && !callback_failed()) {
    browser_->GetHost()->SetFocus(focused);
  }
}

std::size_t OsrClient::SendKeyEvents(
    const std::vector<CefKeyEvent>& events) {
  if (!browser_ || closing_ || callback_failed()) {
    return 0;
  }
  for (const auto& event : events) {
    browser_->GetHost()->SendKeyEvent(event);
  }
  return events.size();
}

bool OsrClient::SendPointerEvent(const CefPointerDispatch& dispatch) {
  if (!browser_ || closing_ || callback_failed()) {
    return false;
  }

  auto host = browser_->GetHost();
  switch (dispatch.kind) {
    case CefPointerDispatchKind::Move:
      host->SendMouseMoveEvent(dispatch.event, dispatch.mouse_leave);
      return true;

    case CefPointerDispatchKind::Click: {
      // Windowless browsers need explicit focus when receiving mouse presses.
      if (!dispatch.mouse_up) {
        host->SetFocus(true);
      }
      CefBrowserHost::MouseButtonType button = MBT_LEFT;
      switch (dispatch.button) {
        case asciiomium::input::PointerButton::Left:
          button = MBT_LEFT;
          break;
        case asciiomium::input::PointerButton::Middle:
          button = MBT_MIDDLE;
          break;
        case asciiomium::input::PointerButton::Right:
          button = MBT_RIGHT;
          break;
        case asciiomium::input::PointerButton::None:
          return false;
      }
      host->SendMouseClickEvent(dispatch.event, button, dispatch.mouse_up,
                                dispatch.click_count);
      return true;
    }

    case CefPointerDispatchKind::Wheel:
      host->SendMouseWheelEvent(dispatch.event, dispatch.delta_x,
                                dispatch.delta_y);
      return true;
  }
  return false;
}

std::string OsrClient::MainTitle() const {
  std::lock_guard lock(display_mutex_);
  return status_.title;
}

bool OsrClient::PointerClickCenterObserved() const {
  std::lock_guard lock(display_mutex_);
  return pointer_click_center_observed_;
}

bool OsrClient::PointerScrollObserved() const {
  std::lock_guard lock(display_mutex_);
  return pointer_scroll_observed_;
}

std::string OsrClient::LatestFixtureObservation() const {
  std::lock_guard lock(display_mutex_);
  return latest_fixture_observation_;
}

bool OsrClient::ExecuteMainFrameJavaScript(std::string_view code) {
  if (!browser_ || closing_ || callback_failed()) {
    return false;
  }
  const auto frame = browser_->GetMainFrame();
  if (!frame) {
    return false;
  }
  frame->ExecuteJavaScript(std::string(code), frame->GetURL(), 0);
  return true;
}

void OsrClient::CloseBrowser() {
  closing_ = true;
  // Cancel using a detached bounded list: CEF may deliver callbacks reentrantly.
  const auto downloads = std::move(downloads_);
  downloads_.clear();
  for (const auto& [id, download] : downloads) {
    if (download.callback) download.callback->Cancel();
  }
  if (browser_) {
    browser_->GetHost()->CloseBrowser(true);
  }
}

BrowserStatus OsrClient::Status() const {
  std::lock_guard lock(display_mutex_);
  return status_;
}

void OsrClient::Notice(std::string_view message) noexcept {
  callback_state_->Diagnostic([&] {
    auto bounded = TerminalSafeText(message, 2048);
    std::lock_guard lock(display_mutex_);
    status_.notice.swap(bounded);
    ++status_.revision;
  });
}

bool OsrClient::Navigate(const BrowserCommand& command) {
  if (!browser_ || closing_ || callback_failed()) return false;
  switch (command.action) {
    case BrowserAction::Open:
      if (!IsAllowedNavigation(command.argument)) return false;
      if (const auto frame = browser_->GetMainFrame()) frame->LoadURL(command.argument);
      else return false;
      break;
    case BrowserAction::Back: browser_->GoBack(); break;
    case BrowserAction::Forward: browser_->GoForward(); break;
    case BrowserAction::Reload: browser_->Reload(); break;
    case BrowserAction::HardReload: browser_->ReloadIgnoreCache(); break;
    case BrowserAction::Stop: browser_->StopLoad(); break;
    case BrowserAction::Repaint: {
      // The shared admission guard above rejects pre-create, closing and failed
      // clients. Acceptance means a real CEF view invalidation was requested;
      // callers must still wait for a newer OnPaint generation.
      const auto host = browser_->GetHost();
      if (!host) return false;
      host->Invalidate(PET_VIEW);
      break;
    }
    case BrowserAction::Help:
      Notice("open/back/forward/reload | find/next/prev/clear | zoom-in/out/reset | copy/cut/paste/select-all/undo/redo | render | perf");
      break;
    case BrowserAction::Find:
    case BrowserAction::FindNext:
    case BrowserAction::FindPrevious: {
      auto host = browser_->GetHost();
      if (!host) return false;
      const bool initial = command.action == BrowserAction::Find;
      if (initial) {
        // Validate direct callers as well as the command row. Stop any earlier
        // search before beginning this one; never log the query.
        if (command.argument.empty() ||
            command.argument.size() > BrowserCommands::kMaximumFindBytes ||
            std::any_of(command.argument.begin(), command.argument.end(),
                        [](unsigned char ch) { return ch < 0x20 || ch == 0x7f; }))
          return false;
        {
          std::lock_guard lock(display_mutex_);
          status_.find_active = false;
        }
        host->StopFinding(true);
        find_query_ = command.argument;
      }
      if (find_query_.empty()) { Notice("Use find TEXT first."); break; }
      {
        std::lock_guard lock(display_mutex_);
        status_.find_active = true;
        status_.find_final = false;
        if (initial) status_.find_count = status_.find_ordinal = -1;
        ++status_.find_requests;
        ++status_.revision;
      }
      Notice("Finding...");
      host->Find(find_query_, command.action != BrowserAction::FindPrevious,
                 false, !initial);
      break;
    }
    case BrowserAction::FindClear: {
      auto host = browser_->GetHost();
      if (!host) return false;
      find_query_.clear();
      {
        std::lock_guard lock(display_mutex_);
        status_.find_active = false;
        status_.find_final = false;
        status_.find_count = status_.find_ordinal = -1;
        ++status_.revision;
      }
      host->StopFinding(true);
      Notice("Find cleared.");
      break;
    }
    case BrowserAction::ZoomIn:
    case BrowserAction::ZoomOut:
    case BrowserAction::ZoomReset: {
      auto host = browser_->GetHost();
      if (!host) return false;
      const auto action = command.action == BrowserAction::ZoomIn
          ? CEF_ZOOM_COMMAND_IN : (command.action == BrowserAction::ZoomOut
          ? CEF_ZOOM_COMMAND_OUT : CEF_ZOOM_COMMAND_RESET);
      const bool allowed = host->CanZoom(action);
      if (allowed) host->Zoom(action);
      const double level = host->GetZoomLevel();
      {
        std::lock_guard lock(display_mutex_);
        if (allowed) ++status_.zoom_requests;
        status_.zoom_observed = std::isfinite(level);
        status_.zoom_level = status_.zoom_observed ? level : 0.0;
        ++status_.revision;
      }
      Notice(allowed ? "Browser zoom changed." : "Browser zoom limit/default.");
      break;
    }
    case BrowserAction::Copy:
    case BrowserAction::Cut:
    case BrowserAction::Paste:
    case BrowserAction::SelectAll:
    case BrowserAction::Undo:
    case BrowserAction::Redo: {
      // Explicit user command only. Let CEF perform normal focused-frame
      // editing operations; do not read the clipboard or change permissions.
      const auto frame = browser_->GetFocusedFrame();
      if (!frame) return false;
      switch (command.action) {
        case BrowserAction::Copy: frame->Copy(); break;
        case BrowserAction::Cut: frame->Cut(); break;
        case BrowserAction::Paste: frame->Paste(); break;
        case BrowserAction::SelectAll: frame->SelectAll(); break;
        case BrowserAction::Undo: frame->Undo(); break;
        case BrowserAction::Redo: frame->Redo(); break;
        default: break;
      }
      {
        std::lock_guard lock(display_mutex_);
        ++status_.editing_requests;
        ++status_.revision;
      }
      Notice("Editing command sent to Chromium.");
      break;
    }
    default: return false;
  }
  return true;
}

void OsrClient::OnFindResult(CefRefPtr<CefBrowser> browser, int identifier,
                             int count, const CefRect&, int ordinal, bool final) {
  callback_state_->Diagnostic([&] {
    if (!browser_ || !browser || !browser_->IsSame(browser) || closing_) return;
    int matches = -1, active = -1;
    {
      std::lock_guard lock(display_mutex_);
      if (!status_.find_active || identifier < status_.find_identifier) return;
      status_.find_identifier = identifier;
      if (count >= 0) status_.find_count = count;
      if (ordinal >= 0) status_.find_ordinal = ordinal;
      status_.find_final = final;
      ++status_.find_notifications;
      ++status_.revision;
      matches = status_.find_count;
      active = status_.find_ordinal;
    }
    // The pinned CEF find_handler_unittest.cc expects zero-based ordinals
    // (including 0 for the unique match and 0 for no matches). Preserve
    // the raw callback in evidence, but display a one-based position only
    // for an in-range match. Do not turn absent or invalid data into a hit.
    if (matches >= 0) {
      const auto position = matches == 0 ? std::string("0")
          : active >= 0 && active < matches ? std::to_string(active + 1) : std::string("?");
      Notice("Find " + position + "/" +
             std::to_string(matches) + (final ? "" : " (searching)"));
    }
  });
}

void OsrClient::OnLoadingStateChange(CefRefPtr<CefBrowser> browser, bool loading,
                                    bool back, bool forward) {
  callback_state_->Diagnostic([&] {
    if (!loading) RefreshNavigationHttpStatus(browser);
    std::lock_guard lock(display_mutex_);
    status_.loading = loading;
    status_.can_go_back = back;
    status_.can_go_forward = forward;
    ++status_.revision;
  });
}

void OsrClient::OnAddressChange(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame> frame,
                                 const CefString& url) {
  if (!frame->IsMain()) return;
  callback_state_->Diagnostic([&] {
    auto bounded = BoundedUtf16Text(Utf16View(url), 8192);
    std::lock_guard lock(display_mutex_);
    status_.url.swap(bounded.text);
    status_.url_truncated = bounded.truncated;
    ++status_.revision;
  });
}

bool OsrClient::OnBeforeBrowse(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame> frame,
    CefRefPtr<CefRequest> request, bool, bool) {
  if (closing_) return true;
  bool deny = true;
  callback_state_->Diagnostic([&] {
    if (frame->IsMain() && !IsAllowedNavigationUtf16(Utf16View(request->GetURL()))) {
      {
        std::lock_guard lock(display_mutex_);
        ++status_.denied_protocols;
      }
      Notice("Unsupported navigation/protocol blocked; external applications are never launched.");
    } else {
      // Aggregate loading may stay true across overlapping main navigations.
      // Reset only an accepted main request (and its subsequent commit), never
      // a subframe, denied request, or OnLoadEnd following a real load error.
      if (frame->IsMain()) ResetMainNavigationState();
      deny = false;
    }
  });
  return deny;
}

bool OsrClient::OnOpenURLFromTab(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>,
    const CefString&, cef_window_open_disposition_t disposition, bool) {
  if (disposition == CEF_WOD_CURRENT_TAB) return false;
  {
    std::lock_guard lock(display_mutex_);
    ++status_.denied_popups;
  }
  Notice("New window blocked. Use open URL in the current browser.");
  return true;
}

bool OsrClient::OnBeforePopup(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, int,
    const CefString&, const CefString&, cef_window_open_disposition_t, bool,
    const CefPopupFeatures&, CefWindowInfo&, CefRefPtr<CefClient>&,
    CefBrowserSettings&, CefRefPtr<CefDictionaryValue>&, bool*) {
  {
    std::lock_guard lock(display_mutex_);
    ++status_.denied_popups;
  }
  Notice("Popup blocked. This version has one browser; open its URL explicitly.");
  return true;
}

CefRefPtr<CefResourceRequestHandler> OsrClient::GetResourceRequestHandler(
    CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, CefRefPtr<CefRequest>,
    bool, bool, const CefString&, bool&) { return this; }

void OsrClient::OnProtocolExecution(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>,
    CefRefPtr<CefRequest>, bool& allow_os_execution) {
  allow_os_execution = false;
  {
    std::lock_guard lock(display_mutex_);
    ++status_.denied_protocols;
  }
  Notice("External protocol blocked; no operating-system application was launched.");
}

bool OsrClient::OnCertificateError(CefRefPtr<CefBrowser>, cef_errorcode_t,
    const CefString&, CefRefPtr<CefSSLInfo>, CefRefPtr<CefCallback>) {
  {
    std::lock_guard lock(display_mutex_);
    ++status_.denied_certificates;
  }
  Notice("TLS certificate rejected. Certificate verification cannot be bypassed.");
  return false;
}

bool OsrClient::GetAuthCredentials(CefRefPtr<CefBrowser>, const CefString&, bool,
    const CefString&, int, const CefString&, const CefString&,
    CefRefPtr<CefAuthCallback>) {
  Notice("HTTP/proxy authentication dialog unsupported; request cancelled.");
  return false;
}

bool OsrClient::OnSelectClientCertificate(CefRefPtr<CefBrowser>, bool,
    const CefString&, int, const X509CertificateList&,
    CefRefPtr<CefSelectClientCertificateCallback> callback) {
  callback->Select(nullptr);
  Notice("Client certificate selection unsupported; no certificate supplied.");
  return true;
}

bool OsrClient::OnRequestMediaAccessPermission(CefRefPtr<CefBrowser>,
    CefRefPtr<CefFrame>, const CefString&, uint32_t,
    CefRefPtr<CefMediaAccessCallback> callback) {
  callback->Cancel();
  {
    std::lock_guard lock(display_mutex_);
    ++status_.denied_permissions;
    ++status_.denied_media;
  }
  Notice("Camera/microphone/screen capture permission denied.");
  return true;
}

bool OsrClient::OnShowPermissionPrompt(CefRefPtr<CefBrowser>, uint64_t,
    const CefString&, uint32_t, CefRefPtr<CefPermissionPromptCallback> callback) {
  callback->Continue(CEF_PERMISSION_RESULT_DENY);
  {
    std::lock_guard lock(display_mutex_);
    ++status_.denied_permissions;
  }
  Notice("Browser permission denied (including location, notifications and clipboard prompts).");
  return true;
}

bool OsrClient::CanDownload(CefRefPtr<CefBrowser>, const CefString&, const CefString&) {
  if (!closing_ && !callback_failed() && !runtime_.downloads.empty() &&
      downloads_.size() < 4) return true;
  {
    std::lock_guard lock(display_mutex_);
    ++status_.denied_downloads;
  }
  Notice("Download blocked. Opt in at launch with --downloads DIR (maximum four active downloads).");
  return false;
}

bool OsrClient::OnBeforeDownload(CefRefPtr<CefBrowser>,
    CefRefPtr<CefDownloadItem> item, const CefString&,
    CefRefPtr<CefBeforeDownloadCallback> callback) {
  if (!CanDownload(nullptr, {}, {})) return true;
  try {
    const auto path = AllocateDownload(runtime_.downloads);
    downloads_.emplace(item->GetId(), Download{path, nullptr});
    callback->Continue(path.wstring(), false);
    Notice("Download started in the configured destination (unique directory, download.bin).");
  } catch (const std::exception&) {
    Notice("Download cancelled: destination unavailable.");
  }
  return true;
}

void OsrClient::OnDownloadUpdated(CefRefPtr<CefBrowser>,
    CefRefPtr<CefDownloadItem> item, CefRefPtr<CefDownloadItemCallback> callback) {
  if (closing_ || callback_failed()) { callback->Cancel(); return; }
  callback_state_->Diagnostic([&] {
    const auto found = downloads_.find(item->GetId());
    if (found == downloads_.end()) return;
    found->second.callback = callback;
    if (item->IsComplete()) {
      auto path = CefString(found->second.path.wstring()).ToString();
      const auto notice = "Download complete: " + path;
      {
        std::lock_guard lock(display_mutex_);
        ++status_.completed_downloads;
        status_.last_download.swap(path);
      }
      Notice(notice);
      downloads_.erase(found);
    } else if (item->IsCanceled() || item->IsInterrupted()) {
      Notice("Download cancelled/interrupted; an incomplete file may remain in the configured destination.");
      downloads_.erase(found);
    }
  });
}

bool OsrClient::OnJSDialog(CefRefPtr<CefBrowser>, const CefString&, JSDialogType,
    const CefString&, const CefString&, CefRefPtr<CefJSDialogCallback>, bool& suppress) {
  suppress = true;
  {
    std::lock_guard lock(display_mutex_);
    ++status_.denied_dialogs;
  }
  Notice("JavaScript dialog suppressed; modal prompts are unsupported.");
  return false;
}

bool OsrClient::OnBeforeUnloadDialog(CefRefPtr<CefBrowser>, const CefString&,
    bool, CefRefPtr<CefJSDialogCallback> callback) {
  callback->Continue(true, {});
  Notice("Leaving page; before-unload confirmation is unavailable.");
  return true;
}

bool OsrClient::OnFileDialog(CefRefPtr<CefBrowser>, FileDialogMode,
    const CefString&, const CefString&, const std::vector<CefString>&,
    const std::vector<CefString>&, const std::vector<CefString>&,
    CefRefPtr<CefFileDialogCallback> callback) {
  callback->Cancel();
  {
    std::lock_guard lock(display_mutex_);
    ++status_.denied_dialogs;
  }
  Notice("File picker unsupported; no local file was selected.");
  return true;
}

std::string OsrClient::load_error_text() const {
  std::lock_guard lock(load_error_mutex_);
  return load_error_text_;
}

std::string OsrClient::failed_url() const {
  std::lock_guard lock(load_error_mutex_);
  return failed_url_;
}

std::vector<DirtyRect> OsrClient::ConvertDirtyRects(
    const RectList& rects, int width, int height) const {
  if (rects.size() > kMaxSourceDirtyRects) return {{0, 0, width, height}};
  std::vector<DirtyRect> converted;
  converted.reserve(rects.size());
  for (const auto& rect : rects) {
    converted.push_back(DirtyRect{rect.x, rect.y, rect.width, rect.height});
  }
  return converted;
}

}  // namespace asciiomium::browser
