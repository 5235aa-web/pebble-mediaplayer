#pragma once

#include "win_common.hpp"

#include <mpv/client.h>

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace pebble {

struct PlaylistItem {
  std::string id;
  std::string path;
  std::string title;
  std::string meta;
  double duration = 0.0;
  double last_pos = 0.0;
};

struct ChapterItem {
  double time = 0.0;
  std::string label;
};

struct TrackOption {
  std::string id;
  std::string label;
  std::string meta;
  bool selected = false;
};

struct TelemetrySnapshot {
  std::string decoder = "D3D11VA Zero-Copy";
  std::string stream = "—";
  std::string color_space = "—";
  std::string tone_map = "libplacebo · spline";
  std::string audio = "—";
  std::string hdr_label = "SDR";
  double fps = 0.0;
  int64_t dropped_frames = 0;
};

struct PlaybackSnapshot {
  bool playing = false;
  double current_time = 0.0;
  double duration = 0.0;
  double volume = 100.0;
  bool muted = false;
  double speed = 1.0;
  double buffered = 0.0;
};

class MpvEngine {
 public:
  using MessageSender = std::function<void(std::string_view type, std::string_view json_payload)>;

  struct Callbacks {
    std::function<void()> on_media_loaded;
    std::function<void(const PlaybackSnapshot&)> on_playback_state;
    std::function<void(const std::vector<TrackOption>& subs, const std::vector<TrackOption>& audio,
                       std::string_view active_sub, std::string_view active_audio)> on_tracks_updated;
    std::function<void(const TelemetrySnapshot&)> on_telemetry_updated;
    std::function<void(const std::vector<PlaylistItem>&, int active_index)> on_playlist_updated;
    std::function<void(bool remember_position)> on_settings_updated;
    std::function<void(std::string_view title, std::string_view hdr_label, double duration,
                       const std::vector<ChapterItem>&)> on_file_ready;
    std::function<void(std::string_view text)> on_osd;
    std::function<void(std::string_view mount_uri)> on_mount_requested;
  };

  MpvEngine() = default;
  ~MpvEngine();

  MpvEngine(const MpvEngine&) = delete;
  MpvEngine& operator=(const MpvEngine&) = delete;

  [[nodiscard]] Result<> initialize(HWND video_hwnd, HWND notify_hwnd, Callbacks callbacks);
  void shutdown();

  // Must be called on the UI thread when WM_APP_MPV_WAKEUP arrives.
  void process_events();

  void load_files(const std::vector<std::wstring>& paths, bool replace = true);
  void load_url(std::string_view url);
  void load_stream(std::string_view stream_url, std::string_view display_title,
                   std::string_view playlist_source_uri = {}, std::string_view playlist_meta = "STREAM",
                   const std::vector<std::string>& http_headers = {}, std::string_view user_agent = {},
                   bool ignore_tls_errors = false, const std::vector<std::string>& subtitle_urls = {});
  void queue_playlist_items(const std::vector<PlaylistItem>& items);
  void stop_playback();
  [[nodiscard]] static bool is_subtitle_file(const std::filesystem::path& p);
  void play_playlist_index(int index);
  void remove_playlist_item(int index);
  void clear_playlist();
  void set_remember_position(bool enabled);
  void emit_persisted_state();
  void commit_current_position();
  void save_state();

  void set_playing(bool playing);
  void toggle_play();
  void seek_absolute(double seconds);
  void seek_relative(double seconds);
  void seek_frames(int frames);
  void set_volume(double volume, bool muted);
  void set_audio_boost(bool enabled);
  void set_speed(double speed);
  void set_ab_loop(std::string_view mode, double a, double b);
  void select_subtitle(std::string_view id);
  void add_external_subtitle(const std::wstring& path);
  void toggle_subtitles(bool visible);
  void set_sub_delay(double seconds);
  void set_sub_scale(double scale);
  void select_audio(std::string_view id);
  void set_audio_delay(double seconds);
  void set_tone_map(std::string_view mode);
  void set_icc_auto(bool enabled);

  // Advanced Video & Playback Controls
  void set_video_preset(std::string_view preset);
  void set_hwdec(std::string_view mode);
  void set_deinterlace(std::string_view mode);
  void set_aspect_mode(std::string_view mode);
  void set_rotation(int degrees);
  void set_color_eq(int brightness, int contrast, int saturation, int gamma);
  void step_frame(bool forward);
  void jump_chapter(int delta);
  void take_screenshot();

 private:
  static void on_wakeup_thunk(void* ctx) noexcept;

  void handle_event(mpv_event* ev);
  void handle_property_change(mpv_event_property* prop);
  void refresh_media_metadata();
  void parse_track_list(const mpv_node* node);
  void parse_chapter_list(const mpv_node* node);
  void parse_video_params(const mpv_node* node);
  void emit_playback_state(bool force = false);
  void emit_telemetry();
  void set_option_or_throw(const char* name, const char* value);
  void apply_network_options(const std::vector<std::string>& http_headers, std::string_view user_agent,
                             bool ignore_tls_errors);
  int upsert_playlist_item(PlaylistItem item);
  void load_state();

  mpv_handle* mpv_ = nullptr;
  HWND notify_hwnd_ = nullptr;
  Callbacks callbacks_{};
  std::vector<std::string> pending_stream_subtitles_{};

  PlaybackSnapshot playback_{};
  TelemetrySnapshot telemetry_{};
  std::vector<PlaylistItem> playlist_{};
  int active_playlist_index_ = -1;
  int loaded_playlist_index_ = -1;
  bool remember_position_ = true;
  double pending_resume_pos_ = 0.0;
  bool resuming_seek_pending_ = false;
  ULONGLONG last_state_save_ms_ = 0;
  std::vector<ChapterItem> chapters_{};
  std::vector<TrackOption> subtitle_tracks_{};
  std::vector<TrackOption> audio_tracks_{};
  bool active_boost_ = false;
  std::string active_sub_id_ = "off";
  std::string active_audio_id_ = "auto";
  std::string current_title_;
  std::string tone_map_mode_ = "spline";
  std::string video_codec_;
  std::string hwdec_current_;
  std::string audio_codec_;
  int video_w_ = 0;
  int video_h_ = 0;
  std::string primaries_;
  std::string gamma_;
  std::string colormatrix_;
  std::string pixel_format_;
  int max_luma_nits_ = 0;
  double demuxer_cache_sec_ = 0.0;
  ULONGLONG last_playback_emit_ms_ = 0;
};

}  // namespace pebble
