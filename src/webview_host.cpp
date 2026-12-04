#include "webview_host.hpp"

#include <d3d11.h>
#include <oleidl.h>
#include <shellapi.h>
#include <windowsx.h>
#include <wil/com.h>

#include <format>

namespace pebble {

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

// ---------------------------------------------------------------------------
// Win32 IDropTarget for full-path drag-and-drop over DirectComposition overlay
// ---------------------------------------------------------------------------
class WebViewHost::DropTarget final : public IDropTarget {
 public:
  DropTarget(DropHandler on_drop, DragStateHandler on_drag_state)
      : on_drop_(std::move(on_drop)), on_drag_state_(std::move(on_drag_state)) {}

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
    if (!ppv) return E_POINTER;
    if (riid == IID_IUnknown || riid == IID_IDropTarget) {
      *ppv = static_cast<IDropTarget*>(this);
      AddRef();
      return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
  }

  ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_count_; }
  ULONG STDMETHODCALLTYPE Release() override {
    const ULONG c = --ref_count_;
    if (c == 0) delete this;
    return c;
  }

  HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* data_obj, DWORD, POINTL, DWORD* effect) override {
    has_files_ = has_hdrop(data_obj);
    *effect = has_files_ ? DROPEFFECT_COPY : DROPEFFECT_NONE;
    if (has_files_ && on_drag_state_) on_drag_state_(true);
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL, DWORD* effect) override {
    *effect = has_files_ ? DROPEFFECT_COPY : DROPEFFECT_NONE;
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE DragLeave() override {
    has_files_ = false;
    if (on_drag_state_) on_drag_state_(false);
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE Drop(IDataObject* data_obj, DWORD, POINTL, DWORD* effect) override {
    if (on_drag_state_) on_drag_state_(false);
    has_files_ = false;
    *effect = DROPEFFECT_NONE;
    if (!data_obj) return S_OK;

    FORMATETC fmt{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    STGMEDIUM stg{};
    if (SUCCEEDED(data_obj->GetData(&fmt, &stg))) {
      if (auto* hdrop = static_cast<HDROP>(GlobalLock(stg.hGlobal))) {
        const UINT count = DragQueryFileW(hdrop, 0xFFFFFFFF, nullptr, 0);
        std::vector<std::wstring> paths;
        paths.reserve(count);
        for (UINT i = 0; i < count; ++i) {
          const UINT len = DragQueryFileW(hdrop, i, nullptr, 0);
          if (len > 0) {
            std::wstring path(len + 1, L'\0');
            DragQueryFileW(hdrop, i, path.data(), len + 1);
            path.resize(len);
            paths.push_back(std::move(path));
          }
        }
        GlobalUnlock(stg.hGlobal);
        if (!paths.empty() && on_drop_) {
          *effect = DROPEFFECT_COPY;
          on_drop_(paths);
        }
      }
      ReleaseStgMedium(&stg);
    }
    return S_OK;
  }

 private:
  static bool has_hdrop(IDataObject* data_obj) {
    if (!data_obj) return false;
    FORMATETC fmt{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    return data_obj->QueryGetData(&fmt) == S_OK;
  }

  ULONG ref_count_ = 1;
  bool has_files_ = false;
  DropHandler on_drop_;
  DragStateHandler on_drag_state_;
};

// ---------------------------------------------------------------------------
// WebViewHost Implementation
// ---------------------------------------------------------------------------
WebViewHost::~WebViewHost() {
  shutdown();
}

Result<> WebViewHost::initialize(
    HWND overlay_hwnd,
    std::filesystem::path ui_dir,
    MessageHandler on_message,
    DropHandler on_drop,
    DragStateHandler on_drag_state) {
  overlay_hwnd_ = overlay_hwnd;
  ui_dir_ = std::move(ui_dir);
  on_message_ = std::move(on_message);
  on_drop_ = std::move(on_drop);
  on_drag_state_ = std::move(on_drag_state);
  current_cursor_ = LoadCursorW(nullptr, IDC_ARROW);

  // Create DirectComposition device & root visual target on overlay HWND
  ComPtr<ID3D11Device> d3d_device;
  const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
  const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
  HRESULT hr = D3D11CreateDevice(
      nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels, ARRAYSIZE(levels),
      D3D11_SDK_VERSION, &d3d_device, nullptr, nullptr);
  if (FAILED(hr)) {
    hr = D3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, levels, ARRAYSIZE(levels),
        D3D11_SDK_VERSION, &d3d_device, nullptr, nullptr);
  }
  if (FAILED(hr)) {
    return std::unexpected(std::format("D3D11CreateDevice failed: 0x{:08X}", static_cast<uint32_t>(hr)));
  }

  ComPtr<IDXGIDevice> dxgi_device;
  hr = d3d_device.As(&dxgi_device);
  if (FAILED(hr)) {
    return std::unexpected(std::format("QueryInterface(IDXGIDevice) failed: 0x{:08X}", static_cast<uint32_t>(hr)));
  }

  hr = DCompositionCreateDevice(dxgi_device.Get(), IID_PPV_ARGS(&dcomp_device_));
  if (FAILED(hr)) {
    return std::unexpected(std::format("DCompositionCreateDevice failed: 0x{:08X}", static_cast<uint32_t>(hr)));
  }

  hr = dcomp_device_->CreateTargetForHwnd(overlay_hwnd_, TRUE, &dcomp_target_);
  if (FAILED(hr)) {
    return std::unexpected(std::format("CreateTargetForHwnd failed: 0x{:08X}", static_cast<uint32_t>(hr)));
  }

  hr = dcomp_device_->CreateVisual(&dcomp_visual_);
  if (FAILED(hr)) {
    return std::unexpected(std::format("CreateVisual failed: 0x{:08X}", static_cast<uint32_t>(hr)));
  }

  dcomp_target_->SetRoot(dcomp_visual_.Get());
  dcomp_device_->Commit();

  // Register OLE DropTarget on overlay HWND
  auto* raw_drop = new DropTarget(
      [this](const std::vector<std::wstring>& paths) {
        if (on_drop_) on_drop_(paths);
      },
      [this](bool active) {
        post_json({{"type", "drag_state"}, {"active", active}});
        if (on_drag_state_) on_drag_state_(active);
      });
  drop_target_.Attach(raw_drop);
  RegisterDragDrop(overlay_hwnd_, drop_target_.Get());

  // User data directory beside executable / LocalAppData
  wchar_t local_app_data[MAX_PATH]{};
  GetEnvironmentVariableW(L"LOCALAPPDATA", local_app_data, MAX_PATH);
  const auto user_data_dir = std::filesystem::path(local_app_data) / L"PebbleMedia" / L"WebView2";
  std::filesystem::create_directories(user_data_dir);

  hr = CreateCoreWebView2EnvironmentWithOptions(
      nullptr,
      user_data_dir.c_str(),
      nullptr,
      Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
          [this](HRESULT env_hr, ICoreWebView2Environment* env) -> HRESULT {
            on_environment_created(env_hr, env);
            return S_OK;
          })
          .Get());

  if (FAILED(hr)) {
    return std::unexpected(std::format("CreateCoreWebView2EnvironmentWithOptions failed: 0x{:08X}", static_cast<uint32_t>(hr)));
  }

  return {};
}

void WebViewHost::shutdown() {
  if (overlay_hwnd_ && drop_target_) {
    RevokeDragDrop(overlay_hwnd_);
    drop_target_.Reset();
  }
  if (controller_) {
    controller_->Close();
    controller_.Reset();
  }
  comp_controller_.Reset();
  webview_.Reset();
  env_.Reset();
  dcomp_visual_.Reset();
  dcomp_target_.Reset();
  dcomp_device_.Reset();
  ready_ = false;
}

void WebViewHost::on_environment_created(HRESULT hr, ICoreWebView2Environment* env) {
  if (FAILED(hr) || !env) return;
  env_ = env;

  ComPtr<ICoreWebView2Environment3> env3;
  if (FAILED(env_.As(&env3))) return;

  env3->CreateCoreWebView2CompositionController(
      overlay_hwnd_,
      Callback<ICoreWebView2CreateCoreWebView2CompositionControllerCompletedHandler>(
          [this](HRESULT ctrl_hr, ICoreWebView2CompositionController* comp) -> HRESULT {
            on_controller_created(ctrl_hr, comp);
            return S_OK;
          })
          .Get());
}

void WebViewHost::on_controller_created(HRESULT hr, ICoreWebView2CompositionController* comp) {
  if (FAILED(hr) || !comp) return;
  comp_controller_ = comp;

  if (FAILED(comp_controller_.As(&controller_))) return;
  if (FAILED(controller_->get_CoreWebView2(&webview_))) return;

  // Transparent background for DirectComposition alpha blending over libmpv D3D11
  ComPtr<ICoreWebView2Controller2> ctrl2;
  if (SUCCEEDED(controller_.As(&ctrl2))) {
    COREWEBVIEW2_COLOR transparent{0, 0, 0, 0};
    ctrl2->put_DefaultBackgroundColor(transparent);
  }

  // Let our Win32 IDropTarget handle file drops with full local paths
  ComPtr<ICoreWebView2Controller4> ctrl4;
  if (SUCCEEDED(controller_.As(&ctrl4))) {
    ctrl4->put_AllowExternalDrop(FALSE);
  }

  ComPtr<ICoreWebView2Settings> settings;
  if (SUCCEEDED(webview_->get_Settings(&settings))) {
    settings->put_AreDefaultContextMenusEnabled(FALSE);
    settings->put_IsStatusBarEnabled(FALSE);
    settings->put_IsZoomControlEnabled(FALSE);
    ComPtr<ICoreWebView2Settings3> settings3;
    if (SUCCEEDED(settings.As(&settings3))) {
      settings3->put_AreBrowserAcceleratorKeysEnabled(FALSE);
    }
  }

  setup_composition_visual();

  RECT rc{};
  GetClientRect(overlay_hwnd_, &rc);
  resize(rc.right - rc.left, rc.bottom - rc.top);

  EventRegistrationToken token{};
  comp_controller_->add_CursorChanged(
      Callback<ICoreWebView2CursorChangedEventHandler>(
          [this](ICoreWebView2CompositionController* sender, IUnknown*) -> HRESULT {
            HCURSOR cursor = nullptr;
            if (SUCCEEDED(sender->get_Cursor(&cursor))) {
              current_cursor_ = cursor;
              SetCursor(cursor_hidden_ ? nullptr : current_cursor_);
            }
            return S_OK;
          })
          .Get(),
      &token);

  webview_->add_WebMessageReceived(
      Callback<ICoreWebView2WebMessageReceivedEventHandler>(
          [this](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT {
            wil::unique_cotaskmem_string raw;
            if (SUCCEEDED(args->get_WebMessageAsJson(&raw)) && raw) {
              try {
                auto json = nlohmann::json::parse(to_utf8(raw.get()));
                if (on_message_) on_message_(json);
              } catch (...) {
              }
            }
            return S_OK;
          })
          .Get(),
      &token);

  // Map virtual HTTPS origin to ui/ folder so local assets load cleanly
  ComPtr<ICoreWebView2_3> webview3;
  if (SUCCEEDED(webview_.As(&webview3))) {
    webview3->SetVirtualHostNameToFolderMapping(
        L"pebble.ui",
        ui_dir_.c_str(),
        COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW);
    webview_->Navigate(L"https://pebble.ui/index.html");
  } else {
    const auto file_url = std::format(L"file:///{}", (ui_dir_ / L"index.html").wstring());
    webview_->Navigate(file_url.c_str());
  }

  controller_->put_IsVisible(TRUE);
  ready_ = true;

  for (const auto& msg : pending_messages_) {
    webview_->PostWebMessageAsJson(msg.c_str());
  }
  pending_messages_.clear();
}

void WebViewHost::setup_composition_visual() {
  if (!comp_controller_ || !dcomp_visual_ || !dcomp_device_) return;
  comp_controller_->put_RootVisualTarget(dcomp_visual_.Get());
  dcomp_device_->Commit();
}

void WebViewHost::resize(int width, int height) {
  if (controller_) {
    RECT bounds{0, 0, std::max(1, width), std::max(1, height)};
    controller_->put_Bounds(bounds);
  }
}

void WebViewHost::focus() {
  if (controller_) {
    controller_->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
  }
}

void WebViewHost::cancel_mouse_capture() {
  if (GetCapture() == overlay_hwnd_) {
    ReleaseCapture();
  }
  if (comp_controller_) {
    POINT pt{};
    GetCursorPos(&pt);
    ScreenToClient(overlay_hwnd_, &pt);
    comp_controller_->SendMouseInput(
        COREWEBVIEW2_MOUSE_EVENT_KIND_LEFT_BUTTON_UP,
        COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_NONE,
        0,
        pt);
  }
}

void WebViewHost::post_json(const nlohmann::json& payload) {
  const std::wstring wjson = to_wide(payload.dump());
  if (!ready_ || !webview_) {
    pending_messages_.push_back(wjson);
    return;
  }
  webview_->PostWebMessageAsJson(wjson.c_str());
}

void WebViewHost::set_cursor_hidden(bool hidden) {
  if (cursor_hidden_ == hidden) return;
  cursor_hidden_ = hidden;
  if (cursor_hidden_) {
    SetCursor(nullptr);
  } else {
    SetCursor(current_cursor_ ? current_cursor_ : LoadCursorW(nullptr, IDC_ARROW));
  }
}

bool WebViewHost::handle_set_cursor() {
  if (cursor_hidden_) {
    SetCursor(nullptr);
    return true;
  }
  if (current_cursor_) {
    SetCursor(current_cursor_);
    return true;
  }
  if (comp_controller_) {
    SetCursor(LoadCursorW(nullptr, IDC_ARROW));
    return true;
  }
  return false;
}

bool WebViewHost::handle_mouse_message(UINT msg, WPARAM wparam, LPARAM lparam) {
  if (!comp_controller_) return false;

  POINT pt{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
  UINT32 mouse_data = 0;
  COREWEBVIEW2_MOUSE_EVENT_KIND kind{};
  bool handled = true;

  switch (msg) {
    case WM_MOUSEMOVE:
      kind = COREWEBVIEW2_MOUSE_EVENT_KIND_MOVE;
      if (pt.x != last_mouse_pt_.x || pt.y != last_mouse_pt_.y) {
        last_mouse_pt_ = pt;
        if (cursor_hidden_) set_cursor_hidden(false);
      }
      if (!tracking_mouse_leave_) {
        TRACKMOUSEEVENT tme{sizeof(TRACKMOUSEEVENT), TME_LEAVE, overlay_hwnd_, 0};
        TrackMouseEvent(&tme);
        tracking_mouse_leave_ = true;
      }
      break;
    case WM_MOUSELEAVE:
      kind = COREWEBVIEW2_MOUSE_EVENT_KIND_LEAVE;
      tracking_mouse_leave_ = false;
      if (cursor_hidden_) set_cursor_hidden(false);
      pt = {0, 0};
      break;
    case WM_LBUTTONDOWN:
      SetCapture(overlay_hwnd_);
      kind = COREWEBVIEW2_MOUSE_EVENT_KIND_LEFT_BUTTON_DOWN;
      break;
    case WM_LBUTTONUP:
      if (GetCapture() == overlay_hwnd_) ReleaseCapture();
      kind = COREWEBVIEW2_MOUSE_EVENT_KIND_LEFT_BUTTON_UP;
      break;
    case WM_LBUTTONDBLCLK:
      kind = COREWEBVIEW2_MOUSE_EVENT_KIND_LEFT_BUTTON_DOUBLE_CLICK;
      break;
    case WM_RBUTTONDOWN:
      kind = COREWEBVIEW2_MOUSE_EVENT_KIND_RIGHT_BUTTON_DOWN;
      break;
    case WM_RBUTTONUP:
      kind = COREWEBVIEW2_MOUSE_EVENT_KIND_RIGHT_BUTTON_UP;
      break;
    case WM_RBUTTONDBLCLK:
      kind = COREWEBVIEW2_MOUSE_EVENT_KIND_RIGHT_BUTTON_DOUBLE_CLICK;
      break;
    case WM_MBUTTONDOWN:
      kind = COREWEBVIEW2_MOUSE_EVENT_KIND_MIDDLE_BUTTON_DOWN;
      break;
    case WM_MBUTTONUP:
      kind = COREWEBVIEW2_MOUSE_EVENT_KIND_MIDDLE_BUTTON_UP;
      break;
    case WM_MOUSEWHEEL: {
      kind = COREWEBVIEW2_MOUSE_EVENT_KIND_WHEEL;
      mouse_data = static_cast<UINT32>(GET_WHEEL_DELTA_WPARAM(wparam));
      ScreenToClient(overlay_hwnd_, &pt);
      break;
    }
    case WM_MOUSEHWHEEL: {
      kind = COREWEBVIEW2_MOUSE_EVENT_KIND_HORIZONTAL_WHEEL;
      mouse_data = static_cast<UINT32>(GET_WHEEL_DELTA_WPARAM(wparam));
      ScreenToClient(overlay_hwnd_, &pt);
      break;
    }
    default:
      handled = false;
      break;
  }

  if (!handled) return false;

  const auto vkeys = static_cast<COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS>(GET_KEYSTATE_WPARAM(wparam));
  comp_controller_->SendMouseInput(kind, vkeys, mouse_data, pt);
  return true;
}

}  // namespace pebble
