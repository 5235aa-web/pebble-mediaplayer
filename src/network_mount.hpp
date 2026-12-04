#pragma once

#include "win_common.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace pebble {

enum class MountProtocol {
  WebDav,
  AList,
  Smb,
  HttpIndex,
};

struct MountProfile {
  std::string id;
  std::string name;
  MountProtocol protocol = MountProtocol::WebDav;
  std::string url;
  std::string base_path = "/";
  std::string username;
  std::string password;
  std::string token;
  bool ignore_tls_errors = false;
  std::string user_agent;
};

struct MountEntry {
  std::string name;
  std::string path;
  bool is_dir = false;
  int64_t size_bytes = 0;
  std::string kind;  // dir | video | audio | subtitle | other
  std::string ext;
  std::string modified;
};

struct MountBrowseResult {
  std::string request_id;
  std::string mount_id;
  std::string path;
  bool ok = false;
  std::string error;
  std::vector<MountEntry> entries;
  int subtitle_count = 0;
};

struct MountTestResult {
  std::string request_id;
  bool ok = false;
  int64_t latency_ms = 0;
  int entry_count = 0;
  std::string error;
};

struct QueuedMountSibling {
  std::string playlist_uri;
  std::string title;
  std::string meta;
};

struct ResolvedMountStream {
  std::string mount_id;
  std::string mount_name;
  std::string mount_meta;  // WEBDAV | ALIST | SMB | HTTP
  std::string remote_path;
  std::string stream_url;
  std::string title;
  std::string playlist_uri;
  std::vector<std::string> http_headers;
  std::string user_agent;
  bool ignore_tls_errors = false;
  std::vector<std::string> subtitle_urls;
  std::vector<QueuedMountSibling> queue_siblings;
};

class NetworkMountManager {
 public:
  struct Callbacks {
    std::function<void(const std::vector<MountProfile>& mounts)> on_mounts_updated;
    std::function<void(const MountBrowseResult& result)> on_browse_result;
    std::function<void(const MountTestResult& result)> on_test_result;
    std::function<void(const ResolvedMountStream& stream)> on_stream_ready;
    std::function<void(std::string_view text)> on_osd;
  };

  NetworkMountManager();
  ~NetworkMountManager();

  NetworkMountManager(const NetworkMountManager&) = delete;
  NetworkMountManager& operator=(const NetworkMountManager&) = delete;

  [[nodiscard]] Result<> initialize(HWND notify_hwnd, Callbacks callbacks);
  void shutdown();

  // Must be called on the UI thread when WM_APP_MOUNT_WAKEUP arrives.
  void process_events();

  [[nodiscard]] std::vector<MountProfile> list_mounts() const;
  [[nodiscard]] std::string save_mount(MountProfile profile);
  void delete_mount(std::string_view mount_id);

  void test_connection(MountProfile profile, std::string request_id);
  void browse(std::string_view mount_id, std::string_view path, std::string request_id);
  void play_entry(std::string_view mount_id, std::string_view path, bool queue_folder = false);
  void resolve_mount_uri(std::string_view mount_uri);

  [[nodiscard]] static bool is_mount_uri(std::string_view uri);
  [[nodiscard]] static std::string protocol_to_string(MountProtocol proto);
  [[nodiscard]] static MountProtocol protocol_from_string(std::string_view s);

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace pebble
