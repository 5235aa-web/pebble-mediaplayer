#include "player_window.hpp"

#include <dwmapi.h>
#include <shobjidl.h>
#include <windowsx.h>
#include <wil/com.h>

#include <format>

namespace pebble {
namespace {

constexpr wchar_t kMainClassName[] = L"PebbleMediaMainWindow";
constexpr wchar_t kMpvHostClassName[] = L"PebbleMediaMpvSurface";
constexpr wchar_t kOverlayClassName[] = L"PebbleMediaOverlayWindow";
constexpr int kResizeBorderPx = 6;

LPCWSTR cursor_for_hit(LRESULT hit) {
  switch (hit) {
    case HTLEFT:
    case HTRIGHT:
      return IDC_SIZEWE;
    case HTTOP:
    case HTBOTTOM:
      return IDC_SIZENS;
    case HTTOPLEFT:
    case HTBOTTOMRIGHT:
      return IDC_SIZENWSE;
    case HTTOPRIGHT:
    case HTBOTTOMLEFT:
      return IDC_SIZENESW;
    default:
      return IDC_ARROW;
  }
}

}  // namespace

PlayerWindow::~PlayerWindow() {
  shutdown();
}

Result<> PlayerWindow::create(HINSTANCE instance, const std::vector<std::wstring>& initial_files) {
  instance_ = instance;
  pending_initial_files_ = initial_files;

  constexpr int kAppIconResourceId = 101;
  auto* big_icon = static_cast<HICON>(LoadImageW(
      instance_, MAKEINTRESOURCEW(kAppIconResourceId), IMAGE_ICON,
      GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
  auto* small_icon = static_cast<HICON>(LoadImageW(
      instance_, MAKEINTRESOURCEW(kAppIconResourceId), IMAGE_ICON,
      GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));

  WNDCLASSEXW main_wc{};
  main_wc.cbSize = sizeof(main_wc);
  main_wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
  main_wc.lpfnWndProc = &PlayerWindow::main_wnd_proc;
  main_wc.hInstance = instance_;
  main_wc.hIcon = big_icon;
  main_wc.hIconSm = small_icon;
  main_wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  main_wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
  main_wc.lpszClassName = kMainClassName;
  RegisterClassExW(&main_wc);

  WNDCLASSEXW mpv_wc{};
  mpv_wc.cbSize = sizeof(mpv_wc);
  mpv_wc.style = CS_OWNDC;
  mpv_wc.lpfnWndProc = DefWindowProcW;
  mpv_wc.hInstance = instance_;
  mpv_wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
  mpv_wc.lpszClassName = kMpvHostClassName;
  RegisterClassExW(&mpv_wc);

  WNDCLASSEXW ov_wc{};
  ov_wc.cbSize = sizeof(ov_wc);
  ov_wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
  ov_wc.lpfnWndProc = &PlayerWindow::overlay_wnd_proc;
  ov_wc.hInstance = instance_;
  ov_wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  ov_wc.lpszClassName = kOverlayClassName;
  RegisterClassExW(&ov_wc);

  // Center initial 1280x760 window on primary monitor work area
  RECT work_area{};
  SystemParametersInfoW(SPI_GETWORKAREA, 0, &work_area, 0);
  const int init_w = std::min(1280, static_cast<int>(work_area.right - work_area.left - 80));
  const int init_h = std::min(760, static_cast<int>(work_area.bottom - work_area.top - 80));
  const int init_x = work_area.left + ((work_area.right - work_area.left) - init_w) / 2;
  const int init_y = work_area.top + ((work_area.bottom - work_area.top) - init_h) / 2;

  const DWORD main_style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
  main_hwnd_ = CreateWindowExW(
      WS_EX_APPWINDOW,
      kMainClassName,
      L"Pebble",
      main_style,
      init_x,
      init_y,
      init_w,
      init_h,
      nullptr,
      nullptr,
      instance_,
      this);

  if (!main_hwnd_) {
    return std::unexpected("Failed to create main window");
  }

  apply_dwm_attributes();
  SetWindowPos(
      main_hwnd_,
      nullptr,
      0,
      0,
      0,
      0,
      SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);

  RECT client{};
  GetClientRect(main_hwnd_, &client);
  mpv_hwnd_ = CreateWindowExW(
      0,
      kMpvHostClassName,
      L"",
      WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
      0,
      0,
      client.right - client.left,
      client.bottom - client.top,
      main_hwnd_,
      nullptr,
      instance_,
      nullptr);

  if (!mpv_hwnd_) {
    return std::unexpected("Failed to create mpv surface window");
  }

  overlay_hwnd_ = CreateWindowExW(
      WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW,
      kOverlayClassName,
      L"",
      WS_POPUP,
      init_x,
      init_y,
      init_w,
      init_h,
      main_hwnd_,
      nullptr,
      instance_,
      this);

  if (!overlay_hwnd_) {
    return std::unexpected("Failed to create DirectComposition overlay window");
  }

  // Show main window immediately so double-clicking feels instantaneous (<20ms)
  ShowWindow(main_hwnd_, SW_SHOW);
  UpdateWindow(main_hwnd_);
  SetForegroundWindow(main_hwnd_);
  ShowWindow(overlay_hwnd_, SW_SHOWNOACTIVATE);
  sync_overlay_geometry();

  // Initialize libmpv engine on mpv_hwnd_
  MpvEngine::Callbacks mpv_cbs{
      .on_media_loaded = [this]() {
        torrent_stream_loaded_ = true;
        if (!pending_torrent_subtitles_.empty()) {
          for (const auto& sp : pending_torrent_subtitles_) {
            mpv_.add_external_subtitle(sp);
          }
          pending_torrent_subtitles_.clear();
        }
      },
      .on_playback_state = [this](const PlaybackSnapshot& snap) {
        webview_.post_json({
            {"type", "playback_state"},
            {"playing", snap.playing},
            {"currentTime", snap.current_time},
            {"duration", snap.duration},
            {"volume", snap.volume},
            {"muted", snap.muted},
            {"speed", snap.speed},
            {"buffered", snap.buffered},
        });
      },
      .on_tracks_updated = [this](const std::vector<TrackOption>& subs,
                                  const std::vector<TrackOption>& audio,
                                  std::string_view active_sub,
                                  std::string_view active_audio) {
        nlohmann::json j_subs = nlohmann::json::array();
        for (const auto& s : subs) {
          j_subs.push_back({{"id", s.id}, {"label", s.label}, {"meta", s.meta}});
        }
        nlohmann::json j_audio = nlohmann::json::array();
        for (const auto& a : audio) {
          j_audio.push_back({{"id", a.id}, {"label", a.label}, {"meta", a.meta}});
        }
        webview_.post_json({
            {"type", "tracks_updated"},
            {"subtitles", std::move(j_subs)},
            {"audio", std::move(j_audio)},
            {"activeSubId", active_sub},
            {"activeAudioId", active_audio},
        });
      },
      .on_telemetry_updated = [this](const TelemetrySnapshot& tel) {
        webview_.post_json({
            {"type", "telemetry_updated"},
            {"decoder", tel.decoder},
            {"stream", tel.stream},
            {"colorSpace", tel.color_space},
            {"toneMap", tel.tone_map},
            {"fps", std::format("{:.3f}", tel.fps)},
            {"droppedFrames", tel.dropped_frames},
            {"audio", tel.audio},
        });
      },
      .on_playlist_updated = [this](const std::vector<PlaylistItem>& items, int active_idx) {
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& it : items) {
          arr.push_back({
              {"id", it.id},
              {"path", it.path},
              {"title", it.title},
              {"meta", it.meta},
              {"duration", it.duration},
              {"lastPos", it.last_pos},
          });
        }
        webview_.post_json({
            {"type", "playlist_updated"},
            {"items", std::move(arr)},
            {"activeIndex", active_idx},
        });
      },
      .on_settings_updated = [this](bool remember_pos) {
        webview_.post_json({
            {"type", "settings_updated"},
            {"rememberPosition", remember_pos},
        });
      },
      .on_file_ready = [this](std::string_view title, std::string_view hdr_label, double duration,
                              const std::vector<ChapterItem>& chaps) {
        nlohmann::json j_chaps = nlohmann::json::array();
        for (const auto& c : chaps) {
          j_chaps.push_back({{"time", c.time}, {"label", c.label}});
        }
        webview_.post_json({
            {"type", "media_loaded"},
            {"title", title},
            {"hdrLabel", hdr_label},
            {"duration", duration},
            {"chapters", std::move(j_chaps)},
        });
      },
      .on_osd = [this](std::string_view text) {
        webview_.post_json({{"type", "host_osd"}, {"text", text}});
      },
      .on_torrent_requested = [this](std::string_view uri_or_path) {
        open_url_or_magnet(uri_or_path);
      },
  };

  if (auto res = mpv_.initialize(mpv_hwnd_, main_hwnd_, std::move(mpv_cbs)); !res) {
    return std::unexpected(res.error());
  }

  TorrentEngine::Callbacks torrent_cbs{
      .on_files_ready = [this](std::string_view info_hash, std::string_view torrent_name,
                               const std::vector<TorrentFileItem>& videos, int subtitle_count) {
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& v : videos) {
          arr.push_back({
              {"index", v.file_index},
              {"name", v.name},
              {"path", v.rel_path},
              {"sizeBytes", v.size_bytes},
          });
        }
        webview_.post_json({
            {"type", "torrent_files_ready"},
            {"infoHash", info_hash},
            {"title", torrent_name},
            {"subtitleCount", subtitle_count},
            {"files", std::move(arr)},
        });
      },
      .on_stream_ready = [this](std::string_view stream_url, std::string_view title, int64_t /*file_size*/,
                                int /*file_index*/) {
        const std::string src = torrent_.current_source_uri();
        const std::string meta = TorrentEngine::is_magnet_uri(src) ? "MAGNET" : "TORRENT";
        mpv_.load_stream(stream_url, title, src, meta);
      },
      .on_subtitle_ready = [this](const std::wstring& local_path) {
        if (torrent_stream_loaded_) {
          mpv_.add_external_subtitle(local_path);
        } else {
          pending_torrent_subtitles_.push_back(local_path);
        }
      },
      .on_status_updated = [this](const TorrentStatusSnapshot& st) {
        nlohmann::json segs = nlohmann::json::array();
        for (const auto& [s, e] : st.segments) {
          segs.push_back({s, e});
        }
        webview_.post_json({
            {"type", "torrent_status"},
            {"active", st.active},
            {"phase", st.phase},
            {"title", st.title},
            {"downloadRate", st.download_rate},
            {"uploadRate", st.upload_rate},
            {"peers", st.peers},
            {"seeds", st.seeds},
            {"progress", st.progress},
            {"fileSize", st.file_size},
            {"downloadedBytes", st.downloaded_bytes},
            {"videoCount", st.video_count},
            {"activeFileIndex", st.active_file_index},
            {"segments", std::move(segs)},
            {"error", st.error},
        });
      },
      .on_osd = [this](std::string_view text) {
        webview_.post_json({{"type", "host_osd"}, {"text", text}});
      },
  };

  if (auto res = torrent_.initialize(main_hwnd_, std::move(torrent_cbs)); !res) {
    return std::unexpected(res.error());
  }

  // Locate ui/ folder beside executable (or project root fallback)
  auto ui_dir = exe_directory() / L"ui";
  if (!std::filesystem::exists(ui_dir)) {
    ui_dir = std::filesystem::current_path() / L"ui";
  }

  if (auto res = webview_.initialize(
          overlay_hwnd_,
          ui_dir,
          [this](const nlohmann::json& msg) { handle_ui_message(msg); },
          [this](const std::vector<std::wstring>& files) { open_files_or_torrents(files); },
          nullptr);
      !res) {
    return std::unexpected(res.error());
  }

  if (!pending_initial_files_.empty()) {
    open_files_or_torrents(pending_initial_files_);
    pending_initial_files_.clear();
  }

  sync_overlay_geometry();
  return {};
}

void PlayerWindow::shutdown() {
  webview_.shutdown();
  mpv_.shutdown();
  torrent_.shutdown();
  if (overlay_hwnd_) {
    DestroyWindow(overlay_hwnd_);
    overlay_hwnd_ = nullptr;
  }
  if (main_hwnd_) {
    DestroyWindow(main_hwnd_);
    main_hwnd_ = nullptr;
  }
}

void PlayerWindow::apply_dwm_attributes() {
  if (!main_hwnd_) return;
  const BOOL dark = TRUE;
  DwmSetWindowAttribute(main_hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));

  const DWORD corner = (maximized_ || fullscreen_) ? DWMWCP_DONOTROUND : DWMWCP_ROUND;
  DwmSetWindowAttribute(main_hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));

  const COLORREF border_color = DWMWA_COLOR_NONE;
  DwmSetWindowAttribute(main_hwnd_, DWMWA_BORDER_COLOR, &border_color, sizeof(border_color));

  const MARGINS margins{0, 0, 0, 1};
  DwmExtendFrameIntoClientArea(main_hwnd_, &margins);
}

void PlayerWindow::sync_overlay_geometry() {
  if (!main_hwnd_ || !overlay_hwnd_) return;

  if (IsIconic(main_hwnd_) || !IsWindowVisible(main_hwnd_)) {
    ShowWindow(overlay_hwnd_, SW_HIDE);
    return;
  }

  RECT client{};
  GetClientRect(main_hwnd_, &client);
  const int w = std::max(1, static_cast<int>(client.right - client.left));
  const int h = std::max(1, static_cast<int>(client.bottom - client.top));

  if (mpv_hwnd_) {
    SetWindowPos(mpv_hwnd_, nullptr, 0, 0, w, h, SWP_NOACTIVATE | SWP_NOZORDER);
  }

  POINT top_left{0, 0};
  ClientToScreen(main_hwnd_, &top_left);

  if (!IsWindowVisible(overlay_hwnd_)) {
    ShowWindow(overlay_hwnd_, SW_SHOWNOACTIVATE);
  }
  SetWindowPos(
      overlay_hwnd_,
      pinned_ ? HWND_TOPMOST : HWND_NOTOPMOST,
      top_left.x,
      top_left.y,
      w,
      h,
      SWP_NOACTIVATE | SWP_NOZORDER);
  webview_.resize(w, h);
}

void PlayerWindow::push_window_state() {
  if (!ui_ready_) return;
  webview_.post_json({
      {"type", "window_state"},
      {"maximized", maximized_},
      {"fullscreen", fullscreen_},
      {"pinned", pinned_},
  });
}

void PlayerWindow::toggle_maximize() {
  if (!main_hwnd_) return;
  if (fullscreen_) toggle_fullscreen();
  ShowWindow(main_hwnd_, IsZoomed(main_hwnd_) ? SW_RESTORE : SW_MAXIMIZE);
}

void PlayerWindow::toggle_fullscreen() {
  if (!main_hwnd_) return;
  if (!fullscreen_) {
    saved_style_ = static_cast<DWORD>(GetWindowLongPtrW(main_hwnd_, GWL_STYLE));
    GetWindowPlacement(main_hwnd_, &saved_placement_);

    MONITORINFO mi{sizeof(MONITORINFO)};
    GetMonitorInfoW(MonitorFromWindow(main_hwnd_, MONITOR_DEFAULTTONEAREST), &mi);

    SetWindowLongPtrW(main_hwnd_, GWL_STYLE, (saved_style_ & ~WS_OVERLAPPEDWINDOW) | WS_POPUP);
    fullscreen_ = true;
    SetWindowPos(
        main_hwnd_,
        pinned_ ? HWND_TOPMOST : HWND_TOP,
        mi.rcMonitor.left,
        mi.rcMonitor.top,
        mi.rcMonitor.right - mi.rcMonitor.left,
        mi.rcMonitor.bottom - mi.rcMonitor.top,
        SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
  } else {
    fullscreen_ = false;
    SetWindowLongPtrW(main_hwnd_, GWL_STYLE, saved_style_);
    SetWindowPlacement(main_hwnd_, &saved_placement_);
    SetWindowPos(
        main_hwnd_,
        pinned_ ? HWND_TOPMOST : HWND_NOTOPMOST,
        0,
        0,
        0,
        0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
  }
  apply_dwm_attributes();
  sync_overlay_geometry();
  push_window_state();
}

void PlayerWindow::set_pinned(bool pinned) {
  pinned_ = pinned;
  const HWND z = pinned_ ? HWND_TOPMOST : HWND_NOTOPMOST;
  SetWindowPos(main_hwnd_, z, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
  if (overlay_hwnd_) {
    SetWindowPos(overlay_hwnd_, z, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
  }
  push_window_state();
}

void PlayerWindow::open_file_dialog() {
  wil::com_ptr<IFileOpenDialog> dlg;
  if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) {
    return;
  }

  DWORD opts = 0;
  dlg->GetOptions(&opts);
  dlg->SetOptions(opts | FOS_ALLOWMULTISELECT | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);

  const COMDLG_FILTERSPEC filters[] = {
      {L"Media & Torrent Files",
       L"*.mp4;*.mkv;*.mov;*.webm;*.avi;*.ts;*.m2ts;*.mts;*.flv;*.f4v;*.wmv;*.asf;"
       L"*.rmvb;*.rm;*.mpg;*.mpeg;*.vob;*.m4v;*.3gp;*.3g2;*.ogv;*.ogg;*.mxf;*.divx;"
       L"*.iso;*.mp3;*.flac;*.wav;*.aac;*.m4a;*.opus;*.ape;*.torrent"},
      {L"Torrent Files", L"*.torrent"},
      {L"All Files", L"*.*"},
  };
  dlg->SetFileTypes(ARRAYSIZE(filters), filters);

  if (FAILED(dlg->Show(main_hwnd_))) return;

  wil::com_ptr<IShellItemArray> items;
  if (FAILED(dlg->GetResults(&items))) return;

  DWORD count = 0;
  items->GetCount(&count);
  std::vector<std::wstring> paths;
  paths.reserve(count);
  for (DWORD i = 0; i < count; ++i) {
    wil::com_ptr<IShellItem> item;
    if (SUCCEEDED(items->GetItemAt(i, &item))) {
      wil::unique_cotaskmem_string path;
      if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
        paths.emplace_back(path.get());
      }
    }
  }
  if (!paths.empty()) {
    open_files_or_torrents(paths);
  }
}

void PlayerWindow::open_files_or_torrents(const std::vector<std::wstring>& paths) {
  if (paths.empty()) return;

  for (const auto& p : paths) {
    const std::string utf8 = to_utf8(p);
    if (TorrentEngine::is_magnet_uri(utf8)) {
      pending_torrent_subtitles_.clear();
      torrent_stream_loaded_ = false;
      torrent_.open_magnet(utf8);
      return;
    }
    const std::filesystem::path fp(p);
    if (TorrentEngine::is_torrent_path(fp) && std::filesystem::exists(fp)) {
      pending_torrent_subtitles_.clear();
      torrent_stream_loaded_ = false;
      torrent_.open_torrent_file(fp);
      return;
    }
  }

  // If user dropped only external subtitle files while streaming a torrent, keep the torrent active
  bool all_subtitles = true;
  for (const auto& p : paths) {
    if (!MpvEngine::is_subtitle_file(std::filesystem::path(p))) {
      all_subtitles = false;
      break;
    }
  }
  if (!all_subtitles) {
    pending_torrent_subtitles_.clear();
    torrent_stream_loaded_ = false;
    torrent_.stop();
  }
  mpv_.load_files(paths, true);
}

void PlayerWindow::open_url_or_magnet(std::string_view raw_url) {
  std::string url(raw_url);
  while (!url.empty() && (url.front() == ' ' || url.front() == '"' || url.front() == '\'')) url.erase(url.begin());
  while (!url.empty() && (url.back() == ' ' || url.back() == '"' || url.back() == '\'' || url.back() == '\r' || url.back() == '\n')) url.pop_back();
  if (url.empty()) return;

  if (TorrentEngine::is_magnet_uri(url)) {
    pending_torrent_subtitles_.clear();
    torrent_stream_loaded_ = false;
    torrent_.open_magnet(url);
    return;
  }

  if (url.find("://") == std::string::npos) {
    const std::filesystem::path fp(to_wide(url));
    if (TorrentEngine::is_torrent_path(fp) && std::filesystem::exists(fp)) {
      pending_torrent_subtitles_.clear();
      torrent_stream_loaded_ = false;
      torrent_.open_torrent_file(fp);
      return;
    }
  }

  pending_torrent_subtitles_.clear();
  torrent_stream_loaded_ = false;
  torrent_.stop();
  mpv_.load_url(url);
}

void PlayerWindow::open_subtitle_dialog() {
  wil::com_ptr<IFileOpenDialog> dlg;
  if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) {
    return;
  }

  DWORD opts = 0;
  dlg->GetOptions(&opts);
  dlg->SetOptions(opts | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);

  const COMDLG_FILTERSPEC filters[] = {
      {L"Subtitle Files", L"*.ass;*.ssa;*.srt;*.vtt;*.sub;*.idx;*.sup;*.lrc"},
      {L"All Files", L"*.*"},
  };
  dlg->SetFileTypes(ARRAYSIZE(filters), filters);

  if (FAILED(dlg->Show(main_hwnd_))) return;

  wil::com_ptr<IShellItem> item;
  if (FAILED(dlg->GetResult(&item)) || !item) return;

  wil::unique_cotaskmem_string path;
  if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
    mpv_.add_external_subtitle(path.get());
  }
}

void PlayerWindow::handle_ui_message(const nlohmann::json& msg) {
  const std::string type = msg.value("type", "");
  if (type == "ready") {
    ui_ready_ = true;
    if (msg.contains("volume")) {
      mpv_.set_volume(msg.value("volume", 100.0), false);
    }
    if (msg.contains("audioBoost")) {
      mpv_.set_audio_boost(msg.value("audioBoost", false));
    }
    mpv_.emit_persisted_state();
    push_window_state();
  } else if (type == "window_drag_start") {
    if (!fullscreen_ && (GetAsyncKeyState(VK_LBUTTON) & 0x8000)) {
      webview_.cancel_mouse_capture();
      POINT pt{};
      GetCursorPos(&pt);
      SendMessageW(main_hwnd_, WM_NCLBUTTONDOWN, HTCAPTION, MAKELPARAM(pt.x, pt.y));
    }
  } else if (type == "window_minimize") {
    ShowWindow(main_hwnd_, SW_MINIMIZE);
  } else if (type == "window_maximize") {
    toggle_maximize();
  } else if (type == "window_fullscreen") {
    toggle_fullscreen();
  } else if (type == "window_pin") {
    set_pinned(msg.value("pinned", false));
  } else if (type == "cursor_visible") {
    webview_.set_cursor_hidden(!msg.value("visible", true));
  } else if (type == "window_close") {
    PostMessageW(main_hwnd_, WM_CLOSE, 0, 0);
  } else if (type == "open_file_dialog") {
    open_file_dialog();
  } else if (type == "open_subtitle_dialog") {
    open_subtitle_dialog();
  } else if (type == "open_url") {
    open_url_or_magnet(msg.value("url", ""));
  } else if (type == "torrent_select_file") {
    pending_torrent_subtitles_.clear();
    torrent_stream_loaded_ = false;
    torrent_.select_file(msg.value("fileIndex", -1));
  } else if (type == "torrent_stop") {
    pending_torrent_subtitles_.clear();
    torrent_stream_loaded_ = false;
    torrent_.stop();
    mpv_.stop_playback();
  } else if (type == "playlist_select") {
    mpv_.play_playlist_index(msg.value("index", 0));
  } else if (type == "remove_playlist_item") {
    mpv_.remove_playlist_item(msg.value("index", -1));
  } else if (type == "clear_playlist") {
    mpv_.clear_playlist();
  } else if (type == "set_remember_position") {
    mpv_.set_remember_position(msg.value("enabled", true));
  } else if (type == "set_playing") {
    mpv_.set_playing(msg.value("playing", true));
  } else if (type == "seek") {
    mpv_.seek_absolute(msg.value("time", 0.0));
  } else if (type == "seek_relative") {
    mpv_.seek_relative(msg.value("delta", 0.0));
  } else if (type == "seek_frames") {
    mpv_.seek_frames(msg.value("frames", 0));
  } else if (type == "set_volume") {
    mpv_.set_volume(msg.value("volume", 100.0), msg.value("muted", false));
  } else if (type == "set_audio_boost") {
    mpv_.set_audio_boost(msg.value("enabled", false));
  } else if (type == "set_speed") {
    mpv_.set_speed(msg.value("speed", 1.0));
  } else if (type == "set_ab_loop") {
    mpv_.set_ab_loop(msg.value("mode", "none"), msg.value("a", 0.0), msg.value("b", 0.0));
  } else if (type == "select_subtitle") {
    mpv_.select_subtitle(msg.value("id", "off"));
  } else if (type == "toggle_subtitles") {
    mpv_.toggle_subtitles(msg.value("visible", true));
  } else if (type == "set_sub_delay") {
    mpv_.set_sub_delay(msg.value("delay", 0.0));
  } else if (type == "set_sub_scale") {
    mpv_.set_sub_scale(msg.value("scale", 1.0));
  } else if (type == "select_audio") {
    mpv_.select_audio(msg.value("id", "auto"));
  } else if (type == "set_audio_delay") {
    mpv_.set_audio_delay(msg.value("delay", 0.0));
  } else if (type == "select_tone_map") {
    mpv_.set_tone_map(msg.value("mode", "spline"));
  } else if (type == "set_icc_auto") {
    mpv_.set_icc_auto(msg.value("enabled", false));
  } else if (type == "set_video_preset") {
    mpv_.set_video_preset(msg.value("preset", "cinema"));
  } else if (type == "set_hwdec") {
    mpv_.set_hwdec(msg.value("mode", "d3d11va"));
  } else if (type == "set_deinterlace") {
    mpv_.set_deinterlace(msg.value("mode", "auto"));
  } else if (type == "set_aspect_mode") {
    mpv_.set_aspect_mode(msg.value("mode", "auto"));
  } else if (type == "set_rotation") {
    mpv_.set_rotation(msg.value("degrees", 0));
  } else if (type == "set_color_eq") {
    mpv_.set_color_eq(
        msg.value("brightness", 0),
        msg.value("contrast", 0),
        msg.value("saturation", 0),
        msg.value("gamma", 0));
  } else if (type == "step_frame") {
    mpv_.step_frame(msg.value("forward", true));
  } else if (type == "jump_chapter") {
    mpv_.jump_chapter(msg.value("delta", 1));
  } else if (type == "take_screenshot") {
    mpv_.take_screenshot();
  }
}

LRESULT PlayerWindow::hit_test_resize_edge(POINT client_pt) const {
  if (fullscreen_ || maximized_) return HTCLIENT;
  RECT rc{};
  GetClientRect(overlay_hwnd_, &rc);

  const bool left = client_pt.x < kResizeBorderPx;
  const bool right = client_pt.x >= rc.right - kResizeBorderPx;
  const bool top = client_pt.y < kResizeBorderPx;
  const bool bottom = client_pt.y >= rc.bottom - kResizeBorderPx;

  if (top && left) return HTTOPLEFT;
  if (top && right) return HTTOPRIGHT;
  if (bottom && left) return HTBOTTOMLEFT;
  if (bottom && right) return HTBOTTOMRIGHT;
  if (left) return HTLEFT;
  if (right) return HTRIGHT;
  if (top) return HTTOP;
  if (bottom) return HTBOTTOM;
  return HTCLIENT;
}

LRESULT CALLBACK PlayerWindow::main_wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
  PlayerWindow* self = nullptr;
  if (msg == WM_NCCREATE) {
    const auto* cs = reinterpret_cast<CREATESTRUCTW*>(lparam);
    self = static_cast<PlayerWindow*>(cs->lpCreateParams);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    self->main_hwnd_ = hwnd;
  } else {
    self = reinterpret_cast<PlayerWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  }

  if (self) return self->handle_main_message(hwnd, msg, wparam, lparam);
  return DefWindowProcW(hwnd, msg, wparam, lparam);
}

LRESULT CALLBACK PlayerWindow::overlay_wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
  PlayerWindow* self = nullptr;
  if (msg == WM_NCCREATE) {
    const auto* cs = reinterpret_cast<CREATESTRUCTW*>(lparam);
    self = static_cast<PlayerWindow*>(cs->lpCreateParams);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    self->overlay_hwnd_ = hwnd;
  } else {
    self = reinterpret_cast<PlayerWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  }

  if (self) return self->handle_overlay_message(hwnd, msg, wparam, lparam);
  return DefWindowProcW(hwnd, msg, wparam, lparam);
}

LRESULT PlayerWindow::handle_main_message(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
  switch (msg) {
    case WM_APP_MPV_WAKEUP:
      mpv_.process_events();
      return 0;

    case WM_APP_TORRENT_WAKEUP:
      torrent_.process_events();
      return 0;

    case WM_NCCALCSIZE: {
      if (wparam == TRUE) {
        if (IsZoomed(hwnd) && !fullscreen_) {
          // Clamp maximized borderless window to monitor work area so taskbar isn't covered
          auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lparam);
          MONITORINFO mi{sizeof(MONITORINFO)};
          if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi)) {
            params->rgrc[0] = mi.rcWork;
          }
        }
        return 0;
      }
      return 0;
    }

    case WM_NCACTIVATE:
      return TRUE;

    case WM_NCPAINT:
      return 0;

    case WM_GETMINMAXINFO: {
      auto* mmi = reinterpret_cast<MINMAXINFO*>(lparam);
      mmi->ptMinTrackSize.x = 640;
      mmi->ptMinTrackSize.y = 380;
      if (HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST)) {
        MONITORINFO mi{sizeof(MONITORINFO)};
        if (GetMonitorInfoW(mon, &mi)) {
          mmi->ptMaxPosition.x = mi.rcWork.left - mi.rcMonitor.left;
          mmi->ptMaxPosition.y = mi.rcWork.top - mi.rcMonitor.top;
          mmi->ptMaxSize.x = mi.rcWork.right - mi.rcWork.left;
          mmi->ptMaxSize.y = mi.rcWork.bottom - mi.rcWork.top;
        }
      }
      return 0;
    }

    case WM_SIZE:
      maximized_ = (wparam == SIZE_MAXIMIZED);
      apply_dwm_attributes();
      sync_overlay_geometry();
      push_window_state();
      return 0;

    case WM_MOVE:
    case WM_WINDOWPOSCHANGED:
      sync_overlay_geometry();
      return DefWindowProcW(hwnd, msg, wparam, lparam);

    case WM_SETFOCUS:
      if (overlay_hwnd_) SetFocus(overlay_hwnd_);
      return 0;

    case WM_CLOSE:
      mpv_.commit_current_position();
      mpv_.save_state();
      DestroyWindow(hwnd);
      return 0;

    case WM_DESTROY:
      PostQuitMessage(0);
      return 0;

    default:
      return DefWindowProcW(hwnd, msg, wparam, lparam);
  }
}

LRESULT PlayerWindow::handle_overlay_message(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
  switch (msg) {
    case WM_SETCURSOR: {
      if (LOWORD(lparam) == HTCLIENT) {
        POINT pt{};
        GetCursorPos(&pt);
        ScreenToClient(hwnd, &pt);
        const LRESULT edge = hit_test_resize_edge(pt);
        if (edge != HTCLIENT) {
          SetCursor(LoadCursorW(nullptr, cursor_for_hit(edge)));
          return TRUE;
        }
        if (webview_.handle_set_cursor()) return TRUE;
      }
      return DefWindowProcW(hwnd, msg, wparam, lparam);
    }

    case WM_LBUTTONDOWN: {
      SetFocus(hwnd);
      webview_.focus();
      const POINT pt{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
      const LRESULT edge = hit_test_resize_edge(pt);
      if (edge != HTCLIENT) {
        POINT screen_pt = pt;
        ClientToScreen(hwnd, &screen_pt);
        ReleaseCapture();
        SendMessageW(main_hwnd_, WM_NCLBUTTONDOWN, static_cast<WPARAM>(edge), MAKELPARAM(screen_pt.x, screen_pt.y));
        return 0;
      }
      webview_.handle_mouse_message(msg, wparam, lparam);
      return 0;
    }

    case WM_MOUSEMOVE:
    case WM_MOUSELEAVE:
    case WM_LBUTTONUP:
    case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP:
    case WM_RBUTTONDBLCLK:
    case WM_MBUTTONDOWN:
    case WM_MBUTTONUP:
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL:
      webview_.handle_mouse_message(msg, wparam, lparam);
      return 0;

    case WM_SETFOCUS:
      webview_.focus();
      return 0;

    default:
      return DefWindowProcW(hwnd, msg, wparam, lparam);
  }
}

}  // namespace pebble
