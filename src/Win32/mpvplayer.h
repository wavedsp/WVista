/************************************************************************
 *
 *  WVista - Video Playback
 *
 *  FILE:      mpvplayer.h
 *
 *  PURPOSE:   libmpv embedded into a child window. The player owns one mpv
 *             context and an event thread that keeps a VideoState snapshot
 *             current; the UI reads the snapshot on its poll timer and gets
 *             errors and mpv-side key/mouse input through callbacks.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#pragma once

#include "metadata.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

struct mpv_handle;
struct mpv_node;

namespace wvista {

struct VideoState {
  std::wstring path;       // empty when nothing is open
  bool loaded = false;
  bool paused = false;
  bool ended = false;
  double position = 0;     // seconds
  double duration = 0;     // seconds
  std::wstring description;
  std::wstring color;
  std::wstring decoder;
  std::wstring audio;
};

struct SubtitleTrack {
  int64_t id = 0;
  std::wstring title;
  std::wstring language;
  bool external = false;
  bool selected = false;
};

class MpvPlayer {
public:
  // window is the child HWND mpv renders into; headless uses null outputs
  // (tests). Throws AppError when libmpv is missing or refuses an option.
  MpvPlayer(HWND window, bool hardwareDecoding = true, bool headless = false);
  ~MpvPlayer();
  MpvPlayer(const MpvPlayer&) = delete;
  MpvPlayer& operator=(const MpvPlayer&) = delete;

  // Both run on the event thread.
  std::function<void(const std::wstring&)> onError;
  std::function<void(const std::wstring&)> onInput;

  VideoState State();
  std::wstring Diagnostics();
  std::optional<std::wstring> Property(const char* name);
  std::vector<MediaDetail> ReadMetadata();
  std::vector<SubtitleTrack> ReadSubtitleTracks();
  void Command(const std::vector<std::string>& arguments);
  void Open(const std::wstring& path, bool paused = false, double position = 0);
  void Stop();
  void Pause();
  void Seek(double seconds, bool absolute = false);
  void SetVolume(double volume);
  void SetMuted(bool muted);
  void FrameStep(bool backwards = false);

  // Loads libmpv-2.dll from the executable folder once; false if absent.
  static bool LoadRuntime(std::wstring& error);
  // Tests point this at native\ before the first player is created.
  static void SetRuntimeDirectory(const std::wstring& directory);
  // The libavformat demuxer names of the bundled FFmpeg ("demuxer-lavf-list",
  // "mov,mp4,..." split at commas). Uses a private load of libmpv-2.dll that is
  // released again, so a probe leaves no video engine in the process; nullopt
  // when libmpv is missing or fails.
  static std::optional<std::vector<std::string>> DemuxerNames();

private:
  void Option(const char* name, const std::string& value);
  void ReadEvents();
  std::optional<std::string> ReadProperty(const char* name);
  std::wstring ReadText(const char* name);
  mpv_handle* handle = nullptr;
  std::mutex stateLock;
  std::deque<std::wstring> logs;
  VideoState state;
  uint64_t generation = 0;
  int64_t currentEntry = -1;
  std::atomic<bool> stopping{ false };
  std::thread eventLoop;
};

// Exposed for tests: mpv node trees flattened to "a / b / c" rows.
void AppendMpvMetadata(std::vector<MediaDetail>& details, const std::wstring& name, const mpv_node& node, int depth = 0);

} // namespace wvista
