/************************************************************************
 *
 *  WVista - Video Playback
 *
 *  FILE:      mpvplayer.cpp
 *
 *  PURPOSE:   libmpv bindings. The DLL is loaded with LoadLibrary and
 *             GetProcAddress because the distributed import library is a
 *             MinGW .dll.a that MSVC cannot link, and because opening the
 *             first image must not map libmpv and its FFmpeg dependencies.
 *             The options, observed properties and in-video key bindings
 *             are the 1.x set unchanged.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#include "mpvplayer.h"
#include "models.h"
#include "util.h"

#include <mpv/client.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace wvista {

namespace {

struct MpvApi {
  decltype(&mpv_create) create;
  decltype(&mpv_initialize) initialize;
  decltype(&mpv_terminate_destroy) terminateDestroy;
  decltype(&mpv_wakeup) wakeup;
  decltype(&mpv_free) free;
  decltype(&mpv_error_string) errorString;
  decltype(&mpv_wait_event) waitEvent;
  decltype(&mpv_set_option_string) setOptionString;
  decltype(&mpv_command_async) commandAsync;
  decltype(&mpv_get_property_string) getPropertyString;
  decltype(&mpv_get_property) getProperty;
  decltype(&mpv_free_node_contents) freeNodeContents;
  decltype(&mpv_observe_property) observeProperty;
  decltype(&mpv_request_log_messages) requestLogMessages;
};

MpvApi api{};
std::once_flag loadOnce;
std::wstring loadError;
std::wstring runtimeDirectory;
bool apiLoaded = false;

template <typename T>
void Resolve(HMODULE module, T& target, const char* name, bool& complete)
{
  target = reinterpret_cast<T>(GetProcAddress(module, name));
  if (!target) complete = false;
}

void LoadApi()
{
  const std::wstring path = CombinePath(runtimeDirectory.empty() ? ExecutableDirectory() : runtimeDirectory, L"libmpv-2.dll");
  // The search flags let libmpv find vulkan-1.dll beside it and nothing from the current directory
  HMODULE module = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!module) {
    loadError = L"libmpv-2.dll could not be loaded: " + SystemMessage(GetLastError());
    return;
  }
  bool complete = true;
  Resolve(module, api.create, "mpv_create", complete);
  Resolve(module, api.initialize, "mpv_initialize", complete);
  Resolve(module, api.terminateDestroy, "mpv_terminate_destroy", complete);
  Resolve(module, api.wakeup, "mpv_wakeup", complete);
  Resolve(module, api.free, "mpv_free", complete);
  Resolve(module, api.errorString, "mpv_error_string", complete);
  Resolve(module, api.waitEvent, "mpv_wait_event", complete);
  Resolve(module, api.setOptionString, "mpv_set_option_string", complete);
  Resolve(module, api.commandAsync, "mpv_command_async", complete);
  Resolve(module, api.getPropertyString, "mpv_get_property_string", complete);
  Resolve(module, api.getProperty, "mpv_get_property", complete);
  Resolve(module, api.freeNodeContents, "mpv_free_node_contents", complete);
  Resolve(module, api.observeProperty, "mpv_observe_property", complete);
  Resolve(module, api.requestLogMessages, "mpv_request_log_messages", complete);
  if (!complete) {
    loadError = L"libmpv-2.dll is missing required functions.";
    return;
  }
  apiLoaded = true;
}

std::wstring ErrorText(int error)
{
  const char* text = api.errorString(error);
  return text ? Widen(text) : L"Error " + std::to_wstring(error);
}

void Check(int result, const std::wstring& operation)
{
  if (result < 0) throw AppError(L"libmpv could not " + operation + L": " + ErrorText(result));
}

std::string Number(double value)
{
  return Narrow(FormatDouble(value));
}

} // namespace

bool MpvPlayer::LoadRuntime(std::wstring& error)
{
  std::call_once(loadOnce, LoadApi);
  error = loadError;
  return apiLoaded;
}

void MpvPlayer::SetRuntimeDirectory(const std::wstring& directory)
{
  runtimeDirectory = directory;
}

std::optional<std::vector<std::string>> MpvPlayer::DemuxerNames()
{
  const std::wstring path = CombinePath(runtimeDirectory.empty() ? ExecutableDirectory() : runtimeDirectory, L"libmpv-2.dll");
  HMODULE module = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!module) return std::nullopt;
  struct Unload {
    HMODULE module;
    ~Unload() { FreeLibrary(module); }
  } unload{ module };
  const auto create = reinterpret_cast<decltype(&mpv_create)>(GetProcAddress(module, "mpv_create"));
  const auto initialize = reinterpret_cast<decltype(&mpv_initialize)>(GetProcAddress(module, "mpv_initialize"));
  const auto setOption = reinterpret_cast<decltype(&mpv_set_option_string)>(GetProcAddress(module, "mpv_set_option_string"));
  const auto getProperty = reinterpret_cast<decltype(&mpv_get_property)>(GetProcAddress(module, "mpv_get_property"));
  const auto freeNode = reinterpret_cast<decltype(&mpv_free_node_contents)>(GetProcAddress(module, "mpv_free_node_contents"));
  const auto destroy = reinterpret_cast<decltype(&mpv_terminate_destroy)>(GetProcAddress(module, "mpv_terminate_destroy"));
  if (!create || !initialize || !setOption || !getProperty || !freeNode || !destroy) return std::nullopt;
  mpv_handle* probe = create();
  if (!probe) return std::nullopt;
  std::optional<std::vector<std::string>> names;
  for (const char* option : { "config", "load-scripts", "ytdl", "terminal", "osc", "input-default-bindings" }) setOption(probe, option, "no");
  setOption(probe, "vo", "null");
  setOption(probe, "ao", "null");
  setOption(probe, "idle", "yes");
  mpv_node node{};
  if (initialize(probe) >= 0 && getProperty(probe, "demuxer-lavf-list", MPV_FORMAT_NODE, &node) >= 0) {
    if (node.format == MPV_FORMAT_NODE_ARRAY) {
      names.emplace();
      for (int i = 0; i < node.u.list->num; ++i) {
        const mpv_node& item = node.u.list->values[i];
        if (item.format != MPV_FORMAT_STRING || !item.u.string) continue;
        const std::string entry = item.u.string;
        for (size_t start = 0; start <= entry.size();) {
          const size_t comma = std::min(entry.find(',', start), entry.size());
          if (comma > start) names->push_back(entry.substr(start, comma - start));
          start = comma + 1;
        }
      }
    }
    freeNode(&node);
  }
  destroy(probe);
  return names;
}

/*****************************************************************************
 * MpvPlayer::MpvPlayer
 *
 * mpv runs with no config, scripts, OSC or default bindings: WVista owns
 * every input, so mpv only forwards the keys it sees while the video window
 * has focus as "script-message wvista <action>". Mouse buttons never reach
 * mpv's embedded window; ViewPanel's video window handles them.
 *
 *****************************************************************************/
MpvPlayer::MpvPlayer(HWND window, bool hardwareDecoding, bool headless)
{
  std::wstring error;
  const bool available = LoadRuntime(error);
  if (!available) throw AppError(error, AppError::Kind::NotSupported);
  handle = api.create();
  if (!handle) throw AppError(L"libmpv could not create a playback context.");
  try {
    Option("config", "no");
    Option("load-scripts", "no");
    Option("ytdl", "no");
    Option("terminal", "no");
    Option("osc", "no");
    Option("input-default-bindings", "no");
    Option("input-vo-keyboard", "yes");
    Option("input-cursor", "yes");
    Option("window-dragging", "no");
    Option("idle", "yes");
    Option("keep-open", "yes");
    Option("keep-open-pause", "yes");
    Option("sub-auto", "exact");
    Option("audio-file-auto", "no");
    Option("access-references", "no");
    Option("demuxer-lavf-o", "protocol_whitelist=file");
    Option("demuxer-max-bytes", "33554432");
    Option("demuxer-max-back-bytes", "8388608");
    Option("volume-max", Number(MaxVolume));
    Option("hwdec", headless || !hardwareDecoding ? "no" : "auto-safe");
    if (headless) {
      Option("vo", "null");
      Option("ao", "null");
    } else {
      Option("wid", std::to_string(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(window))));
      Option("vo", "gpu-next");
      Option("gpu-api", "d3d11");
      Option("gpu-context", "d3d11");
      Option("d3d11-output-csp", "srgb");
      Option("target-trc", "srgb");
      Option("target-prim", "bt.709");
      Option("target-peak", "100");
      Option("target-colorspace-hint", "yes");
      Option("tone-mapping", "bt.2390");
      Option("gamut-mapping-mode", "perceptual");
    }
    Check(api.initialize(handle), L"initialize playback");
    Check(api.requestLogMessages(handle, "warn"), L"enable diagnostic messages");
    const std::pair<const char*, mpv_format> observed[] = {
      { "time-pos", MPV_FORMAT_DOUBLE }, { "duration", MPV_FORMAT_DOUBLE }, { "pause", MPV_FORMAT_FLAG }, { "eof-reached", MPV_FORMAT_FLAG } };
    for (const auto& [name, format] : observed) Check(api.observeProperty(handle, 0, name, format), L"observe " + Widen(name));
    Command({ "define-section", "wvista",
      "ESC script-message wvista escape\nF11 script-message wvista fullscreen\n"
      "SPACE script-message wvista pause\nRIGHT script-message wvista right\n"
      "LEFT script-message wvista left\nCtrl+RIGHT script-message wvista next\n"
      "Ctrl+LEFT script-message wvista previous\n"
      ". script-message wvista frame-next\n, script-message wvista frame-previous\n",
      "force" });
    Command({ "enable-section", "wvista" });
    eventLoop = std::thread([this] { ReadEvents(); });
  } catch (...) {
    api.terminateDestroy(handle);
    handle = nullptr;
    throw;
  }
}

/*****************************************************************************
 * MpvPlayer::~MpvPlayer
 *
 * The event thread is joined before mpv_terminate_destroy so no callback
 * can run against a destroyed handle or a closed window.
 *
 *****************************************************************************/
MpvPlayer::~MpvPlayer()
{
  stopping = true;
  if (!handle) return;
  api.wakeup(handle);
  if (eventLoop.joinable()) eventLoop.join();
  api.terminateDestroy(handle);
}

void MpvPlayer::Option(const char* name, const std::string& value)
{
  Check(api.setOptionString(handle, name, value.c_str()), L"set " + Widen(name));
}

VideoState MpvPlayer::State()
{
  std::lock_guard lock(stateLock);
  return state;
}

std::wstring MpvPlayer::Diagnostics()
{
  std::lock_guard lock(stateLock);
  std::wstring text;
  for (const std::wstring& line : logs) {
    if (!text.empty()) text += L"\r\n";
    text += line;
  }
  return text;
}

std::optional<std::string> MpvPlayer::ReadProperty(const char* name)
{
  char* value = api.getPropertyString(handle, name);
  if (!value) return std::nullopt;
  std::string text = value;
  api.free(value);
  return text;
}

// Missing properties read as empty text, as $"{null}" did in 1.x.
std::wstring MpvPlayer::ReadText(const char* name)
{
  const auto value = ReadProperty(name);
  return value ? Widen(*value) : std::wstring();
}

std::optional<std::wstring> MpvPlayer::Property(const char* name)
{
  const auto value = ReadProperty(name);
  if (!value) return std::nullopt;
  return Widen(*value);
}

void AppendMpvMetadata(std::vector<MediaDetail>& details, const std::wstring& name, const mpv_node& node, int depth)
{
  if (depth > 16) throw AppError(L"Video metadata is nested too deeply.");
  if (node.format == MPV_FORMAT_NODE_ARRAY || node.format == MPV_FORMAT_NODE_MAP) {
    const mpv_node_list* list = node.u.list;
    for (int i = 0; i < list->num; ++i) {
      const bool keyed = node.format == MPV_FORMAT_NODE_MAP && list->keys && list->keys[i];
      const std::wstring key = keyed ? Widen(list->keys[i]) : std::to_wstring(i);
      AppendMpvMetadata(details, name + L" / " + key, list->values[i], depth + 1);
    }
    return;
  }
  if (node.format == MPV_FORMAT_NONE) return;
  std::wstring value;
  switch (node.format) {
  case MPV_FORMAT_STRING: value = node.u.string ? Widen(node.u.string) : L""; break;
  case MPV_FORMAT_FLAG: value = node.u.flag != 0 ? L"Yes" : L"No"; break;
  case MPV_FORMAT_INT64: value = std::to_wstring(node.u.int64); break;
  case MPV_FORMAT_DOUBLE: value = FormatDouble(node.u.double_); break;
  default: value = L"[Binary metadata, format " + std::to_wstring(static_cast<int>(node.format)) + L"]"; break;
  }
  details.push_back({ name, value });
}

std::vector<MediaDetail> MpvPlayer::ReadMetadata()
{
  std::vector<MediaDetail> details;
  for (const char* property : { "file-format", "duration", "metadata", "track-list", "chapter-list", "video-params", "audio-params",
         "video-bitrate", "audio-bitrate" }) {
    mpv_node node{};
    const int result = api.getProperty(handle, property, MPV_FORMAT_NODE, &node);
    if (result == MPV_ERROR_PROPERTY_NOT_FOUND || result == MPV_ERROR_PROPERTY_UNAVAILABLE) continue;
    Check(result, L"read " + Widen(property) + L" metadata");
    try {
      AppendMpvMetadata(details, Widen(property), node);
    } catch (...) {
      api.freeNodeContents(&node);
      throw;
    }
    api.freeNodeContents(&node);
  }
  return details;
}

std::vector<SubtitleTrack> MpvPlayer::ReadSubtitleTracks()
{
  std::vector<SubtitleTrack> tracks;
  const auto countText = ReadProperty("track-list/count");
  if (!countText) return tracks;
  int count = 0;
  try {
    count = std::stoi(*countText);
  } catch (const std::exception&) {
    return tracks;
  }
  for (int i = 0; i < count; ++i) {
    const std::string prefix = "track-list/" + std::to_string(i) + "/";
    const auto type = ReadProperty((prefix + "type").c_str());
    const auto idText = ReadProperty((prefix + "id").c_str());
    if (type != "sub" || !idText) continue;
    SubtitleTrack track;
    try {
      track.id = std::stoll(*idText);
    } catch (const std::exception&) {
      continue;
    }
    track.title = ReadText((prefix + "title").c_str());
    if (Trim(track.title).empty()) track.title = FileName(ReadText((prefix + "external-filename").c_str()));
    track.language = ReadText((prefix + "lang").c_str());
    track.external = ReadProperty((prefix + "external").c_str()) == "yes";
    track.selected = ReadProperty((prefix + "selected").c_str()) == "yes";
    tracks.push_back(std::move(track));
  }
  return tracks;
}

void MpvPlayer::Command(const std::vector<std::string>& arguments)
{
  std::vector<const char*> vector;
  for (const std::string& argument : arguments) vector.push_back(argument.c_str());
  vector.push_back(nullptr);
  const int result = api.commandAsync(handle, generation, vector.data());
  Check(result, L"execute " + Widen(arguments.front()));
}

/*****************************************************************************
 * MpvPlayer::Open
 *
 * Per-file options make autoplay and resume independent of the preceding
 * file's pause or end-of-file state. The generation number discards
 * command replies and events that belong to the previous file.
 *
 *****************************************************************************/
void MpvPlayer::Open(const std::wstring& path, bool paused, double position)
{
  const std::wstring full = FullPath(path);
  {
    std::lock_guard lock(stateLock);
    ++generation;
    currentEntry = -1;
    state = VideoState{};
    state.path = full;
    state.paused = paused;
  }
  std::string options = std::string("pause=") + (paused ? "yes" : "no");
  if (position > 0 && std::isfinite(position)) options += ",start=" + Number(position);
  Command({ "loadfile", Narrow(full), "replace", "-1", options });
}

void MpvPlayer::Stop()
{
  {
    std::lock_guard lock(stateLock);
    ++generation;
    currentEntry = -1;
    state = VideoState{};
  }
  Command({ "stop" });
}

void MpvPlayer::Pause()
{
  Command({ "cycle", "pause" });
}

void MpvPlayer::Seek(double seconds, bool absolute)
{
  if (!std::isfinite(seconds)) throw AppError(L"Specified argument was out of the range of valid values. (Parameter 'seconds')", AppError::Kind::Argument);
  Command({ "seek", Number(seconds), absolute ? "absolute+exact" : "relative+exact" });
}

void MpvPlayer::SetVolume(double volume)
{
  Command({ "set", "volume", Number(std::clamp(volume, 0.0, MaxVolume)) });
}

void MpvPlayer::SetMuted(bool muted)
{
  Command({ "set", "mute", muted ? "yes" : "no" });
}

void MpvPlayer::FrameStep(bool backwards)
{
  Command({ backwards ? "frame-back-step" : "frame-step" });
}

/*****************************************************************************
 * MpvPlayer::ReadEvents
 *
 * Event thread. Start/load events are matched against the path WVista
 * asked for so a late event from the previous file cannot mark the new
 * one as loaded or report its error.
 *
 *****************************************************************************/
void MpvPlayer::ReadEvents()
{
  while (!stopping) {
    const mpv_event* message = api.waitEvent(handle, 0.2);
    if (message->event_id == MPV_EVENT_SHUTDOWN) return;
    if (message->event_id == MPV_EVENT_PROPERTY_CHANGE && message->data) {
      const auto* property = static_cast<const mpv_event_property*>(message->data);
      if (!property->data) continue;
      const std::string name = property->name ? property->name : "";
      const double number = property->format == MPV_FORMAT_DOUBLE ? *static_cast<const double*>(property->data) : 0;
      const bool flag = property->format == MPV_FORMAT_FLAG && *static_cast<const int*>(property->data) != 0;
      std::lock_guard lock(stateLock);
      if (name == "time-pos" && std::isfinite(number)) state.position = std::max(0.0, number);
      else if (name == "duration" && std::isfinite(number)) state.duration = std::max(0.0, number);
      else if (name == "pause") state.paused = flag;
      else if (name == "eof-reached") state.ended = flag;
    } else if (message->event_id == MPV_EVENT_START_FILE || message->event_id == MPV_EVENT_FILE_LOADED ||
      message->event_id == MPV_EVENT_VIDEO_RECONFIG || message->event_id == MPV_EVENT_AUDIO_RECONFIG) {
      const std::wstring path = ReadText("path");
      const bool loadedEvent = message->event_id != MPV_EVENT_START_FILE;
      VideoState details;
      if (loadedEvent) {
        const std::wstring dimensions = ReadText("video-params/w") + L" x " + ReadText("video-params/h");
        details.description = ReadText("video-codec") + L" | " + dimensions + L" | " + ReadText("container-fps") + L" fps";
        details.color = ReadText("video-params/primaries") + L" / " + ReadText("video-params/gamma") + L" / " + ReadText("video-params/pixelformat");
        const auto decoder = ReadProperty("hwdec-current");
        details.decoder = decoder ? Widen(*decoder) : L"no";
        details.audio = ReadText("audio-codec") + L" | " + ReadText("audio-params/samplerate") + L" Hz | " +
          ReadText("audio-params/channel-count") + L" channels";
      }
      std::lock_guard lock(stateLock);
      if (state.path.empty() || !EqualsIgnoreCase(state.path, path)) continue;
      if (message->event_id == MPV_EVENT_START_FILE && message->data)
        currentEntry = static_cast<const mpv_event_start_file*>(message->data)->playlist_entry_id;
      if (loadedEvent) {
        state.loaded = true;
        state.description = details.description;
        state.color = details.color;
        state.decoder = details.decoder;
        state.audio = details.audio;
      }
    } else if (message->event_id == MPV_EVENT_END_FILE && message->data) {
      const auto* end = static_cast<const mpv_event_end_file*>(message->data);
      std::wstring failedPath;
      bool failed = false;
      {
        std::lock_guard lock(stateLock);
        failed = end->reason == MPV_END_FILE_REASON_ERROR && end->playlist_entry_id == currentEntry;
        failedPath = state.path;
      }
      if (failed && onError) onError(L"Cannot play " + failedPath + L": " + ErrorText(end->error));
    } else if (message->event_id == MPV_EVENT_COMMAND_REPLY && message->error < 0 && message->reply_userdata == generation) {
      if (onError) onError(L"Playback command failed: " + ErrorText(message->error));
    } else if (message->event_id == MPV_EVENT_CLIENT_MESSAGE && message->data) {
      const auto* input = static_cast<const mpv_event_client_message*>(message->data);
      const bool ours = input->num_args == 2 && input->args[0] && strcmp(input->args[0], "wvista") == 0;
      if (ours && onInput) onInput(Widen(input->args[1] ? input->args[1] : ""));
    } else if (message->event_id == MPV_EVENT_LOG_MESSAGE && message->data) {
      const auto* log = static_cast<const mpv_event_log_message*>(message->data);
      const std::wstring text = Trim(Widen(log->prefix ? log->prefix : "") + L": " + Widen(log->text ? log->text : ""));
      std::lock_guard lock(stateLock);
      logs.push_back(text);
      while (logs.size() > 40) logs.pop_front();
    } else if (message->event_id == MPV_EVENT_QUEUE_OVERFLOW) {
      if (onError) onError(L"The playback event queue overflowed. Stop and reopen this file.");
    }
  }
}

} // namespace wvista
