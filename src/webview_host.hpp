#pragma once

#include "win_common.hpp"

#include <objbase.h>
#include <oleidl.h>
#include <unknwn.h>
#include <WebView2.h>
#include <dcomp.h>
#include <nlohmann/json.hpp>
#include <wrl.h>

#include <filesystem>
#include <functional>
#include <vector>

namespace pebble {

class WebViewHost {
 public:
  using MessageHandler = std::function<void(const nlohmann::json&)>;
  using DropHandler = std::function<void(const std::vector<std::wstring>&)>;
  using DragStateHandler = std::function<void(bool active)>;

  WebViewHost() = default;
  ~WebViewHost();

  WebViewHost(const WebViewHost&) = delete;
  WebViewHost& operator=(const WebViewHost&) = delete;

  [[nodiscard]] Result<> initialize(
      HWND overlay_hwnd,
      std::filesystem::path ui_dir,
      MessageHandler on_message,
      DropHandler on_drop,
      DragStateHandler on_drag_state);

  void shutdown();
  void resize(int width, int height);
  void focus();
  void cancel_mouse_capture();
  void post_json(const nlohmann::json& payload);
  void set_cursor_hidden(bool hidden);

  bool handle_mouse_message(UINT msg, WPARAM wparam, LPARAM lparam);
  bool handle_set_cursor();

 private:
  class DropTarget;

  void setup_composition_visual();
  void on_environment_created(HRESULT hr, ICoreWebView2Environment* env);
  void on_controller_created(HRESULT hr, ICoreWebView2CompositionController* controller);

  HWND overlay_hwnd_ = nullptr;
  std::filesystem::path ui_dir_;
  MessageHandler on_message_;
  DropHandler on_drop_;
  DragStateHandler on_drag_state_;

  Microsoft::WRL::ComPtr<IDCompositionDevice> dcomp_device_;
  Microsoft::WRL::ComPtr<IDCompositionTarget> dcomp_target_;
  Microsoft::WRL::ComPtr<IDCompositionVisual> dcomp_visual_;

  Microsoft::WRL::ComPtr<ICoreWebView2Environment> env_;
  Microsoft::WRL::ComPtr<ICoreWebView2Controller> controller_;
  Microsoft::WRL::ComPtr<ICoreWebView2CompositionController> comp_controller_;
  Microsoft::WRL::ComPtr<ICoreWebView2> webview_;

  Microsoft::WRL::ComPtr<IDropTarget> drop_target_;
  bool ready_ = false;
  std::vector<std::wstring> pending_messages_;
  HCURSOR current_cursor_ = nullptr;
  bool cursor_hidden_ = false;
  POINT last_mouse_pt_{-1, -1};
  bool tracking_mouse_leave_ = false;
};

}  // namespace pebble
