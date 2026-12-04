#include "mpv_engine.hpp"

#include <nlohmann/json.hpp>
#include <shlobj.h>
#include <wil/resource.h>

#include <algorithm>
#include <clocale>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>

namespace pebble {
namespace {

enum ReplyUserdata : uint64_t {
  kObsPause = 1,
  kObsTimePos,
  kObsDuration,
  kObsVolume,
  kObsMute,
  kObsSpeed,
  kObsTrackList,
  kObsChapterList,
  kObsVideoParams,
  kObsVideoFormat,
  kObsHwdecCurrent,
  kObsAudioCodec,
  kObsFps,
  kObsDroppedFrames,
  kObsCacheDuration,
  kObsMediaTitle
};

const mpv_node* map_get(const mpv_node* map_node, std::string_view key) {
  if (!map_node || map_node->format != MPV_FORMAT_NODE_MAP || !map_node->u.list) return nullptr;
  const auto* list = map_node->u.list;
  for (int i = 0; i < list->num; ++i) {
    if (list->keys[i] && key == list->keys[i]) {
      return &list->values[i];
    }
  }
  return nullptr;
}

std::string map_str(const mpv_node* map_node, std::string_view key) {
  if (const auto* n = map_get(map_node, key); n && n->format == MPV_FORMAT_STRING && n->u.string) {
    return n->u.string;
  }
  return {};
}

int64_t map_int(const mpv_node* map_node, std::string_view key, int64_t fallback = 0) {
  if (const auto* n = map_get(map_node, key); n && n->format == MPV_FORMAT_INT64) {
    return n->u.int64;
  }
  return fallback;
}

double map_double(const mpv_node* map_node, std::string_view key, double fallback = 0.0) {
  if (const auto* n = map_get(map_node, key)) {
    if (n->format == MPV_FORMAT_DOUBLE) return n->u.double_;
    if (n->format == MPV_FORMAT_INT64) return static_cast<double>(n->u.int64);
  }
  return fallback;
}

bool map_flag(const mpv_node* map_node, std::string_view key, bool fallback = false) {
  if (const auto* n = map_get(map_node, key); n && n->format == MPV_FORMAT_FLAG) {
    return n->u.flag != 0;
  }
  return fallback;
}

std::string upper_ascii(std::string s) {
  for (char& ch : s) {
    if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
  }
  return s;
}

bool is_subtitle_ext(const std::filesystem::path& p) {
  const std::string ext = upper_ascii(to_utf8(p.extension().wstring()));
  return ext == ".SRT" || ext == ".ASS" || ext == ".SSA" || ext == ".VTT" ||
         ext == ".SUB" || ext == ".IDX" || ext == ".SUP" || ext == ".LRC";
}

std::string default_screenshot_dir() {
  wil::unique_cotaskmem_string pics;
  std::filesystem::path dir;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures, 0, nullptr, &pics)) && pics) {
    dir = std::filesystem::path(pics.get()) / L"Pebble";
  } else {
    dir = exe_directory() / L"screenshots";
  }
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  return to_utf8(dir.wstring());
}

std::filesystem::path state_file_path() {
  wchar_t local_app[MAX_PATH]{};
  GetEnvironmentVariableW(L"LOCALAPPDATA", local_app, MAX_PATH);
  const auto dir = std::filesystem::path(local_app) / L"PebbleMedia";
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  return dir / L"state.json";
}

bool is_mount_uri_str(std::string_view s) {
  return s.size() > 15 && _strnicmp(s.data(), "pebble-mount://", 15) == 0;
}

bool paths_equal(std::string_view a, std::string_view b) {
  if (a.find("://") != std::string_view::npos || b.find("://") != std::string_view::npos ||
      is_mount_uri_str(a) || is_mount_uri_str(b)) {
    return a.size() == b.size() && _strnicmp(a.data(), b.data(), a.size()) == 0;
  }
  const std::wstring wa = std::filesystem::path(to_wide(a)).lexically_normal().wstring();
  const std::wstring wb = std::filesystem::path(to_wide(b)).lexically_normal().wstring();
  return wa.size() == wb.size() && _wcsnicmp(wa.c_str(), wb.c_str(), wa.size()) == 0;
}

std::string format_hms(double sec) {
  const int64_t total = std::max<int64_t>(0, static_cast<int64_t>(sec));
  const int64_t h = total / 3600;
  const int64_t m = (total % 3600) / 60;
  const int64_t s = total % 60;
  if (h > 0) return std::format("{:02}:{:02}:{:02}", h, m, s);
  return std::format("{:02}:{:02}", m, s);
}

// libmpv uses a steep cubic curve (v/100)^3, making mid-high values overly quiet.
// Map UI 0..100 to a balanced quadratic curve (v/100)^2 via mpv = 100*(v/100)^(2/3),
// and pass 100..150 directly as software boost.
double ui_vol_to_mpv(double ui_vol) {
  const double v = std::clamp(ui_vol, 0.0, 200.0);
  if (v <= 0.0) return 0.0;
  if (v <= 100.0) return 100.0 * std::pow(v / 100.0, 2.0 / 3.0);
  return v;
}

double mpv_vol_to_ui(double mpv_vol) {
  const double v = std::clamp(mpv_vol, 0.0, 200.0);
  if (v <= 0.0) return 0.0;
  if (v <= 100.0) return 100.0 * std::pow(v / 100.0, 1.5);
  return v;
}

}  // namespace

MpvEngine::~MpvEngine() {
  shutdown();
}

void MpvEngine::on_wakeup_thunk(void* ctx) noexcept {
  auto* self = static_cast<MpvEngine*>(ctx);
  if (self && self->notify_hwnd_) {
    PostMessageW(self->notify_hwnd_, WM_APP_MPV_WAKEUP, 0, 0);
  }
}

void MpvEngine::set_option_or_throw(const char* name, const char* value) {
  if (mpv_) mpv_set_option_string(mpv_, name, value);
}

Result<> MpvEngine::initialize(HWND video_hwnd, HWND notify_hwnd, Callbacks callbacks) {
  notify_hwnd_ = notify_hwnd;
  callbacks_ = std::move(callbacks);

  std::setlocale(LC_NUMERIC, "C");
  mpv_ = mpv_create();
  if (!mpv_) {
    return std::unexpected("mpv_create() failed");
  }

  int64_t wid = reinterpret_cast<intptr_t>(video_hwnd);
  if (const int err = mpv_set_option(mpv_, "wid", MPV_FORMAT_INT64, &wid); err < 0) {
    return std::unexpected(std::format("mpv_set_option(wid) failed: {}", mpv_error_string(err)));
  }

  // Modern Windows D3D11 + libplacebo + High-Quality Upscaling & Zero-Copy HDR Pipeline
  set_option_or_throw("vo", "gpu-next");
  set_option_or_throw("gpu-api", "d3d11");
  set_option_or_throw("gpu-context", "d3d11");
  set_option_or_throw("hwdec", "d3d11va,d3d11va-copy");
  set_option_or_throw("scale", "ewa_lanczossharp");
  set_option_or_throw("cscale", "ewa_lanczos");
  set_option_or_throw("dscale", "mitchell");
  set_option_or_throw("correct-downscaling", "yes");
  set_option_or_throw("linear-downscaling", "yes");
  set_option_or_throw("sigmoid-upscaling", "yes");
  set_option_or_throw("icc-profile-auto", "no");
  set_option_or_throw("gamut-mapping-mode", "perceptual");
  set_option_or_throw("target-colorspace-hint", "yes");
  set_option_or_throw("tone-mapping", "spline");
  set_option_or_throw("hdr-compute-peak", "yes");
  set_option_or_throw("d3d11-flip", "yes");
  set_option_or_throw("screenshot-format", "png");
  set_option_or_throw("screenshot-directory", default_screenshot_dir().c_str());

  // Resilient Deep Container Parser & Large 4K UHD Demuxer Cache
  set_option_or_throw("demuxer-lavf-probesize", "33554432");
  set_option_or_throw("demuxer-lavf-analyzeduration", "10");
  set_option_or_throw("demuxer-lavf-o", "fflags=+genpts+discardcorrupt");
  set_option_or_throw("demuxer-max-bytes", "256MiB");
  set_option_or_throw("demuxer-max-back-bytes", "128MiB");
  set_option_or_throw("demuxer-readahead-secs", "60");
  set_option_or_throw("demuxer-mkv-subtitle-preroll", "yes");
  set_option_or_throw("force-seekable", "yes");
  set_option_or_throw("network-timeout", "30");
  set_option_or_throw("stream-lavf-o", "reconnect=1,reconnect_streamed=1,reconnect_delay_max=5");

  // Audio & Smart Subtitle Charset Detection
  set_option_or_throw("ao", "wasapi");
  set_option_or_throw("volume-max", "250");
  set_option_or_throw("audio-normalize-downmix", "no");
  set_option_or_throw("sub-auto", "fuzzy");
  set_option_or_throw("sub-codepage", "uchardet");
  set_option_or_throw("sub-fix-timing", "yes");
  set_option_or_throw("sub-ass-use-video-data", "all");
  set_option_or_throw("audio-file-auto", "fuzzy");
  set_option_or_throw("slang", "zh,chi,chs,sc,zho,en,eng");
  set_option_or_throw("alang", "en,eng,zh,chi,zho,jpn");

  // Accurate Seeking & Host-Driven Controls (disable mpv built-in OSC/input)
  set_option_or_throw("hr-seek", "yes");
  set_option_or_throw("keep-open", "yes");
  set_option_or_throw("idle", "yes");
  set_option_or_throw("osc", "no");
  set_option_or_throw("osd-level", "0");
  set_option_or_throw("input-default-bindings", "no");
  set_option_or_throw("input-vo-keyboard", "no");
  set_option_or_throw("input-cursor", "no");
  set_option_or_throw("cursor-autohide", "no");
  set_option_or_throw("background-color", "#000000");

  double initial_vol = ui_vol_to_mpv(playback_.volume);
  mpv_set_option(mpv_, "volume", MPV_FORMAT_DOUBLE, &initial_vol);

  if (const int err = mpv_initialize(mpv_); err < 0) {
    mpv_destroy(mpv_);
    mpv_ = nullptr;
    return std::unexpected(std::format("mpv_initialize() failed: {}", mpv_error_string(err)));
  }

  mpv_observe_property(mpv_, kObsPause, "pause", MPV_FORMAT_FLAG);
  mpv_observe_property(mpv_, kObsTimePos, "time-pos", MPV_FORMAT_DOUBLE);
  mpv_observe_property(mpv_, kObsDuration, "duration", MPV_FORMAT_DOUBLE);
  mpv_observe_property(mpv_, kObsVolume, "volume", MPV_FORMAT_DOUBLE);
  mpv_observe_property(mpv_, kObsMute, "mute", MPV_FORMAT_FLAG);
  mpv_observe_property(mpv_, kObsSpeed, "speed", MPV_FORMAT_DOUBLE);
  mpv_observe_property(mpv_, kObsTrackList, "track-list", MPV_FORMAT_NODE);
  mpv_observe_property(mpv_, kObsChapterList, "chapter-list", MPV_FORMAT_NODE);
  mpv_observe_property(mpv_, kObsVideoParams, "video-params", MPV_FORMAT_NODE);
  mpv_observe_property(mpv_, kObsVideoFormat, "video-format", MPV_FORMAT_STRING);
  mpv_observe_property(mpv_, kObsHwdecCurrent, "hwdec-current", MPV_FORMAT_STRING);
  mpv_observe_property(mpv_, kObsAudioCodec, "audio-codec-name", MPV_FORMAT_STRING);
  mpv_observe_property(mpv_, kObsFps, "estimated-vf-fps", MPV_FORMAT_DOUBLE);
  mpv_observe_property(mpv_, kObsDroppedFrames, "frame-drop-count", MPV_FORMAT_INT64);
  mpv_observe_property(mpv_, kObsCacheDuration, "demuxer-cache-duration", MPV_FORMAT_DOUBLE);
  mpv_observe_property(mpv_, kObsMediaTitle, "media-title", MPV_FORMAT_STRING);

  mpv_set_wakeup_callback(mpv_, &MpvEngine::on_wakeup_thunk, this);
  load_state();
  return {};
}

void MpvEngine::shutdown() {
  if (mpv_) {
    commit_current_position();
    save_state();
    mpv_set_wakeup_callback(mpv_, nullptr, nullptr);
    mpv_terminate_destroy(mpv_);
    mpv_ = nullptr;
  }
}

void MpvEngine::process_events() {
  if (!mpv_) return;
  while (mpv_event* ev = mpv_wait_event(mpv_, 0.0)) {
    if (ev->event_id == MPV_EVENT_NONE) break;
    handle_event(ev);
  }
}

void MpvEngine::handle_event(mpv_event* ev) {
  switch (ev->event_id) {
    case MPV_EVENT_FILE_LOADED: {
      loaded_playlist_index_ = active_playlist_index_;
      refresh_media_metadata();
      const double tail_margin =
          (playback_.duration > 30.0) ? 8.0 : std::min(3.0, playback_.duration * 0.1);
      if (remember_position_ && pending_resume_pos_ > 2.0 &&
          (playback_.duration <= 0.0 || pending_resume_pos_ < playback_.duration - tail_margin)) {
        const double target = pending_resume_pos_;
        pending_resume_pos_ = 0.0;
        resuming_seek_pending_ = true;
        playback_.current_time = target;
        const std::string sec_str = std::format("{:.3f}", target);
        const char* cmd[] = {"seek", sec_str.c_str(), "absolute", nullptr};
        mpv_command(mpv_, cmd);
        if (callbacks_.on_osd) {
          callbacks_.on_osd(std::format("Resumed · {}", format_hms(target)));
        }
      } else {
        pending_resume_pos_ = 0.0;
        resuming_seek_pending_ = false;
      }
      if (!pending_stream_subtitles_.empty()) {
        for (size_t si = 0; si < pending_stream_subtitles_.size(); ++si) {
          const char* mode = (si == 0) ? "select" : "auto";
          const char* scmd[] = {"sub-add", pending_stream_subtitles_[si].c_str(), mode, nullptr};
          mpv_command(mpv_, scmd);
        }
        pending_stream_subtitles_.clear();
      }
      emit_playback_state(true);
      emit_telemetry();
      if (callbacks_.on_media_loaded) callbacks_.on_media_loaded();
      break;
    }
    case MPV_EVENT_PLAYBACK_RESTART:
    case MPV_EVENT_SEEK:
      resuming_seek_pending_ = false;
      emit_playback_state(true);
      break;
    case MPV_EVENT_VIDEO_RECONFIG:
      emit_telemetry();
      break;
    case MPV_EVENT_END_FILE: {
      const auto* end = static_cast<mpv_event_end_file*>(ev->data);
      if (end && end->reason == MPV_END_FILE_REASON_EOF) {
        if (loaded_playlist_index_ >= 0 && loaded_playlist_index_ < static_cast<int>(playlist_.size())) {
          playlist_[loaded_playlist_index_].last_pos = 0.0;
          save_state();
        }
        loaded_playlist_index_ = -1;
        resuming_seek_pending_ = false;
      } else if (end && end->reason == MPV_END_FILE_REASON_ERROR) {
        loaded_playlist_index_ = -1;
        resuming_seek_pending_ = false;
        if (callbacks_.on_osd) {
          callbacks_.on_osd(std::format("Playback error: {}", mpv_error_string(end->error)));
        }
      }
      emit_playback_state(true);
      break;
    }
    case MPV_EVENT_PROPERTY_CHANGE:
      if (ev->data) {
        handle_property_change(static_cast<mpv_event_property*>(ev->data));
      }
      break;
    default:
      break;
  }
}

void MpvEngine::handle_property_change(mpv_event_property* prop) {
  if (!prop) return;

  switch (prop->format) {
    case MPV_FORMAT_FLAG: {
      const bool val = *static_cast<int*>(prop->data) != 0;
      if (std::string_view(prop->name) == "pause") {
        playback_.playing = !val;
        emit_playback_state(true);
      } else if (std::string_view(prop->name) == "mute") {
        playback_.muted = val;
        emit_playback_state(true);
      }
      break;
    }
    case MPV_FORMAT_DOUBLE: {
      const double val = *static_cast<double*>(prop->data);
      const std::string_view name(prop->name);
      if (name == "time-pos") {
        if (resuming_seek_pending_) {
          if (val < 1.5) break;
          resuming_seek_pending_ = false;
        }
        playback_.current_time = val;
        if (loaded_playlist_index_ >= 0 && loaded_playlist_index_ < static_cast<int>(playlist_.size())) {
          playlist_[loaded_playlist_index_].last_pos = val;
          const ULONGLONG now = GetTickCount64();
          if (now - last_state_save_ms_ >= 3000) {
            save_state();
          }
        }
        emit_playback_state(false);
      } else if (name == "duration") {
        playback_.duration = val;
        if (loaded_playlist_index_ >= 0 && loaded_playlist_index_ < static_cast<int>(playlist_.size())) {
          playlist_[loaded_playlist_index_].duration = val;
          if (callbacks_.on_playlist_updated) {
            callbacks_.on_playlist_updated(playlist_, active_playlist_index_);
          }
        }
        emit_playback_state(true);
      } else if (name == "volume") {
        playback_.volume = std::round(mpv_vol_to_ui(val));
        emit_playback_state(false);
      } else if (name == "speed") {
        playback_.speed = val;
        emit_playback_state(true);
      } else if (name == "estimated-vf-fps") {
        telemetry_.fps = val;
        emit_telemetry();
      } else if (name == "demuxer-cache-duration") {
        demuxer_cache_sec_ = val;
        if (playback_.duration > 0.0) {
          playback_.buffered = std::clamp(
              ((playback_.current_time + demuxer_cache_sec_) / playback_.duration) * 100.0, 0.0, 100.0);
        }
      }
      break;
    }
    case MPV_FORMAT_INT64: {
      if (std::string_view(prop->name) == "frame-drop-count") {
        telemetry_.dropped_frames = *static_cast<int64_t*>(prop->data);
        emit_telemetry();
      }
      break;
    }
    case MPV_FORMAT_STRING: {
      const char* s = *static_cast<char**>(prop->data);
      const std::string val = s ? s : "";
      const std::string_view name(prop->name);
      if (name == "video-format") {
        video_codec_ = upper_ascii(val);
        emit_telemetry();
      } else if (name == "hwdec-current") {
        hwdec_current_ = val;
        emit_telemetry();
      } else if (name == "audio-codec-name") {
        audio_codec_ = upper_ascii(val);
        emit_telemetry();
      } else if (name == "media-title" && !val.empty()) {
        current_title_ = val;
        if (callbacks_.on_file_ready) {
          callbacks_.on_file_ready(current_title_, telemetry_.hdr_label, playback_.duration, chapters_);
        }
      }
      break;
    }
    case MPV_FORMAT_NODE: {
      const auto* node = static_cast<const mpv_node*>(prop->data);
      const std::string_view name(prop->name);
      if (name == "track-list") {
        parse_track_list(node);
      } else if (name == "chapter-list") {
        parse_chapter_list(node);
      } else if (name == "video-params") {
        parse_video_params(node);
      }
      break;
    }
    default:
      break;
  }
}

void MpvEngine::refresh_media_metadata() {
  if (!mpv_) return;

  if (char* title = mpv_get_property_string(mpv_, "filename")) {
    current_title_ = title;
    mpv_free(title);
  }

  double dur = 0.0;
  if (mpv_get_property(mpv_, "duration", MPV_FORMAT_DOUBLE, &dur) >= 0) {
    playback_.duration = dur;
  }
  int paused = 0;
  if (mpv_get_property(mpv_, "pause", MPV_FORMAT_FLAG, &paused) >= 0) {
    playback_.playing = (paused == 0);
  }

  // Re-assert volume once WASAPI audio session opens for the loaded file
  set_volume(playback_.volume, playback_.muted);
  set_audio_boost(active_boost_);

  if (callbacks_.on_file_ready) {
    callbacks_.on_file_ready(current_title_, telemetry_.hdr_label, playback_.duration, chapters_);
  }
}

void MpvEngine::parse_track_list(const mpv_node* node) {
  subtitle_tracks_.clear();
  audio_tracks_.clear();
  active_sub_id_ = "off";
  active_audio_id_ = "auto";

  if (!node || node->format != MPV_FORMAT_NODE_ARRAY || !node->u.list) return;

  for (int i = 0; i < node->u.list->num; ++i) {
    const mpv_node* item = &node->u.list->values[i];
    const std::string type = map_str(item, "type");
    const int64_t id = map_int(item, "id", -1);
    if (id < 0) continue;

    std::string title = map_str(item, "title");
    std::string lang = map_str(item, "lang");
    std::string codec = upper_ascii(map_str(item, "codec"));
    const bool selected = map_flag(item, "selected", false);
    const bool external = map_flag(item, "external", false);

    std::string label;
    if (!lang.empty() && !title.empty()) {
      label = std::format("{} · {}", upper_ascii(lang), title);
    } else if (!title.empty()) {
      label = title;
    } else if (!lang.empty()) {
      label = std::format("Track {} ({})", id, upper_ascii(lang));
    } else {
      label = std::format("Track {}", id);
    }

    std::string meta = codec;
    if (external) meta = meta.empty() ? "External" : std::format("{} · Ext", meta);

    TrackOption opt{
        .id = std::to_string(id),
        .label = std::move(label),
        .meta = std::move(meta),
        .selected = selected,
    };

    if (type == "sub") {
      if (selected) active_sub_id_ = opt.id;
      subtitle_tracks_.push_back(std::move(opt));
    } else if (type == "audio") {
      if (selected) active_audio_id_ = opt.id;
      audio_tracks_.push_back(std::move(opt));
    }
  }

  subtitle_tracks_.push_back(TrackOption{
      .id = "off",
      .label = "Off",
      .meta = "Disable",
      .selected = (active_sub_id_ == "off"),
  });

  if (callbacks_.on_tracks_updated) {
    callbacks_.on_tracks_updated(subtitle_tracks_, audio_tracks_, active_sub_id_, active_audio_id_);
  }
}

void MpvEngine::parse_chapter_list(const mpv_node* node) {
  chapters_.clear();
  if (!node || node->format != MPV_FORMAT_NODE_ARRAY || !node->u.list) return;

  for (int i = 0; i < node->u.list->num; ++i) {
    const mpv_node* item = &node->u.list->values[i];
    std::string title = map_str(item, "title");
    const double time = map_double(item, "time", 0.0);
    if (title.empty()) title = std::format("Chapter {}", i + 1);
    chapters_.push_back(ChapterItem{.time = time, .label = std::move(title)});
  }

  if (callbacks_.on_file_ready && !current_title_.empty()) {
    callbacks_.on_file_ready(current_title_, telemetry_.hdr_label, playback_.duration, chapters_);
  }
}

void MpvEngine::parse_video_params(const mpv_node* node) {
  if (!node || node->format != MPV_FORMAT_NODE_MAP) return;
  const std::string prev_hdr = telemetry_.hdr_label;
  video_w_ = static_cast<int>(map_int(node, "w", 0));
  video_h_ = static_cast<int>(map_int(node, "h", 0));
  primaries_ = upper_ascii(map_str(node, "primaries"));
  gamma_ = upper_ascii(map_str(node, "gamma"));
  colormatrix_ = upper_ascii(map_str(node, "colormatrix"));
  pixel_format_ = upper_ascii(map_str(node, "hw-pixelformat"));
  if (pixel_format_.empty()) pixel_format_ = upper_ascii(map_str(node, "pixelformat"));
  max_luma_nits_ = static_cast<int>(std::round(map_double(node, "max-luma", 0.0)));
  emit_telemetry();
  if (telemetry_.hdr_label != prev_hdr && callbacks_.on_file_ready && !current_title_.empty()) {
    callbacks_.on_file_ready(current_title_, telemetry_.hdr_label, playback_.duration, chapters_);
  }
}

void MpvEngine::emit_playback_state(bool force) {
  const ULONGLONG now = GetTickCount64();
  if (!force && (now - last_playback_emit_ms_) < 50) return;
  last_playback_emit_ms_ = now;
  if (callbacks_.on_playback_state) {
    callbacks_.on_playback_state(playback_);
  }
}

void MpvEngine::emit_telemetry() {
  if (hwdec_current_.empty() || hwdec_current_ == "no") {
    telemetry_.decoder = "FFmpeg Software";
  } else if (hwdec_current_.find("copy") != std::string::npos) {
    telemetry_.decoder = std::format("{} (Copy)", upper_ascii(hwdec_current_));
  } else {
    telemetry_.decoder = std::format("{} Zero-Copy", upper_ascii(hwdec_current_));
  }

  const bool is_10bit = pixel_format_.find("P010") != std::string::npos ||
                        pixel_format_.find("10") != std::string::npos;
  const bool is_12bit = pixel_format_.find("P012") != std::string::npos ||
                        pixel_format_.find("12") != std::string::npos;
  const std::string depth_tag = is_12bit ? "12-bit" : (is_10bit ? "10-bit" : "");

  if (video_w_ > 0 && video_h_ > 0) {
    telemetry_.stream = video_codec_.empty()
                            ? std::format("{}×{}", video_w_, video_h_)
                            : (depth_tag.empty()
                                   ? std::format("{} · {}×{}", video_codec_, video_w_, video_h_)
                                   : std::format("{} {} · {}×{}", video_codec_, depth_tag, video_w_, video_h_));
  }

  const bool is_dovi = (colormatrix_.find("DOLBY") != std::string::npos ||
                        colormatrix_ == "DOVI");
  const bool is_pq = (gamma_ == "PQ" || gamma_ == "ST2084");
  const bool is_hlg = (gamma_ == "HLG");
  const std::string res_tag = video_w_ >= 3800 ? "4K" : (video_w_ >= 1900 ? "1080p" : (video_h_ > 0 ? std::format("{}p", video_h_) : ""));

  if (is_dovi) {
    telemetry_.hdr_label = res_tag.empty() ? "DoVi" : std::format("{} · DoVi", res_tag);
  } else if (is_pq) {
    telemetry_.hdr_label = res_tag.empty() ? "HDR10" : std::format("{} · HDR10", res_tag);
  } else if (is_hlg) {
    telemetry_.hdr_label = res_tag.empty() ? "HLG" : std::format("{} · HLG", res_tag);
  } else if (is_10bit && res_tag.empty()) {
    telemetry_.hdr_label = "10-bit SDR";
  } else if (is_10bit) {
    telemetry_.hdr_label = std::format("{} · 10-bit", res_tag);
  } else {
    telemetry_.hdr_label = res_tag.empty() ? "SDR" : std::format("{} · SDR", res_tag);
  }

  if (!primaries_.empty() || !gamma_.empty() || is_dovi) {
    const std::string p = is_dovi ? "Dolby Vision" : (primaries_.empty() ? "BT.709" : primaries_);
    const std::string g = gamma_.empty() ? "BT.1886" : gamma_;
    telemetry_.color_space = max_luma_nits_ > 100
                                 ? std::format("{} · {} ({} nits)", p, g, max_luma_nits_)
                                 : std::format("{} · {}", p, g);
  }

  telemetry_.tone_map = tone_map_mode_ == "passthrough"
                            ? "DXGI HDR10 Passthrough"
                            : std::format("libplacebo · {}", tone_map_mode_);

  telemetry_.audio = audio_codec_.empty() ? "WASAPI" : std::format("{} → WASAPI", audio_codec_);

  if (callbacks_.on_telemetry_updated) {
    callbacks_.on_telemetry_updated(telemetry_);
  }
}

void MpvEngine::apply_network_options(const std::vector<std::string>& http_headers,
                                      std::string_view user_agent, bool ignore_tls_errors) {
  if (!mpv_) return;
  if (http_headers.empty()) {
    mpv_node_list empty_list{};
    mpv_node empty_node{};
    empty_node.format = MPV_FORMAT_NODE_ARRAY;
    empty_node.u.list = &empty_list;
    mpv_set_property(mpv_, "http-header-fields", MPV_FORMAT_NODE, &empty_node);
  } else {
    std::vector<mpv_node> items(http_headers.size());
    for (size_t i = 0; i < http_headers.size(); ++i) {
      items[i].format = MPV_FORMAT_STRING;
      items[i].u.string = const_cast<char*>(http_headers[i].c_str());
    }
    mpv_node_list list{};
    list.num = static_cast<int>(items.size());
    list.values = items.data();
    mpv_node arr{};
    arr.format = MPV_FORMAT_NODE_ARRAY;
    arr.u.list = &list;
    mpv_set_property(mpv_, "http-header-fields", MPV_FORMAT_NODE, &arr);
  }
  const std::string ua = user_agent.empty() ? "libmpv" : std::string(user_agent);
  mpv_set_property_string(mpv_, "user-agent", ua.c_str());
  mpv_set_property_string(mpv_, "tls-verify", ignore_tls_errors ? "no" : "yes");
}

void MpvEngine::load_files(const std::vector<std::wstring>& paths, bool replace) {
  if (!mpv_ || paths.empty()) return;

  std::vector<std::wstring> media_paths;
  std::vector<std::wstring> sub_paths;
  for (const auto& p : paths) {
    if (is_subtitle_ext(std::filesystem::path(p))) {
      sub_paths.push_back(p);
    } else {
      media_paths.push_back(p);
    }
  }

  // If user dropped subtitle files while media is loaded, attach via sub-add instead of replacing video
  if (media_paths.empty() && !sub_paths.empty()) {
    for (const auto& sp : sub_paths) {
      add_external_subtitle(sp);
    }
    return;
  }

  if (media_paths.empty()) return;

  commit_current_position();
  loaded_playlist_index_ = -1;
  resuming_seek_pending_ = false;
  pending_stream_subtitles_.clear();
  apply_network_options({}, {}, false);
  (void)replace;

  int first_index = -1;
  for (size_t i = 0; i < media_paths.size(); ++i) {
    const std::filesystem::path fs_path = std::filesystem::path(media_paths[i]).lexically_normal();
    const std::string utf8_path = to_utf8(fs_path.wstring());
    const std::string utf8_name = to_utf8(fs_path.filename().wstring());
    std::string ext = upper_ascii(to_utf8(fs_path.extension().wstring()));
    if (!ext.empty() && ext[0] == '.') ext.erase(ext.begin());

    const int idx = upsert_playlist_item(PlaylistItem{
        .id = {},
        .path = utf8_path,
        .title = utf8_name,
        .meta = ext.empty() ? "MEDIA" : ext,
        .duration = 0.0,
        .last_pos = 0.0,
    });
    if (i == 0) first_index = idx;
  }

  if (first_index < 0 || first_index >= static_cast<int>(playlist_.size())) return;
  active_playlist_index_ = first_index;
  pending_resume_pos_ = remember_position_ ? playlist_[first_index].last_pos : 0.0;
  save_state();

  if (callbacks_.on_playlist_updated) {
    callbacks_.on_playlist_updated(playlist_, active_playlist_index_);
  }

  const char* cmd[] = {"loadfile", playlist_[first_index].path.c_str(), "replace", nullptr};
  mpv_command(mpv_, cmd);
  set_playing(true);

  for (const auto& sp : sub_paths) {
    add_external_subtitle(sp);
  }
}

void MpvEngine::load_url(std::string_view raw_url) {
  if (!mpv_) return;
  std::string url(raw_url);
  while (!url.empty() && (url.front() == ' ' || url.front() == '"' || url.front() == '\'')) url.erase(url.begin());
  while (!url.empty() && (url.back() == ' ' || url.back() == '"' || url.back() == '\'' || url.back() == '\r' || url.back() == '\n')) url.pop_back();
  if (url.empty()) return;

  // If it looks like a local Windows path instead of URL scheme, delegate to load_files
  if (url.find("://") == std::string::npos) {
    const std::wstring wp = to_wide(url);
    if (std::filesystem::exists(wp)) {
      load_files({wp}, true);
      return;
    }
  }

  commit_current_position();
  loaded_playlist_index_ = -1;
  resuming_seek_pending_ = false;
  pending_stream_subtitles_.clear();
  apply_network_options({}, {}, false);

  std::string title = url;
  if (const auto slash = url.find_last_of('/'); slash != std::string::npos && slash + 1 < url.size()) {
    title = url.substr(slash + 1);
    if (const auto q = title.find('?'); q != std::string::npos) title.resize(q);
  }
  if (title.empty()) title = url;

  const int idx = upsert_playlist_item(PlaylistItem{
      .id = {},
      .path = url,
      .title = title,
      .meta = "STREAM",
      .duration = 0.0,
      .last_pos = 0.0,
  });
  active_playlist_index_ = idx;
  pending_resume_pos_ = remember_position_ ? playlist_[idx].last_pos : 0.0;
  save_state();

  if (callbacks_.on_playlist_updated) {
    callbacks_.on_playlist_updated(playlist_, active_playlist_index_);
  }

  const char* cmd[] = {"loadfile", url.c_str(), "replace", nullptr};
  mpv_command(mpv_, cmd);
  set_playing(true);
}

void MpvEngine::load_stream(std::string_view stream_url, std::string_view display_title,
                            std::string_view playlist_source_uri, std::string_view playlist_meta,
                            const std::vector<std::string>& http_headers, std::string_view user_agent,
                            bool ignore_tls_errors, const std::vector<std::string>& subtitle_urls) {
  if (!mpv_ || stream_url.empty()) return;

  commit_current_position();
  loaded_playlist_index_ = -1;
  resuming_seek_pending_ = false;
  pending_stream_subtitles_ = subtitle_urls;
  apply_network_options(http_headers, user_agent, ignore_tls_errors);

  const std::string stream_str(stream_url);
  const std::string title_str = display_title.empty() ? stream_str : std::string(display_title);
  const std::string source_str = playlist_source_uri.empty() ? stream_str : std::string(playlist_source_uri);
  const std::string meta_str = playlist_meta.empty() ? "STREAM" : std::string(playlist_meta);

  const int idx = upsert_playlist_item(PlaylistItem{
      .id = {},
      .path = source_str,
      .title = title_str,
      .meta = meta_str,
      .duration = 0.0,
      .last_pos = 0.0,
  });
  active_playlist_index_ = idx;
  pending_resume_pos_ = remember_position_ ? playlist_[idx].last_pos : 0.0;
  save_state();

  if (callbacks_.on_playlist_updated) {
    callbacks_.on_playlist_updated(playlist_, active_playlist_index_);
  }

  const char* cmd[] = {"loadfile", stream_str.c_str(), "replace", nullptr};
  mpv_command(mpv_, cmd);
  set_playing(true);
}

void MpvEngine::queue_playlist_items(const std::vector<PlaylistItem>& items) {
  if (items.empty()) return;
  for (const auto& it : items) {
    upsert_playlist_item(it);
  }
  save_state();
  if (callbacks_.on_playlist_updated) {
    callbacks_.on_playlist_updated(playlist_, active_playlist_index_);
  }
}

void MpvEngine::stop_playback() {
  if (!mpv_) return;
  commit_current_position();
  save_state();
  loaded_playlist_index_ = -1;
  active_playlist_index_ = -1;
  resuming_seek_pending_ = false;
  const char* cmd[] = {"stop", nullptr};
  mpv_command(mpv_, cmd);
  playback_.playing = false;
  playback_.current_time = 0.0;
  playback_.duration = 0.0;
  playback_.buffered = 0.0;
  current_title_.clear();
  chapters_.clear();
  if (callbacks_.on_playlist_updated) {
    callbacks_.on_playlist_updated(playlist_, active_playlist_index_);
  }
  emit_playback_state(true);
}

bool MpvEngine::is_subtitle_file(const std::filesystem::path& p) {
  return is_subtitle_ext(p);
}

void MpvEngine::play_playlist_index(int index) {
  if (!mpv_ || index < 0 || index >= static_cast<int>(playlist_.size())) return;
  commit_current_position();
  loaded_playlist_index_ = -1;
  resuming_seek_pending_ = false;
  active_playlist_index_ = index;

  const auto& item = playlist_[index];
  if (is_mount_uri_str(item.path)) {
    if (callbacks_.on_mount_requested) {
      callbacks_.on_mount_requested(item.path);
    }
    if (callbacks_.on_playlist_updated) {
      callbacks_.on_playlist_updated(playlist_, active_playlist_index_);
    }
    return;
  }
  if (item.path.find("://") == std::string::npos && !item.path.starts_with("\\\\") &&
      !std::filesystem::exists(to_wide(item.path))) {
    if (callbacks_.on_osd) {
      callbacks_.on_osd(std::format("File missing · {}", item.title));
    }
    return;
  }

  pending_stream_subtitles_.clear();
  apply_network_options({}, {}, false);
  pending_resume_pos_ = remember_position_ ? item.last_pos : 0.0;
  save_state();

  const char* cmd[] = {"loadfile", item.path.c_str(), "replace", nullptr};
  mpv_command(mpv_, cmd);
  set_playing(true);
  if (callbacks_.on_playlist_updated) {
    callbacks_.on_playlist_updated(playlist_, active_playlist_index_);
  }
}

void MpvEngine::remove_playlist_item(int index) {
  if (index < 0 || index >= static_cast<int>(playlist_.size())) return;
  playlist_.erase(playlist_.begin() + index);
  if (active_playlist_index_ == index) {
    active_playlist_index_ = -1;
  } else if (active_playlist_index_ > index) {
    --active_playlist_index_;
  }
  if (loaded_playlist_index_ == index) {
    loaded_playlist_index_ = -1;
  } else if (loaded_playlist_index_ > index) {
    --loaded_playlist_index_;
  }
  save_state();
  if (callbacks_.on_playlist_updated) {
    callbacks_.on_playlist_updated(playlist_, active_playlist_index_);
  }
}

void MpvEngine::clear_playlist() {
  playlist_.clear();
  active_playlist_index_ = -1;
  loaded_playlist_index_ = -1;
  save_state();
  if (callbacks_.on_playlist_updated) {
    callbacks_.on_playlist_updated(playlist_, active_playlist_index_);
  }
}

void MpvEngine::set_remember_position(bool enabled) {
  remember_position_ = enabled;
  save_state();
  if (callbacks_.on_settings_updated) {
    callbacks_.on_settings_updated(remember_position_);
  }
}

void MpvEngine::emit_persisted_state() {
  if (callbacks_.on_playlist_updated) {
    callbacks_.on_playlist_updated(playlist_, active_playlist_index_);
  }
  if (callbacks_.on_settings_updated) {
    callbacks_.on_settings_updated(remember_position_);
  }
  if (!current_title_.empty()) {
    if (callbacks_.on_file_ready) {
      callbacks_.on_file_ready(current_title_, telemetry_.hdr_label, playback_.duration, chapters_);
    }
    if (callbacks_.on_tracks_updated) {
      callbacks_.on_tracks_updated(subtitle_tracks_, audio_tracks_, active_sub_id_, active_audio_id_);
    }
    emit_playback_state(true);
    emit_telemetry();
  }
}

int MpvEngine::upsert_playlist_item(PlaylistItem item) {
  for (size_t i = 0; i < playlist_.size(); ++i) {
    if (paths_equal(playlist_[i].path, item.path)) {
      playlist_[i].title = item.title;
      playlist_[i].meta = item.meta;
      return static_cast<int>(i);
    }
  }
  constexpr size_t kMaxPlaylistItems = 200;
  if (playlist_.size() >= kMaxPlaylistItems) {
    playlist_.erase(playlist_.begin());
    if (active_playlist_index_ > 0) --active_playlist_index_;
    if (loaded_playlist_index_ > 0) --loaded_playlist_index_;
  }
  item.id = std::to_string(GetTickCount64()) + "_" + std::to_string(playlist_.size());
  playlist_.push_back(std::move(item));
  return static_cast<int>(playlist_.size()) - 1;
}

void MpvEngine::commit_current_position() {
  if (!mpv_ || resuming_seek_pending_) return;
  if (loaded_playlist_index_ < 0 || loaded_playlist_index_ >= static_cast<int>(playlist_.size())) return;
  double pos = 0.0;
  if (mpv_get_property(mpv_, "time-pos", MPV_FORMAT_DOUBLE, &pos) < 0) return;
  playback_.current_time = pos;
  playlist_[loaded_playlist_index_].last_pos = pos;
  if (playback_.duration > 0.0) {
    playlist_[loaded_playlist_index_].duration = playback_.duration;
  }
}

void MpvEngine::load_state() {
  const auto path = state_file_path();
  std::ifstream in(path);
  if (!in) return;
  try {
    nlohmann::json j;
    in >> j;
    remember_position_ = j.value("rememberPosition", true);
    active_playlist_index_ = j.value("activeIndex", -1);
    playlist_.clear();
    if (j.contains("playlist") && j["playlist"].is_array()) {
      for (const auto& entry : j["playlist"]) {
        PlaylistItem item{
            .id = entry.value("id", std::to_string(playlist_.size())),
            .path = entry.value("path", ""),
            .title = entry.value("title", ""),
            .meta = entry.value("meta", "MEDIA"),
            .duration = entry.value("duration", 0.0),
            .last_pos = entry.value("lastPos", 0.0),
        };
        if (!item.path.empty()) {
          playlist_.push_back(std::move(item));
        }
      }
    }
    if (active_playlist_index_ < 0 || active_playlist_index_ >= static_cast<int>(playlist_.size())) {
      active_playlist_index_ = -1;
    }
  } catch (...) {
  }
}

void MpvEngine::save_state() {
  last_state_save_ms_ = GetTickCount64();
  nlohmann::json arr = nlohmann::json::array();
  for (const auto& it : playlist_) {
    arr.push_back({
        {"id", it.id},
        {"path", it.path},
        {"title", it.title},
        {"meta", it.meta},
        {"duration", it.duration},
        {"lastPos", it.last_pos},
    });
  }
  nlohmann::json root{
      {"rememberPosition", remember_position_},
      {"activeIndex", active_playlist_index_},
      {"playlist", std::move(arr)},
  };
  const auto path = state_file_path();
  std::ofstream out(path, std::ios::trunc);
  if (out) {
    out << root.dump(2);
  }
}

void MpvEngine::set_playing(bool playing) {
  if (!mpv_) return;
  int paused = playing ? 0 : 1;
  mpv_set_property(mpv_, "pause", MPV_FORMAT_FLAG, &paused);
  if (!playing) {
    commit_current_position();
    save_state();
  }
}

void MpvEngine::toggle_play() {
  set_playing(!playback_.playing);
}

void MpvEngine::seek_absolute(double seconds) {
  if (!mpv_) return;
  const double clamped = std::max(0.0, seconds);
  const std::string sec_str = std::format("{:.3f}", clamped);
  const char* cmd[] = {"seek", sec_str.c_str(), "absolute", nullptr};
  mpv_command(mpv_, cmd);
  if (loaded_playlist_index_ >= 0 && loaded_playlist_index_ < static_cast<int>(playlist_.size())) {
    playlist_[loaded_playlist_index_].last_pos = clamped;
    save_state();
  }
}

void MpvEngine::seek_relative(double seconds) {
  if (!mpv_ || seconds == 0.0) return;
  const std::string delta_str = std::format("{:.3f}", seconds);
  const char* cmd[] = {"seek", delta_str.c_str(), "relative", nullptr};
  mpv_command(mpv_, cmd);
  commit_current_position();
  save_state();
}

void MpvEngine::seek_frames(int frames) {
  if (!mpv_ || frames == 0) return;
  if (std::abs(frames) == 1 && !playback_.playing) {
    step_frame(frames > 0);
    return;
  }
  double fps = 0.0;
  if (mpv_get_property(mpv_, "container-fps", MPV_FORMAT_DOUBLE, &fps) < 0 || fps <= 0.0) {
    if (mpv_get_property(mpv_, "estimated-vf-fps", MPV_FORMAT_DOUBLE, &fps) < 0 || fps <= 0.0) {
      fps = telemetry_.fps > 0.0 ? telemetry_.fps : 24.0;
    }
  }
  const double delta_sec = static_cast<double>(frames) / fps;
  const std::string delta_str = std::format("{:.6f}", delta_sec);
  const char* cmd[] = {"seek", delta_str.c_str(), "relative+exact", nullptr};
  mpv_command(mpv_, cmd);
  commit_current_position();
  save_state();
}

void MpvEngine::set_volume(double volume, bool muted) {
  if (!mpv_) return;
  playback_.volume = std::clamp(volume, 0.0, 200.0);
  playback_.muted = muted;
  double mpv_v = ui_vol_to_mpv(playback_.volume);
  int m = muted ? 1 : 0;
  mpv_set_property(mpv_, "volume", MPV_FORMAT_DOUBLE, &mpv_v);
  mpv_set_property(mpv_, "mute", MPV_FORMAT_FLAG, &m);
}

void MpvEngine::set_audio_boost(bool enabled) {
  active_boost_ = enabled;
  if (!mpv_) return;
  if (enabled) {
    mpv_set_property_string(mpv_, "af", "lavfi=[dynaudnorm=f=120:g=7:p=0.95:m=8:b=1,volume=3dB,alimiter=limit=0.97]");
  } else {
    mpv_set_property_string(mpv_, "af", "");
  }
}

void MpvEngine::set_speed(double speed) {
  if (!mpv_) return;
  double s = std::clamp(speed, 0.25, 4.0);
  mpv_set_property(mpv_, "speed", MPV_FORMAT_DOUBLE, &s);
}

void MpvEngine::set_ab_loop(std::string_view mode, double a, double b) {
  if (!mpv_) return;
  if (mode == "none") {
    mpv_set_property_string(mpv_, "ab-loop-a", "no");
    mpv_set_property_string(mpv_, "ab-loop-b", "no");
  } else if (mode == "a") {
    mpv_set_property(mpv_, "ab-loop-a", MPV_FORMAT_DOUBLE, &a);
    mpv_set_property_string(mpv_, "ab-loop-b", "no");
  } else if (mode == "ab") {
    double lo = std::min(a, b);
    double hi = std::max(a, b);
    mpv_set_property(mpv_, "ab-loop-a", MPV_FORMAT_DOUBLE, &lo);
    mpv_set_property(mpv_, "ab-loop-b", MPV_FORMAT_DOUBLE, &hi);
  }
}

void MpvEngine::select_subtitle(std::string_view id) {
  if (!mpv_) return;
  if (id == "off") {
    mpv_set_property_string(mpv_, "sid", "no");
  } else {
    const std::string s(id);
    mpv_set_property_string(mpv_, "sid", s.c_str());
    int vis = 1;
    mpv_set_property(mpv_, "sub-visibility", MPV_FORMAT_FLAG, &vis);
  }
}

void MpvEngine::add_external_subtitle(const std::wstring& path) {
  if (!mpv_ || path.empty()) return;
  const std::string utf8 = to_utf8(path);
  const char* cmd[] = {"sub-add", utf8.c_str(), "select", nullptr};
  if (mpv_command(mpv_, cmd) >= 0 && callbacks_.on_osd) {
    callbacks_.on_osd(std::format("Subtitle · {}", to_utf8(std::filesystem::path(path).filename().wstring())));
  }
}

void MpvEngine::toggle_subtitles(bool visible) {
  if (!mpv_) return;
  int vis = visible ? 1 : 0;
  mpv_set_property(mpv_, "sub-visibility", MPV_FORMAT_FLAG, &vis);
}

void MpvEngine::set_sub_delay(double seconds) {
  if (!mpv_) return;
  double d = std::clamp(seconds, -30.0, 30.0);
  mpv_set_property(mpv_, "sub-delay", MPV_FORMAT_DOUBLE, &d);
}

void MpvEngine::set_sub_scale(double scale) {
  if (!mpv_) return;
  double s = std::clamp(scale, 0.4, 3.0);
  mpv_set_property(mpv_, "sub-scale", MPV_FORMAT_DOUBLE, &s);
}

void MpvEngine::select_audio(std::string_view id) {
  if (!mpv_) return;
  const std::string s(id);
  mpv_set_property_string(mpv_, "aid", s.c_str());
}

void MpvEngine::set_audio_delay(double seconds) {
  if (!mpv_) return;
  double d = std::clamp(seconds, -10.0, 10.0);
  mpv_set_property(mpv_, "audio-delay", MPV_FORMAT_DOUBLE, &d);
}

void MpvEngine::set_tone_map(std::string_view mode) {
  if (!mpv_) return;
  tone_map_mode_ = std::string(mode);
  if (mode == "passthrough") {
    mpv_set_property_string(mpv_, "target-colorspace-hint", "yes");
    mpv_set_property_string(mpv_, "tone-mapping", "clip");
  } else {
    const std::string m(mode);
    mpv_set_property_string(mpv_, "tone-mapping", m.c_str());
    mpv_set_property_string(mpv_, "target-colorspace-hint", "yes");
  }
  emit_telemetry();
}

void MpvEngine::set_icc_auto(bool enabled) {
  if (!mpv_) return;
  mpv_set_property_string(mpv_, "icc-profile-auto", enabled ? "yes" : "no");
}

void MpvEngine::set_video_preset(std::string_view preset) {
  if (!mpv_) return;
  if (preset == "standard") {
    mpv_set_property_string(mpv_, "scale", "spline36");
    mpv_set_property_string(mpv_, "cscale", "spline36");
    mpv_set_property_string(mpv_, "deband", "no");
    double sharp = 0.0;
    mpv_set_property(mpv_, "sharpen", MPV_FORMAT_DOUBLE, &sharp);
  } else if (preset == "cinema") {
    mpv_set_property_string(mpv_, "scale", "ewa_lanczossharp");
    mpv_set_property_string(mpv_, "cscale", "ewa_lanczos");
    mpv_set_property_string(mpv_, "deband", "no");
    double sharp = 0.25;
    mpv_set_property(mpv_, "sharpen", MPV_FORMAT_DOUBLE, &sharp);
  } else if (preset == "anime") {
    mpv_set_property_string(mpv_, "scale", "ewa_lanczossharp");
    mpv_set_property_string(mpv_, "cscale", "ewa_lanczos");
    mpv_set_property_string(mpv_, "deband", "yes");
    double sharp = 0.15;
    mpv_set_property(mpv_, "sharpen", MPV_FORMAT_DOUBLE, &sharp);
  }
}

void MpvEngine::set_hwdec(std::string_view mode) {
  if (!mpv_) return;
  const std::string m(mode);
  mpv_set_property_string(mpv_, "hwdec", m.c_str());
}

void MpvEngine::set_deinterlace(std::string_view mode) {
  if (!mpv_) return;
  const std::string m(mode);
  mpv_set_property_string(mpv_, "deinterlace", m.c_str());
}

void MpvEngine::set_aspect_mode(std::string_view mode) {
  if (!mpv_) return;
  if (mode == "fill") {
    mpv_set_property_string(mpv_, "video-aspect-override", "-1");
    double pan = 1.0;
    mpv_set_property(mpv_, "panscan", MPV_FORMAT_DOUBLE, &pan);
  } else {
    double pan = 0.0;
    mpv_set_property(mpv_, "panscan", MPV_FORMAT_DOUBLE, &pan);
    const std::string ratio = (mode == "auto") ? "-1" : std::string(mode);
    mpv_set_property_string(mpv_, "video-aspect-override", ratio.c_str());
  }
}

void MpvEngine::set_rotation(int degrees) {
  if (!mpv_) return;
  const int normalized = ((degrees % 360) + 360) % 360;
  int64_t rot = normalized;
  mpv_set_property(mpv_, "video-rotate", MPV_FORMAT_INT64, &rot);
}

void MpvEngine::set_color_eq(int brightness, int contrast, int saturation, int gamma) {
  if (!mpv_) return;
  int64_t b = std::clamp(brightness, -50, 50);
  int64_t c = std::clamp(contrast, -50, 50);
  int64_t s = std::clamp(saturation, -50, 50);
  int64_t g = std::clamp(gamma, -50, 50);
  mpv_set_property(mpv_, "brightness", MPV_FORMAT_INT64, &b);
  mpv_set_property(mpv_, "contrast", MPV_FORMAT_INT64, &c);
  mpv_set_property(mpv_, "saturation", MPV_FORMAT_INT64, &s);
  mpv_set_property(mpv_, "gamma", MPV_FORMAT_INT64, &g);
}

void MpvEngine::step_frame(bool forward) {
  if (!mpv_) return;
  const char* cmd[] = {forward ? "frame-step" : "frame-back-step", nullptr};
  mpv_command(mpv_, cmd);
}

void MpvEngine::jump_chapter(int delta) {
  if (!mpv_ || delta == 0) return;
  const std::string d = std::to_string(delta);
  const char* cmd[] = {"add", "chapter", d.c_str(), nullptr};
  mpv_command(mpv_, cmd);
}

void MpvEngine::take_screenshot() {
  if (!mpv_) return;
  const char* cmd[] = {"screenshot", "subtitles", nullptr};
  if (mpv_command(mpv_, cmd) >= 0 && callbacks_.on_osd) {
    callbacks_.on_osd("Screenshot saved → Pictures\\Pebble");
  }
}

}  // namespace pebble
