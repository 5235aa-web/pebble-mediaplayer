#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#include <winsock2.h>
#include <ws2tcpip.h>

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 5311)
#endif
#include <httplib.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/alert_types.hpp>
#include <libtorrent/download_priority.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/session.hpp>
#include <libtorrent/session_params.hpp>
#include <libtorrent/settings_pack.hpp>
#include <libtorrent/torrent_handle.hpp>
#include <libtorrent/torrent_info.hpp>
#include <libtorrent/torrent_status.hpp>

#include "torrent_engine.hpp"

#include <shlobj.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <filesystem>
#include <format>
#include <list>
#include <mutex>
#include <optional>
#include <random>
#include <regex>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace pebble {
namespace {

constexpr int kLookaheadPieces = 8;
constexpr size_t kMaxCachedPieces = 10;
constexpr size_t kHttpChunkSize = 65536;

std::string lower_ascii(std::string_view s) {
  std::string out(s);
  for (char& ch : out) {
    if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
  }
  return out;
}

bool is_video_extension(std::string_view ext) {
  const std::string e = lower_ascii(ext);
  return e == ".mp4" || e == ".mkv" || e == ".avi" || e == ".mov" || e == ".webm" ||
         e == ".ts" || e == ".m2ts" || e == ".mts" || e == ".flv" || e == ".f4v" ||
         e == ".wmv" || e == ".asf" || e == ".m4v" || e == ".mpg" || e == ".mpeg" ||
         e == ".rmvb" || e == ".rm" || e == ".ogv" || e == ".3gp" || e == ".vob" ||
         e == ".divx" || e == ".mxf" || e == ".iso";
}

bool is_subtitle_extension(std::string_view ext) {
  const std::string e = lower_ascii(ext);
  return e == ".srt" || e == ".ass" || e == ".ssa" || e == ".vtt" ||
         e == ".sub" || e == ".idx" || e == ".sup";
}

std::string mime_for_extension(std::string_view ext) {
  const std::string e = lower_ascii(ext);
  if (e == ".mp4" || e == ".m4v") return "video/mp4";
  if (e == ".mkv") return "video/x-matroska";
  if (e == ".webm") return "video/webm";
  if (e == ".avi") return "video/x-msvideo";
  if (e == ".mov") return "video/quicktime";
  if (e == ".ts" || e == ".m2ts" || e == ".mts") return "video/mp2t";
  if (e == ".flv") return "video/x-flv";
  return "application/octet-stream";
}

bool natural_less(std::string_view a, std::string_view b) {
  size_t i = 0;
  size_t j = 0;
  while (i < a.size() && j < b.size()) {
    const unsigned char ca = static_cast<unsigned char>(a[i]);
    const unsigned char cb = static_cast<unsigned char>(b[j]);
    if (std::isdigit(ca) && std::isdigit(cb)) {
      while (i < a.size() && a[i] == '0') ++i;
      while (j < b.size() && b[j] == '0') ++j;
      size_t di = i;
      size_t dj = j;
      while (di < a.size() && std::isdigit(static_cast<unsigned char>(a[di]))) ++di;
      while (dj < b.size() && std::isdigit(static_cast<unsigned char>(b[dj]))) ++dj;
      const size_t len_a = di - i;
      const size_t len_b = dj - j;
      if (len_a != len_b) return len_a < len_b;
      while (i < di) {
        if (a[i] != b[j]) return a[i] < b[j];
        ++i;
        ++j;
      }
    } else {
      const unsigned char la = static_cast<unsigned char>(std::tolower(ca));
      const unsigned char lb = static_cast<unsigned char>(std::tolower(cb));
      if (la != lb) return la < lb;
      ++i;
      ++j;
    }
  }
  return a.size() < b.size();
}

std::string sha1_to_hex(const lt::sha1_hash& hash) {
  std::string out;
  out.reserve(hash.size() * 2);
  for (uint8_t b : hash) {
    out += std::format("{:02x}", b);
  }
  return out;
}

std::string random_hex_token() {
  std::random_device rd;
  std::mt19937_64 rng(rd());
  return std::format("{:016x}{:016x}", rng(), rng());
}

std::filesystem::path torrent_cache_root() {
  wchar_t local_app[MAX_PATH]{};
  GetEnvironmentVariableW(L"LOCALAPPDATA", local_app, MAX_PATH);
  const auto dir = std::filesystem::path(local_app) / L"PebbleMedia" / L"torrent_cache";
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  return dir;
}

std::string utf8_path_str(const std::filesystem::path& p) {
  const auto u8 = p.u8string();
  return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

void append_fallback_trackers(lt::add_torrent_params& atp) {
  static constexpr const char* kTrackers[] = {
      "udp://tracker.opentrackr.org:1337/announce",
      "udp://open.stealth.si:80/announce",
      "udp://tracker.torrent.eu.org:451/announce",
      "udp://open.demonii.com:1337/announce",
      "udp://exodus.desync.com:6969/announce",
      "https://tracker.tamersunion.org:443/announce",
  };
  for (const char* tr : kTrackers) {
    if (std::find(atp.trackers.begin(), atp.trackers.end(), tr) == atp.trackers.end()) {
      atp.trackers.emplace_back(tr);
    }
  }
}

struct TrackedSubtitle {
  int file_index = -1;
  std::filesystem::path disk_path;
  int first_piece = 0;
  int last_piece = 0;
  bool emitted = false;
};

struct PendingUiEvent {
  enum class Kind {
    FilesReady,
    StreamReady,
    SubtitleReady,
    StatusUpdated,
    Osd,
  };
  Kind kind = Kind::StatusUpdated;
  std::string info_hash;
  std::string title;
  std::vector<TorrentFileItem> videos;
  int subtitle_count = 0;
  std::string stream_url;
  int64_t file_size = 0;
  int file_index = -1;
  std::wstring local_path;
  TorrentStatusSnapshot status;
  std::string osd_text;
};

}  // namespace

struct TorrentEngine::Impl {
  HWND notify_hwnd = nullptr;
  Callbacks callbacks{};

  std::unique_ptr<lt::session> session;
  httplib::Server http_server;
  int http_port = 0;
  std::string stream_token;

  std::thread http_thread;
  std::thread worker_thread;
  std::atomic<bool> stopping{false};

  std::mutex mu;
  std::condition_variable cv;

  uint64_t generation = 0;
  uint64_t stream_generation = 0;
  std::string source_uri;
  std::filesystem::path current_cache_dir;

  lt::torrent_handle active_handle;
  std::shared_ptr<const lt::torrent_info> active_info;
  std::vector<TorrentFileItem> video_files;
  std::vector<int> subtitle_file_indices;
  std::vector<TrackedSubtitle> tracked_subtitles;

  int active_file_index = -1;
  int64_t active_file_size = 0;
  std::string active_file_name;
  std::string active_file_mime = "application/octet-stream";
  int first_piece = 0;
  int last_piece = 0;
  int last_requested_piece = -1;
  bool metadata_handled = false;
  bool stream_emitted = false;
  std::string phase = "idle";
  std::string last_error;

  // Small LRU cache for read_piece_alert buffers
  using PiecePtr = std::shared_ptr<const std::vector<char>>;
  std::list<int> piece_lru;
  std::unordered_map<int, std::pair<PiecePtr, std::list<int>::iterator>> piece_cache;
  std::unordered_set<int> pending_reads;
  std::unordered_set<int> failed_reads;

  // Pending UI events delivered via WM_APP_TORRENT_WAKEUP
  std::mutex event_mu;
  std::deque<PendingUiEvent> events;

  void post_event(PendingUiEvent ev) {
    {
      std::lock_guard lk(event_mu);
      // Coalesce consecutive StatusUpdated events so UI stays snappy
      if (ev.kind == PendingUiEvent::Kind::StatusUpdated && !events.empty() &&
          events.back().kind == PendingUiEvent::Kind::StatusUpdated) {
        events.back() = std::move(ev);
      } else {
        events.push_back(std::move(ev));
      }
    }
    if (notify_hwnd) {
      PostMessageW(notify_hwnd, WM_APP_TORRENT_WAKEUP, 0, 0);
    }
  }

  void clear_piece_cache_locked() {
    piece_lru.clear();
    piece_cache.clear();
    pending_reads.clear();
    failed_reads.clear();
  }

  void put_piece_cache_locked(int piece, PiecePtr data) {
    pending_reads.erase(piece);
    failed_reads.erase(piece);
    if (!data) {
      failed_reads.insert(piece);
      return;
    }
    if (auto it = piece_cache.find(piece); it != piece_cache.end()) {
      piece_lru.erase(it->second.second);
      piece_lru.push_front(piece);
      it->second = {std::move(data), piece_lru.begin()};
      return;
    }
    while (piece_cache.size() >= kMaxCachedPieces && !piece_lru.empty()) {
      const int old_p = piece_lru.back();
      piece_lru.pop_back();
      piece_cache.erase(old_p);
    }
    piece_lru.push_front(piece);
    piece_cache.emplace(piece, std::make_pair(std::move(data), piece_lru.begin()));
  }

  PiecePtr get_piece_cache_locked(int piece) {
    auto it = piece_cache.find(piece);
    if (it == piece_cache.end()) return nullptr;
    piece_lru.splice(piece_lru.begin(), piece_lru, it->second.second);
    return it->second.first;
  }

  void stop_active_torrent_locked(std::filesystem::path* old_cache_out = nullptr) {
    ++generation;
    ++stream_generation;
    clear_piece_cache_locked();

    lt::torrent_handle to_remove = active_handle;
    active_handle = lt::torrent_handle{};
    active_info.reset();
    video_files.clear();
    subtitle_file_indices.clear();
    tracked_subtitles.clear();
    active_file_index = -1;
    active_file_size = 0;
    active_file_name.clear();
    first_piece = 0;
    last_piece = 0;
    last_requested_piece = -1;
    metadata_handled = false;
    stream_emitted = false;
    phase = "idle";
    last_error.clear();
    source_uri.clear();

    if (old_cache_out) {
      *old_cache_out = std::move(current_cache_dir);
    } else {
      current_cache_dir.clear();
    }

    if (session && to_remove.is_valid()) {
      session->remove_torrent(to_remove, lt::session::delete_files);
    }
    cv.notify_all();
  }

  void emit_idle_status() {
    PendingUiEvent ev;
    ev.kind = PendingUiEvent::Kind::StatusUpdated;
    ev.status = TorrentStatusSnapshot{.active = false, .phase = "idle"};
    post_event(std::move(ev));
  }

  void emit_phase_status_locked() {
    TorrentStatusSnapshot snap;
    snap.active = true;
    snap.phase = phase;
    snap.video_count = static_cast<int>(video_files.size());
    snap.active_file_index = active_file_index;
    snap.file_size = active_file_size;
    snap.error = last_error;
    if (!active_file_name.empty()) {
      snap.title = active_file_name;
    } else if (active_info && !active_info->name().empty()) {
      snap.title = active_info->name();
    } else {
      snap.title = "Magnet";
    }
    PendingUiEvent ev;
    ev.kind = PendingUiEvent::Kind::StatusUpdated;
    ev.status = std::move(snap);
    post_event(std::move(ev));
  }

  void handle_metadata_locked(const std::shared_ptr<const lt::torrent_info>& ti) {
    if (!ti || metadata_handled) return;
    metadata_handled = true;
    active_info = ti;

    const auto& fs = ti->files();
    const int num_files = fs.num_files();
    video_files.clear();
    subtitle_file_indices.clear();

    for (int i = 0; i < num_files; ++i) {
      const lt::file_index_t idx{i};
      const std::string rel = fs.file_path(idx);
      const std::filesystem::path fp(to_wide(rel));
      const std::string ext = to_utf8(fp.extension().wstring());
      const int64_t sz = fs.file_size(idx);
      if (sz <= 0) continue;

      if (is_video_extension(ext)) {
        video_files.push_back(TorrentFileItem{
            .file_index = i,
            .name = to_utf8(fp.filename().wstring()),
            .rel_path = rel,
            .size_bytes = sz,
        });
      } else if (is_subtitle_extension(ext)) {
        subtitle_file_indices.push_back(i);
      }
    }

    std::sort(video_files.begin(), video_files.end(), [](const TorrentFileItem& a, const TorrentFileItem& b) {
      return natural_less(a.rel_path, b.rel_path);
    });

    // Never set all files to dont_download unless pausing for multi-file selection,
    // otherwise libtorrent immediately transitions to `finished` and disconnects all seeds!
    const std::string info_hash = sha1_to_hex(ti->info_hashes().get_best());
    const std::string tname = ti->name().empty() ? info_hash : ti->name();

    if (video_files.empty()) {
      if (active_handle.is_valid()) {
        std::vector<lt::download_priority_t> prios(static_cast<size_t>(num_files), lt::dont_download);
        active_handle.prioritize_files(prios);
      }
      phase = "error";
      last_error = "No playable video files found in torrent";
      PendingUiEvent osd_ev;
      osd_ev.kind = PendingUiEvent::Kind::Osd;
      osd_ev.osd_text = last_error;
      post_event(std::move(osd_ev));
      return;
    }

    PendingUiEvent files_ev;
    files_ev.kind = PendingUiEvent::Kind::FilesReady;
    files_ev.info_hash = info_hash;
    files_ev.title = tname;
    files_ev.videos = video_files;
    files_ev.subtitle_count = static_cast<int>(subtitle_file_indices.size());
    post_event(std::move(files_ev));

    if (video_files.size() == 1) {
      select_file_locked(video_files[0].file_index);
    } else {
      if (active_handle.is_valid()) {
        active_handle.unset_flags(lt::torrent_flags::auto_managed);
        active_handle.pause();
        std::vector<lt::download_priority_t> prios(static_cast<size_t>(num_files), lt::dont_download);
        active_handle.prioritize_files(prios);
      }
      phase = "choosing";
      emit_phase_status_locked();
    }
  }

  void select_file_locked(int file_index) {
    if (!active_info || !active_handle.is_valid()) return;
    const auto& fs = active_info->files();
    if (file_index < 0 || file_index >= fs.num_files()) return;

    ++stream_generation;
    clear_piece_cache_locked();
    tracked_subtitles.clear();

    active_file_index = file_index;
    active_file_size = fs.file_size(lt::file_index_t{file_index});
    const std::filesystem::path video_rel(to_wide(fs.file_path(lt::file_index_t{file_index})));
    active_file_name = to_utf8(video_rel.filename().wstring());
    active_file_mime = mime_for_extension(to_utf8(video_rel.extension().wstring()));

    const lt::peer_request head_pr = active_info->map_file(lt::file_index_t{file_index}, 0, 1);
    const lt::peer_request tail_pr =
        active_info->map_file(lt::file_index_t{file_index}, std::max<int64_t>(0, active_file_size - 1), 1);
    first_piece = static_cast<int>(head_pr.piece);
    last_piece = static_cast<int>(tail_pr.piece);
    last_requested_piece = first_piece;

    std::vector<lt::download_priority_t> prios(static_cast<size_t>(fs.num_files()), lt::dont_download);
    prios[static_cast<size_t>(file_index)] = lt::default_priority;

    // Prioritize matching or nearby subtitles inside the same torrent (up to 8 files, <15 MB each)
    const std::wstring video_parent = video_rel.parent_path().wstring();
    const std::wstring video_stem = lower_ascii(to_utf8(video_rel.stem().wstring())).empty()
                                        ? L""
                                        : video_rel.stem().wstring();
    int added_subs = 0;
    for (int sub_idx : subtitle_file_indices) {
      if (added_subs >= 8) break;
      const int64_t sub_size = fs.file_size(lt::file_index_t{sub_idx});
      if (sub_size <= 0 || sub_size > 16LL * 1024 * 1024) continue;
      const std::filesystem::path sub_rel(to_wide(fs.file_path(lt::file_index_t{sub_idx})));
      const bool same_dir = (sub_rel.parent_path().wstring() == video_parent);
      const bool few_videos = (video_files.size() <= 1);
      const bool name_match =
          !video_stem.empty() &&
          lower_ascii(to_utf8(sub_rel.stem().wstring())).find(lower_ascii(to_utf8(video_stem))) != std::string::npos;

      if (same_dir || few_videos || name_match) {
        prios[static_cast<size_t>(sub_idx)] = lt::top_priority;
        const lt::peer_request s_head = active_info->map_file(lt::file_index_t{sub_idx}, 0, 1);
        const lt::peer_request s_tail =
            active_info->map_file(lt::file_index_t{sub_idx}, std::max<int64_t>(0, sub_size - 1), 1);
        tracked_subtitles.push_back(TrackedSubtitle{
            .file_index = sub_idx,
            .disk_path = current_cache_dir / sub_rel,
            .first_piece = static_cast<int>(s_head.piece),
            .last_piece = static_cast<int>(s_tail.piece),
            .emitted = false,
        });
        ++added_subs;
      }
    }

    active_handle.clear_piece_deadlines();
    active_handle.prioritize_files(prios);
    active_handle.set_flags(lt::torrent_flags::sequential_download | lt::torrent_flags::auto_managed);
    active_handle.resume();

    // Reset all piece priorities to default, then boost head & tail pieces for instant container probing
    const int total_pieces = active_info->num_pieces();
    for (int p = first_piece; p <= last_piece && p < total_pieces; ++p) {
      active_handle.piece_priority(lt::piece_index_t{p}, lt::default_priority);
    }

    const int head_count = std::min(12, last_piece - first_piece + 1);
    for (int i = 0; i < head_count; ++i) {
      const lt::piece_index_t p{first_piece + i};
      active_handle.piece_priority(p, lt::top_priority);
      active_handle.set_piece_deadline(p, (i + 1) * 80);
    }

    const int tail_count = std::min(5, std::max(0, last_piece - first_piece + 1 - head_count));
    for (int i = 0; i < tail_count; ++i) {
      const lt::piece_index_t p{last_piece - i};
      active_handle.piece_priority(p, lt::top_priority);
      active_handle.set_piece_deadline(p, 250 + i * 100);
    }

    stream_emitted = false;
    phase = "buffering";
    emit_phase_status_locked();
    check_ready_to_stream_locked();
    check_subtitles_ready_locked();
    cv.notify_all();
  }

  void check_ready_to_stream_locked() {
    if (stream_emitted || !active_handle.is_valid() || active_file_index < 0) return;
    // Wait until the very first piece of the selected file is hashed & ready so libmpv starts cleanly at 0ms
    if (active_handle.have_piece(lt::piece_index_t{first_piece})) {
      stream_emitted = true;
      phase = "streaming";
      PendingUiEvent ev;
      ev.kind = PendingUiEvent::Kind::StreamReady;
      ev.stream_url = std::format("http://127.0.0.1:{}/stream/{}/{}", http_port, stream_token, active_file_index);
      ev.title = active_file_name;
      ev.file_size = active_file_size;
      ev.file_index = active_file_index;
      post_event(std::move(ev));
    }
  }

  void check_subtitles_ready_locked() {
    if (!active_handle.is_valid()) return;
    for (auto& sub : tracked_subtitles) {
      if (sub.emitted) continue;
      bool all_have = true;
      for (int p = sub.first_piece; p <= sub.last_piece; ++p) {
        if (!active_handle.have_piece(lt::piece_index_t{p})) {
          all_have = false;
          break;
        }
      }
      if (all_have && std::filesystem::exists(sub.disk_path)) {
        sub.emitted = true;
        PendingUiEvent ev;
        ev.kind = PendingUiEvent::Kind::SubtitleReady;
        ev.local_path = sub.disk_path.wstring();
        post_event(std::move(ev));
      }
    }
  }

  void handle_http_request(const httplib::Request& req, httplib::Response& res, bool is_head) {
    if (req.matches.size() < 3) {
      res.status = 400;
      return;
    }
    const std::string token = req.matches[1].str();
    int req_file_idx = -1;
    try {
      req_file_idx = std::stoi(req.matches[2].str());
    } catch (...) {
      res.status = 400;
      return;
    }

    uint64_t gen = 0;
    uint64_t sgen = 0;
    int64_t total_size = 0;
    std::string mime;
    std::shared_ptr<const lt::torrent_info> ti;
    lt::torrent_handle handle;
    int f_first = 0;
    int f_last = 0;

    {
      std::lock_guard lk(mu);
      if (stopping || token != stream_token || !active_info || !active_handle.is_valid() ||
          req_file_idx != active_file_index) {
        res.status = 404;
        return;
      }
      gen = generation;
      sgen = stream_generation;
      total_size = active_file_size;
      mime = active_file_mime;
      ti = active_info;
      handle = active_handle;
      f_first = first_piece;
      f_last = last_piece;
    }

    res.set_header("Accept-Ranges", "bytes");
    res.set_header("Cache-Control", "no-store");

    if (!req.ranges.empty()) {
      const auto& r = req.ranges[0];
      if (r.first >= 0 && r.first >= total_size) {
        res.status = 416;
        res.set_header("Content-Range", std::format("bytes */{}", total_size));
        return;
      }
      if (r.first >= 0 && r.second >= 0 && r.second < r.first) {
        res.status = 416;
        res.set_header("Content-Range", std::format("bytes */{}", total_size));
        return;
      }
    }

    if (is_head || total_size == 0) {
      res.status = 200;
      res.set_header("Content-Type", mime);
      res.set_header("Content-Length", std::to_string(total_size));
      return;
    }

    int64_t range_start = 0;
    if (!req.ranges.empty()) {
      const auto& r = req.ranges[0];
      if (r.first == -1 && r.second > 0) {
        range_start = std::max<int64_t>(0, total_size - r.second);
      } else if (r.first >= 0) {
        range_start = r.first;
      }
    }

    // Prioritize the piece window around range_start immediately (handles seeks!)
    {
      const lt::peer_request start_pr = ti->map_file(lt::file_index_t{req_file_idx}, range_start, 1);
      const int start_p = static_cast<int>(start_pr.piece);
      std::lock_guard lk(mu);
      if (gen == generation && sgen == stream_generation && active_handle.is_valid()) {
        if (last_requested_piece >= 0 && std::abs(start_p - last_requested_piece) > 4) {
          active_handle.clear_piece_deadlines();
        }
        last_requested_piece = start_p;
        for (int i = 0; i <= kLookaheadPieces; ++i) {
          const int p = start_p + i;
          if (p > f_last) break;
          if (!active_handle.have_piece(lt::piece_index_t{p})) {
            active_handle.piece_priority(lt::piece_index_t{p}, lt::top_priority);
            active_handle.set_piece_deadline(lt::piece_index_t{p}, (i + 1) * 70);
          }
        }
      }
    }

    res.status = req.ranges.empty() ? 200 : 206;
    res.set_content_provider(
        static_cast<size_t>(total_size),
        mime,
        [this, gen, sgen, req_file_idx, total_size, ti, f_last](
            size_t offset, size_t max_len, httplib::DataSink& sink) -> bool {
          const int64_t file_pos = static_cast<int64_t>(offset);
          if (file_pos >= total_size) {
            sink.done();
            return true;
          }

          const lt::peer_request pr = ti->map_file(lt::file_index_t{req_file_idx}, file_pos, 1);
          const int piece_idx = static_cast<int>(pr.piece);
          const int piece_size = ti->piece_size(pr.piece);
          const int in_piece_off = pr.start;
          const size_t avail_in_piece = static_cast<size_t>(std::max(0, piece_size - in_piece_off));
          const size_t to_send = std::min({max_len, kHttpChunkSize, avail_in_piece});
          if (to_send == 0) {
            sink.done();
            return true;
          }

          PiecePtr piece_data;
          {
            std::unique_lock lk(mu);
            bool boosted_window = false;
            while (true) {
              if (stopping || gen != generation || sgen != stream_generation || !active_handle.is_valid() ||
                  !sink.is_writable()) {
                return false;
              }

              piece_data = get_piece_cache_locked(piece_idx);
              if (piece_data) break;

              if (!active_handle.have_piece(lt::piece_index_t{piece_idx})) {
                if (!boosted_window) {
                  boosted_window = true;
                  last_requested_piece = piece_idx;
                  for (int i = 0; i <= kLookaheadPieces; ++i) {
                    const int p = piece_idx + i;
                    if (p > f_last) break;
                    if (!active_handle.have_piece(lt::piece_index_t{p})) {
                      active_handle.piece_priority(lt::piece_index_t{p}, lt::top_priority);
                      active_handle.set_piece_deadline(lt::piece_index_t{p}, (i + 1) * 70);
                    }
                  }
                }
                cv.wait_for(lk, std::chrono::milliseconds(100));
                continue;
              }

              if (failed_reads.contains(piece_idx)) {
                failed_reads.erase(piece_idx);
              }
              if (!pending_reads.contains(piece_idx)) {
                pending_reads.insert(piece_idx);
                active_handle.read_piece(lt::piece_index_t{piece_idx});
              }

              // Opportunistically prefetch next piece if already downloaded
              const int next_p = piece_idx + 1;
              if (next_p <= f_last && !piece_cache.contains(next_p) && !pending_reads.contains(next_p) &&
                  active_handle.have_piece(lt::piece_index_t{next_p})) {
                pending_reads.insert(next_p);
                active_handle.read_piece(lt::piece_index_t{next_p});
              }

              cv.wait_for(lk, std::chrono::milliseconds(100));
              if (failed_reads.contains(piece_idx)) {
                return false;
              }
            }
          }

          if (static_cast<size_t>(in_piece_off) + to_send > piece_data->size()) {
            return false;
          }
          if (!sink.write(piece_data->data() + in_piece_off, to_send)) {
            return false;
          }
          return true;
        });
  }

  void worker_loop() {
    auto last_status_poll = std::chrono::steady_clock::now();
    while (!stopping) {
      if (session) {
        session->wait_for_alert(std::chrono::milliseconds(120));
        std::vector<lt::alert*> alerts;
        session->pop_alerts(&alerts);

        bool need_cv_notify = false;
        for (lt::alert* a : alerts) {
          if (auto* mra = lt::alert_cast<lt::metadata_received_alert>(a)) {
            std::lock_guard lk(mu);
            if (mra->handle == active_handle) {
              handle_metadata_locked(mra->handle.torrent_file());
              need_cv_notify = true;
            }
          } else if (auto* ata = lt::alert_cast<lt::add_torrent_alert>(a)) {
            std::lock_guard lk(mu);
            if (ata->error) {
              phase = "error";
              last_error = ata->error.message();
              PendingUiEvent ev;
              ev.kind = PendingUiEvent::Kind::Osd;
              ev.osd_text = std::format("Torrent error: {}", last_error);
              post_event(std::move(ev));
            } else if (ata->handle == active_handle && ata->handle.torrent_file()) {
              handle_metadata_locked(ata->handle.torrent_file());
              need_cv_notify = true;
            }
          } else if (auto* pfa = lt::alert_cast<lt::piece_finished_alert>(a)) {
            std::lock_guard lk(mu);
            if (pfa->handle == active_handle) {
              check_ready_to_stream_locked();
              check_subtitles_ready_locked();
              need_cv_notify = true;
            }
          } else if (auto* rpa = lt::alert_cast<lt::read_piece_alert>(a)) {
            std::lock_guard lk(mu);
            if (rpa->handle == active_handle) {
              if (!rpa->error && rpa->buffer && rpa->size > 0) {
                auto buf = std::make_shared<std::vector<char>>(rpa->buffer.get(), rpa->buffer.get() + rpa->size);
                put_piece_cache_locked(static_cast<int>(rpa->piece), std::move(buf));
              } else {
                put_piece_cache_locked(static_cast<int>(rpa->piece), nullptr);
              }
              need_cv_notify = true;
            }
          } else if (auto* tea = lt::alert_cast<lt::torrent_error_alert>(a)) {
            std::lock_guard lk(mu);
            if (tea->handle == active_handle) {
              phase = "error";
              last_error = tea->error.message();
              PendingUiEvent ev;
              ev.kind = PendingUiEvent::Kind::Osd;
              ev.osd_text = std::format("Torrent error: {}", last_error);
              post_event(std::move(ev));
              need_cv_notify = true;
            }
          } else if (auto* sua = lt::alert_cast<lt::state_update_alert>(a)) {
            std::lock_guard lk(mu);
            for (const auto& st : sua->status) {
              if (st.handle != active_handle) continue;
              publish_status_locked(st);
            }
          }
        }
        if (need_cv_notify) {
          cv.notify_all();
        }

        const auto now = std::chrono::steady_clock::now();
        if (now - last_status_poll >= std::chrono::milliseconds(400)) {
          last_status_poll = now;
          bool has_active = false;
          {
            std::lock_guard lk(mu);
            has_active = active_handle.is_valid();
            if (has_active) {
              check_ready_to_stream_locked();
              check_subtitles_ready_locked();
            }
          }
          if (has_active) {
            session->post_torrent_updates(lt::torrent_handle::query_pieces);
          }
        }
      } else {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
      }
    }
  }

  void publish_status_locked(const lt::torrent_status& st) {
    TorrentStatusSnapshot snap;
    snap.active = true;
    snap.phase = phase;
    snap.download_rate = st.download_payload_rate;
    snap.upload_rate = st.upload_payload_rate;
    snap.peers = st.num_peers;
    snap.seeds = st.num_seeds;
    snap.video_count = static_cast<int>(video_files.size());
    snap.active_file_index = active_file_index;
    snap.file_size = active_file_size;
    snap.error = last_error;

    if (!active_file_name.empty()) {
      snap.title = active_file_name;
    } else if (active_info && !active_info->name().empty()) {
      snap.title = active_info->name();
    } else if (!st.name.empty()) {
      snap.title = st.name;
    } else {
      snap.title = "Magnet";
    }

    if (active_info && active_file_index >= 0 && last_piece >= first_piece && !st.pieces.empty()) {
      const int piece_span = last_piece - first_piece + 1;
      int completed_pieces = 0;
      int seg_start = -1;
      for (int i = 0; i < piece_span; ++i) {
        const lt::piece_index_t p{first_piece + i};
        const bool have = st.pieces.get_bit(p);
        if (have) {
          ++completed_pieces;
          if (seg_start < 0) seg_start = i;
        } else if (seg_start >= 0) {
          const double s_pct = (static_cast<double>(seg_start) / piece_span) * 100.0;
          const double e_pct = (static_cast<double>(i) / piece_span) * 100.0;
          snap.segments.emplace_back(s_pct, e_pct);
          seg_start = -1;
        }
      }
      if (seg_start >= 0) {
        const double s_pct = (static_cast<double>(seg_start) / piece_span) * 100.0;
        snap.segments.emplace_back(s_pct, 100.0);
      }

      snap.progress = (static_cast<double>(completed_pieces) / piece_span) * 100.0;
      snap.downloaded_bytes = static_cast<int64_t>(
          (static_cast<double>(completed_pieces) / piece_span) * static_cast<double>(active_file_size));

      if (completed_pieces == piece_span && stream_emitted) {
        phase = "seeding";
        snap.phase = "seeding";
      }
    } else {
      snap.progress = st.progress * 100.0;
    }

    PendingUiEvent ev;
    ev.kind = PendingUiEvent::Kind::StatusUpdated;
    ev.status = std::move(snap);
    post_event(std::move(ev));
  }
};

TorrentEngine::TorrentEngine() : impl_(std::make_unique<Impl>()) {}

TorrentEngine::~TorrentEngine() {
  shutdown();
}

Result<> TorrentEngine::initialize(HWND notify_hwnd, Callbacks callbacks) {
  impl_->notify_hwnd = notify_hwnd;
  impl_->callbacks = std::move(callbacks);
  impl_->stream_token = random_hex_token();

  impl_->http_server.Get(R"(/stream/([0-9a-fA-F]+)/(\d+))",
                         [this](const httplib::Request& req, httplib::Response& res) {
                           impl_->handle_http_request(req, res, req.method == "HEAD");
                         });

  impl_->http_port = impl_->http_server.bind_to_any_port("127.0.0.1");
  if (impl_->http_port <= 0) {
    return std::unexpected("Failed to bind local torrent HTTP streaming server");
  }

  impl_->http_thread = std::thread([this]() { impl_->http_server.listen_after_bind(); });

  lt::settings_pack pack;
  pack.set_str(lt::settings_pack::user_agent, "PebbleMedia/0.1");
  pack.set_bool(lt::settings_pack::enable_dht, true);
  pack.set_bool(lt::settings_pack::enable_lsd, true);
  pack.set_bool(lt::settings_pack::enable_upnp, true);
  pack.set_bool(lt::settings_pack::enable_natpmp, true);
  pack.set_str(lt::settings_pack::dht_bootstrap_nodes,
               "router.bittorrent.com:6881,router.utorrent.com:6881,"
               "dht.transmissionbt.com:6881,dht.aelitis.com:6881");
  pack.set_int(lt::settings_pack::alert_mask,
               lt::alert_category::status | lt::alert_category::piece_progress |
                   lt::alert_category::error | lt::alert_category::storage);
  pack.set_int(lt::settings_pack::request_timeout, 12);
  pack.set_int(lt::settings_pack::peer_connect_timeout, 6);
  pack.set_int(lt::settings_pack::connections_limit, 200);

  lt::session_params sparams(std::move(pack));
  impl_->session = std::make_unique<lt::session>(std::move(sparams));

  impl_->stopping = false;
  impl_->worker_thread = std::thread([this]() { impl_->worker_loop(); });
  return {};
}

void TorrentEngine::shutdown() {
  if (!impl_) return;
  impl_->stopping = true;
  std::filesystem::path old_cache;
  {
    std::lock_guard lk(impl_->mu);
    impl_->stop_active_torrent_locked(&old_cache);
  }
  impl_->http_server.stop();
  if (impl_->http_thread.joinable()) {
    impl_->http_thread.join();
  }
  if (impl_->worker_thread.joinable()) {
    impl_->worker_thread.join();
  }
  impl_->session.reset();
  if (!old_cache.empty()) {
    std::error_code ec;
    std::filesystem::remove_all(old_cache, ec);
  }
  // Clean entire torrent_cache root on clean exit
  std::error_code ec;
  std::filesystem::remove_all(torrent_cache_root(), ec);
}

void TorrentEngine::process_events() {
  std::deque<PendingUiEvent> batch;
  {
    std::lock_guard lk(impl_->event_mu);
    batch.swap(impl_->events);
  }
  for (const auto& ev : batch) {
    switch (ev.kind) {
      case PendingUiEvent::Kind::FilesReady:
        if (impl_->callbacks.on_files_ready) {
          impl_->callbacks.on_files_ready(ev.info_hash, ev.title, ev.videos, ev.subtitle_count);
        }
        break;
      case PendingUiEvent::Kind::StreamReady:
        if (impl_->callbacks.on_stream_ready) {
          impl_->callbacks.on_stream_ready(ev.stream_url, ev.title, ev.file_size, ev.file_index);
        }
        break;
      case PendingUiEvent::Kind::SubtitleReady:
        if (impl_->callbacks.on_subtitle_ready) {
          impl_->callbacks.on_subtitle_ready(ev.local_path);
        }
        break;
      case PendingUiEvent::Kind::StatusUpdated:
        if (impl_->callbacks.on_status_updated) {
          impl_->callbacks.on_status_updated(ev.status);
        }
        break;
      case PendingUiEvent::Kind::Osd:
        if (impl_->callbacks.on_osd) {
          impl_->callbacks.on_osd(ev.osd_text);
        }
        break;
    }
  }
}

void TorrentEngine::open_magnet(std::string_view magnet_uri) {
  if (!impl_->session) return;

  lt::error_code ec;
  lt::add_torrent_params atp = lt::parse_magnet_uri(std::string(magnet_uri), ec);
  if (ec) {
    PendingUiEvent ev;
    ev.kind = PendingUiEvent::Kind::Osd;
    ev.osd_text = std::format("Invalid magnet URI: {}", ec.message());
    impl_->post_event(std::move(ev));
    return;
  }
  append_fallback_trackers(atp);

  std::filesystem::path old_cache;
  std::filesystem::path new_cache;
  {
    std::lock_guard lk(impl_->mu);
    impl_->stop_active_torrent_locked(&old_cache);
    impl_->source_uri = std::string(magnet_uri);
    impl_->phase = "metadata";
    new_cache = torrent_cache_root() / std::format(L"session_{}", impl_->generation);
    std::error_code fs_ec;
    std::filesystem::create_directories(new_cache, fs_ec);
    impl_->current_cache_dir = new_cache;

    atp.save_path = utf8_path_str(new_cache);
    impl_->active_handle = impl_->session->add_torrent(std::move(atp), ec);
    if (ec || !impl_->active_handle.is_valid()) {
      impl_->phase = "error";
      impl_->last_error = ec ? ec.message() : "Failed to add magnet";
    }
  }

  if (!old_cache.empty()) {
    std::error_code rm_ec;
    std::filesystem::remove_all(old_cache, rm_ec);
  }

  PendingUiEvent st;
  st.kind = PendingUiEvent::Kind::StatusUpdated;
  st.status = TorrentStatusSnapshot{
      .active = true,
      .phase = ec ? "error" : "metadata",
      .title = "Magnet",
      .error = ec ? ec.message() : "",
  };
  impl_->post_event(std::move(st));
}

void TorrentEngine::open_torrent_file(const std::filesystem::path& torrent_path) {
  if (!impl_->session) return;

  lt::error_code ec;
  auto ti = std::make_shared<lt::torrent_info>(utf8_path_str(torrent_path), ec);
  if (ec || !ti) {
    PendingUiEvent ev;
    ev.kind = PendingUiEvent::Kind::Osd;
    ev.osd_text = std::format("Invalid torrent file: {}", ec ? ec.message() : "parse failed");
    impl_->post_event(std::move(ev));
    return;
  }

  std::filesystem::path old_cache;
  std::filesystem::path new_cache;
  {
    std::lock_guard lk(impl_->mu);
    impl_->stop_active_torrent_locked(&old_cache);
    impl_->source_uri = to_utf8(torrent_path.wstring());
    impl_->phase = "metadata";
    new_cache = torrent_cache_root() / std::format(L"session_{}", impl_->generation);
    std::error_code fs_ec;
    std::filesystem::create_directories(new_cache, fs_ec);
    impl_->current_cache_dir = new_cache;

    lt::add_torrent_params atp;
    atp.ti = ti;
    atp.save_path = utf8_path_str(new_cache);
    atp.file_priorities.assign(static_cast<size_t>(ti->num_files()), lt::dont_download);

    impl_->active_handle = impl_->session->add_torrent(std::move(atp), ec);
    if (ec || !impl_->active_handle.is_valid()) {
      impl_->phase = "error";
      impl_->last_error = ec ? ec.message() : "Failed to add torrent";
    } else {
      impl_->handle_metadata_locked(ti);
    }
  }

  if (!old_cache.empty()) {
    std::error_code rm_ec;
    std::filesystem::remove_all(old_cache, rm_ec);
  }
}

void TorrentEngine::select_file(int file_index) {
  std::lock_guard lk(impl_->mu);
  impl_->select_file_locked(file_index);
}

void TorrentEngine::stop() {
  std::filesystem::path old_cache;
  {
    std::lock_guard lk(impl_->mu);
    if (!impl_->active_handle.is_valid() && impl_->phase == "idle") return;
    impl_->stop_active_torrent_locked(&old_cache);
  }
  if (!old_cache.empty()) {
    std::error_code ec;
    std::filesystem::remove_all(old_cache, ec);
  }
  impl_->emit_idle_status();
}

bool TorrentEngine::is_active() const {
  std::lock_guard lk(impl_->mu);
  return impl_->active_handle.is_valid();
}

std::string TorrentEngine::current_source_uri() const {
  std::lock_guard lk(impl_->mu);
  return impl_->source_uri;
}

bool TorrentEngine::is_magnet_uri(std::string_view s) {
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '"' || s.front() == '\'')) {
    s.remove_prefix(1);
  }
  if (s.size() < 7) return false;
  return _strnicmp(s.data(), "magnet:", 7) == 0;
}

bool TorrentEngine::is_torrent_path(const std::filesystem::path& p) {
  const std::string ext = lower_ascii(to_utf8(p.extension().wstring()));
  return ext == ".torrent";
}

}  // namespace pebble
