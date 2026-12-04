#pragma once

#include "win_common.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pebble {

struct TorrentFileItem {
  int file_index = -1;
  std::string name;
  std::string rel_path;
  int64_t size_bytes = 0;
};

struct TorrentStatusSnapshot {
  bool active = false;
  std::string phase = "idle";  // idle | metadata | choosing | buffering | streaming | seeding | error
  std::string title;
  int64_t download_rate = 0;
  int64_t upload_rate = 0;
  int peers = 0;
  int seeds = 0;
  double progress = 0.0;  // 0..100 for selected video
  int64_t file_size = 0;
  int64_t downloaded_bytes = 0;
  int video_count = 0;
  int active_file_index = -1;
  std::vector<std::pair<double, double>> segments;  // [startPct, endPct]
  std::string error;
};

class TorrentEngine {
 public:
  struct Callbacks {
    std::function<void(std::string_view info_hash, std::string_view torrent_name,
                       const std::vector<TorrentFileItem>& videos, int subtitle_count)>
        on_files_ready;
    std::function<void(std::string_view stream_url, std::string_view title, int64_t file_size,
                       int file_index)>
        on_stream_ready;
    std::function<void(const std::wstring& local_path)> on_subtitle_ready;
    std::function<void(const TorrentStatusSnapshot&)> on_status_updated;
    std::function<void(std::string_view text)> on_osd;
  };

  TorrentEngine();
  ~TorrentEngine();

  TorrentEngine(const TorrentEngine&) = delete;
  TorrentEngine& operator=(const TorrentEngine&) = delete;

  [[nodiscard]] Result<> initialize(HWND notify_hwnd, Callbacks callbacks);
  void shutdown();

  // Must be called on the UI thread when WM_APP_TORRENT_WAKEUP arrives.
  void process_events();

  void open_magnet(std::string_view magnet_uri);
  void open_torrent_file(const std::filesystem::path& torrent_path);
  void select_file(int file_index);
  void stop();

  [[nodiscard]] bool is_active() const;
  [[nodiscard]] std::string current_source_uri() const;
  [[nodiscard]] static bool is_magnet_uri(std::string_view s);
  [[nodiscard]] static bool is_torrent_path(const std::filesystem::path& p);

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace pebble
