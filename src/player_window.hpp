#pragma once

#include "mpv_engine.hpp"
#include "torrent_engine.hpp"
#include "webview_host.hpp"
#include "win_common.hpp"

#include <string>
#include <vector>

namespace pebble {

class PlayerWindow {
 public:
  PlayerWindow() = default;
  ~PlayerWindow();

  PlayerWindow(const PlayerWindow&) = delete;
  PlayerWindow& operator=(const PlayerWindow&) = delete;

  [[nodiscard]] Result<> create(HINSTANCE instance, const std::vector<std::wstring>& initial_files);
  void shutdown();

 private:
  static LRESULT CALLBACK main_wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
  static LRESULT CALLBACK overlay_wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);

  LRESULT handle_main_message(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
  LRESULT handle_overlay_message(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);

  void sync_overlay_geometry();
  void apply_dwm_attributes();
  void push_window_state();
  void toggle_maximize();
  void toggle_fullscreen();
  void set_pinned(bool pinned);
  void open_file_dialog();
  void open_subtitle_dialog();
  void open_files_or_torrents(const std::vector<std::wstring>& paths);
  void open_url_or_magnet(std::string_view url);
  void handle_ui_message(const nlohmann::json& msg);
  LRESULT hit_test_resize_edge(POINT client_pt) const;

  HINSTANCE instance_ = nullptr;
  HWND main_hwnd_ = nullptr;
  HWND mpv_hwnd_ = nullptr;
  HWND overlay_hwnd_ = nullptr;

  MpvEngine mpv_;
  TorrentEngine torrent_;
  WebViewHost webview_;

  std::vector<std::wstring> pending_torrent_subtitles_;
  bool torrent_stream_loaded_ = false;

  bool pinned_ = false;
  bool fullscreen_ = false;
  bool maximized_ = false;
  WINDOWPLACEMENT saved_placement_{sizeof(WINDOWPLACEMENT)};
  DWORD saved_style_ = 0;
  std::vector<std::wstring> pending_initial_files_;
  bool ui_ready_ = false;
};

}  // namespace pebble
