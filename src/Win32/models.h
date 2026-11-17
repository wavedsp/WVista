/************************************************************************
 *
 *  WVista - Viewer Model
 *
 *  FILE:      models.h
 *
 *  PURPOSE:   Platform-free state of the viewer: supported media types,
 *             folder listing, playback order, folder tabs with per-folder
 *             memory, and the settings document shared with WVista 1.x
 *             (%USERPROFILE%\.wvista\settings.json, same schema). None of
 *             this touches windows, so tests\Native covers it directly.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#pragma once

#include "util.h"

#include <array>
#include <functional>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <vector>

namespace wvista {

// The numeric values are stored in settings.json; never reorder.
enum class MediaKind { Image, Video };
enum class AppTheme { System, Light, Dark };
enum class AccentScheme { Blue, Green, Red, Purple, Grey };
enum class PlaybackMode { SingleFile, InOrder, ListLoop, Shuffle, Random, RepeatOne };
// Auto shows an image 1:1 while it fits the view and fits it otherwise.
enum class ImageSizing { Auto, Fit, Actual };

// ===================== Media files =======================

namespace MediaFiles {
// The static baseline: always accepted, and what Open-with registration and the installer use.
extern const std::vector<std::wstring> ImageExtensions;
extern const std::vector<std::wstring> VideoExtensions;
// The extensions this run accepts (FormatProbe's detected lists); the baseline until set.
std::vector<std::wstring> Supported(MediaKind kind);
void SetSupported(std::vector<std::wstring> images, std::vector<std::wstring> videos);
// Classifies by the Supported lists, so it gates folders, Open, drop and the command line.
std::optional<MediaKind> GetKind(std::wstring_view path);
// "m:ss", or "h:mm:ss" from one hour; "0:00" for negative or non-finite values.
std::wstring Time(double seconds);
}

// ===================== Folder browsing =======================

struct FolderEntry {
  std::wstring path;
  std::wstring name;
  bool isDirectory = false;
  bool isParent = false;
  wchar_t Glyph() const;   // Segoe Fluent Icons code point
};

struct FolderView {
  std::wstring path;
  MediaKind kind = MediaKind::Image;
  std::vector<FolderEntry> entries;   // "..", folders, then files; each group in natural order
  std::vector<std::wstring> files;    // the file entries' paths, in order
};

namespace FolderBrowser {
// Explorer's StrCmpLogicalW order with an ordinal tie-break, so the order is total.
int NaturalCompare(const std::wstring& first, const std::wstring& second);
FolderView Read(const std::wstring& path, MediaKind kind, const CancelToken& cancel);
}

// ===================== Playback order =======================

// Next/previous file for each playback mode. Shuffle keeps a bag so every
// file plays once per cycle; history lets Previous step back through it.
class NavigationOrder {
public:
  // Returns an index below bound; tests pass a deterministic source.
  using RandomSource = std::function<int(int bound)>;
  explicit NavigationOrder(RandomSource random = {});
  void Reset();
  void Select(const std::wstring& path);
  std::optional<std::wstring> Next(const std::vector<std::wstring>& files, const std::optional<std::wstring>& current,
    PlaybackMode mode, bool ended = false);
  std::optional<std::wstring> Previous(const std::vector<std::wstring>& files, const std::optional<std::wstring>& current,
    PlaybackMode mode);
private:
  RandomSource random;
  std::vector<std::wstring> history;
  std::vector<std::wstring> bag;
  int historyIndex = -1;
  PlaybackMode lastMode = PlaybackMode::SingleFile;
  bool shuffleStarted = false;
};

// ===================== Settings =======================

// Window bounds in WPF device-independent units (1/96 inch), as 1.x stored them.
struct WindowPlacement {
  double left = 0, top = 0, width = 0, height = 0;
  bool maximized = false;
  bool IsValid() const;
};

struct FolderMemory {
  MediaKind kind = MediaKind::Image;
  std::wstring folder;
  std::wstring file;
  double position = 0;   // seconds; videos only
};

constexpr int FolderTabCount = 3;
constexpr size_t MaxFolderMemory = 200;

// What FormatProbe detected, saved as "FormatCapabilities" (see formatprobe.h).
struct FormatCapabilities {
  int probeVersion = 0;
  std::wstring appVersion;
  std::vector<std::wstring> imageExtensions;
  std::vector<std::wstring> videoExtensions;
};

// Volume slider limit in percent. Above 100 libmpv amplifies digitally (its
// default volume-max is 130), which helps quietly mastered clips; like VLC's 125%.
constexpr double MaxVolume = 125;

struct ViewerSettings {
  std::optional<std::wstring> lastFile;
  std::optional<std::wstring> lastFolder;
  MediaKind kind = MediaKind::Image;
  double position = 0;
  bool infoExpanded = false;
  ImageSizing sizing = ImageSizing::Auto;
  double sidebarWidth = 245;
  double volume = 75;
  bool muted = false;
  AppTheme theme = AppTheme::System;
  AccentScheme accent = AccentScheme::Blue;
  PlaybackMode mode = PlaybackMode::InOrder;
  bool hardwareDecoding = true;
  std::optional<WindowPlacement> imageWindow;
  std::optional<WindowPlacement> videoWindow;
  // A missing folder means the default folder (see FolderTabs::DefaultFolder).
  std::array<std::optional<std::wstring>, FolderTabCount> imageTabs;
  std::array<std::optional<std::wstring>, FolderTabCount> videoTabs;
  int imageTab = 0;
  int videoTab = 0;
  // Most recent first; absent only in settings saved before folder tabs existed.
  std::optional<std::vector<FolderMemory>> folderMemory;
  // Absent in older files; a malformed object also reads as absent so it is probed again.
  std::optional<FormatCapabilities> formatCapabilities;
};

namespace FolderTabs {
std::wstring DefaultFolder(MediaKind kind);
std::array<std::optional<std::wstring>, FolderTabCount>& Tabs(ViewerSettings& settings, MediaKind kind);
int Active(const ViewerSettings& settings, MediaKind kind);
void SetActive(ViewerSettings& settings, MediaKind kind, int index);
std::wstring Folder(ViewerSettings& settings, MediaKind kind, int index);
void Remember(ViewerSettings& settings, MediaKind kind, const std::wstring& file, double position = 0);
const FolderMemory* Recall(const ViewerSettings& settings, MediaKind kind, const std::wstring& folder);
std::optional<std::wstring> ResumeTarget(const std::vector<std::wstring>& files, const std::optional<std::wstring>& remembered);
}

// settings.json with a per-file named mutex so several WVista windows can
// save without clobbering each other's window placements.
class SettingsStore {
public:
  // productName names the application in the save lock and its busy message.
  explicit SettingsStore(const std::wstring& directory, const std::wstring& productName = L"WVista");
  ViewerSettings Load();
  void Save(ViewerSettings& settings, const std::set<MediaKind>* changedWindows = nullptr);
  // Replaces only formatCapabilities in the document on disk; everything else stays as saved.
  void SaveFormatCapabilities(const FormatCapabilities& capabilities);
  const std::wstring& Path() const { return path; }
  static std::string Serialize(const ViewerSettings& settings);
  static ViewerSettings Deserialize(const std::string& utf8, const std::wstring& path);
private:
  ViewerSettings Read();
  void Write(const ViewerSettings& settings);
  template <typename F> auto WithLock(F action) -> decltype(action());
  std::wstring path;
  std::wstring mutexName;
  std::wstring product;
};

} // namespace wvista
