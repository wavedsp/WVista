/************************************************************************
 *
 *  WVista - Viewer Model
 *
 *  FILE:      models.cpp
 *
 *  PURPOSE:   Media types, folder listing, playback order, folder tabs
 *             and settings persistence. Each function is a direct port of
 *             Models.cs from 1.x; where .NET behaviour mattered (sorting,
 *             JSON layout, the settings mutex name) it is reproduced so
 *             1.x and 2.0 can share one settings file.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#include "models.h"
#include "json.h"

#include <bcrypt.h>
#include <knownfolders.h>
#include <shlobj.h>
#include <shlwapi.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <mutex>

namespace wvista {

// ===================== Media files =======================

const std::vector<std::wstring> MediaFiles::ImageExtensions = { L".jpg", L".jpeg", L".jpe", L".heic", L".heif",
  L".png", L".bmp", L".webp", L".avif", L".gif", L".tif", L".tiff", L".jxl", L".hdr", L".exr" };
const std::vector<std::wstring> MediaFiles::VideoExtensions = { L".mp4", L".m4v", L".mov", L".wmv", L".avi",
  L".mkv", L".webm", L".mpg", L".mpeg", L".ts", L".m2ts", L".mts" };

static bool ContainsIgnoreCase(const std::vector<std::wstring>& list, std::wstring_view value)
{
  return std::any_of(list.begin(), list.end(), [&](const std::wstring& item) { return EqualsIgnoreCase(item, value); });
}

namespace {

struct SupportedLists {
  std::vector<std::wstring> images;
  std::vector<std::wstring> videos;
};

// Folder listings call GetKind on worker threads while the UI thread may apply new lists.
std::mutex supportedLock;

std::shared_ptr<const SupportedLists>& SupportedSlot()
{
  static std::shared_ptr<const SupportedLists> slot =
    std::make_shared<const SupportedLists>(SupportedLists{ MediaFiles::ImageExtensions, MediaFiles::VideoExtensions });
  return slot;
}

std::shared_ptr<const SupportedLists> CurrentSupported()
{
  std::lock_guard lock(supportedLock);
  return SupportedSlot();
}

} // namespace

std::vector<std::wstring> MediaFiles::Supported(MediaKind kind)
{
  const auto lists = CurrentSupported();
  return kind == MediaKind::Image ? lists->images : lists->videos;
}

void MediaFiles::SetSupported(std::vector<std::wstring> images, std::vector<std::wstring> videos)
{
  auto lists = std::make_shared<const SupportedLists>(SupportedLists{ std::move(images), std::move(videos) });
  std::lock_guard lock(supportedLock);
  SupportedSlot() = std::move(lists);
}

std::optional<MediaKind> MediaFiles::GetKind(std::wstring_view path)
{
  const std::wstring extension = Extension(path);
  const auto lists = CurrentSupported();
  if (ContainsIgnoreCase(lists->images, extension)) return MediaKind::Image;
  if (ContainsIgnoreCase(lists->videos, extension)) return MediaKind::Video;
  return std::nullopt;
}

/*****************************************************************************
 * MediaFiles::Time
 *
 * TimeSpan.ToString("m\:ss") truncates to whole seconds and, below one hour,
 * shows only the minutes component; from one hour it switches to h:mm:ss.
 *
 *****************************************************************************/
std::wstring MediaFiles::Time(double seconds)
{
  if (!std::isfinite(seconds) || seconds < 0) return L"0:00";
  // TimeSpan.FromSeconds rounds to whole milliseconds before formatting
  const long long totalMs = std::llround(seconds * 1000.0);
  const long long total = totalMs / 1000;
  const long long hours = total / 3600;
  const long long minutes = (total / 60) % 60;
  const long long secs = total % 60;
  wchar_t buffer[48];
  if (seconds >= 3600) swprintf_s(buffer, L"%lld:%02lld:%02lld", hours % 24, minutes, secs);
  else swprintf_s(buffer, L"%lld:%02lld", minutes, secs);
  return buffer;
}

// ===================== Folder browsing =======================

wchar_t FolderEntry::Glyph() const
{
  if (isDirectory) return 0xE8B7;
  return MediaFiles::GetKind(path) == MediaKind::Image ? wchar_t(0xEB9F) : wchar_t(0xE714);
}

int FolderBrowser::NaturalCompare(const std::wstring& first, const std::wstring& second)
{
  const int comparison = StrCmpLogicalW(first.c_str(), second.c_str());
  if (comparison != 0) return comparison;
  const int ordinal = first.compare(second);
  return ordinal < 0 ? -1 : ordinal > 0 ? 1 : 0;
}

/*****************************************************************************
 * FolderBrowser::Read
 *
 * Lists subfolders and the files of one media kind. Hidden and system
 * entries are included, as DirectoryInfo.EnumerateFileSystemInfos did.
 * Runs on a worker thread; the token is checked per entry so leaving a huge
 * folder stops the listing promptly.
 *
 *****************************************************************************/
FolderView FolderBrowser::Read(const std::wstring& requested, MediaKind kind, const CancelToken& cancel)
{
  FolderView view;
  view.path = FullPath(requested);
  view.kind = kind;
  std::vector<FolderEntry> directories;
  std::vector<FolderEntry> files;
  WIN32_FIND_DATAW data{};
  const std::wstring pattern = CombinePath(view.path, L"*");
  HANDLE find = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &data, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
  if (find == INVALID_HANDLE_VALUE) {
    const DWORD error = GetLastError();
    if (error != ERROR_FILE_NOT_FOUND) ThrowFileError(error == ERROR_DIRECTORY ? ERROR_PATH_NOT_FOUND : error, view.path);
  } else {
    UniqueHandle guard(find);
    do {
      if (cancel && cancel->load()) {
        FindClose(guard.release());
        throw Cancelled();
      }
      const std::wstring name = data.cFileName;
      if (name == L"." || name == L"..") continue;
      const bool directory = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
      if (directory) directories.push_back({ CombinePath(view.path, name), name, true, false });
      else if (MediaFiles::GetKind(name) == kind) files.push_back({ CombinePath(view.path, name), name, false, false });
    } while (FindNextFileW(find, &data));
    FindClose(guard.release());
  }
  auto order = [](const FolderEntry& a, const FolderEntry& b) { return NaturalCompare(a.name, b.name) < 0; };
  std::sort(directories.begin(), directories.end(), order);
  std::sort(files.begin(), files.end(), order);
  const std::wstring parent = DirectoryName(TrimEndingSeparator(view.path));
  if (!parent.empty()) directories.insert(directories.begin(), { parent, L"..", true, true });
  ThrowIfCancelled(cancel);
  view.entries = std::move(directories);
  for (auto& file : files) view.files.push_back(file.path);
  view.entries.insert(view.entries.end(), std::make_move_iterator(files.begin()), std::make_move_iterator(files.end()));
  return view;
}

// ===================== Playback order =======================

static bool ContainsPath(const std::vector<std::wstring>& files, const std::wstring& path)
{
  return ContainsIgnoreCase(files, path);
}

NavigationOrder::NavigationOrder(RandomSource source) : random(std::move(source))
{
  if (!random) {
    auto engine = std::make_shared<std::mt19937>(std::random_device{}());
    random = [engine](int bound) { return std::uniform_int_distribution<int>(0, bound - 1)(*engine); };
  }
}

void NavigationOrder::Reset()
{
  history.clear();
  bag.clear();
  historyIndex = -1;
  shuffleStarted = false;
}

void NavigationOrder::Select(const std::wstring& path)
{
  if (historyIndex >= 0 && EqualsIgnoreCase(history[static_cast<size_t>(historyIndex)], path)) return;
  history.resize(static_cast<size_t>(historyIndex + 1));
  history.push_back(path);
  historyIndex = static_cast<int>(history.size()) - 1;
  std::erase_if(bag, [&](const std::wstring& p) { return EqualsIgnoreCase(p, path); });
}

/*****************************************************************************
 * NavigationOrder::Next
 *
 * ended is true when playback reached the end by itself, so the end-of-list
 * rules (stop for single file / in order, repeat for repeat one) apply only
 * to automatic advance, never to the user pressing Next.
 *
 *****************************************************************************/
std::optional<std::wstring> NavigationOrder::Next(const std::vector<std::wstring>& files,
  const std::optional<std::wstring>& current, PlaybackMode mode, bool ended)
{
  if (files.empty() || (ended && mode == PlaybackMode::SingleFile)) return std::nullopt;
  if (ended && mode == PlaybackMode::RepeatOne) return current;
  if (lastMode != mode) {
    bag.clear();
    shuffleStarted = false;
    lastMode = mode;
  }
  if (mode == PlaybackMode::Shuffle || mode == PlaybackMode::Random) {
    // After stepping back, Next first replays the forward history
    while (historyIndex + 1 < static_cast<int>(history.size())) {
      ++historyIndex;
      const std::wstring& path = history[static_cast<size_t>(historyIndex)];
      if (ContainsPath(files, path)) return path;
    }
  }
  std::wstring next;
  if (mode == PlaybackMode::Shuffle) {
    std::erase_if(bag, [&](const std::wstring& p) { return !ContainsPath(files, p); });
    if (bag.empty()) {
      for (const auto& p : files) {
        const bool isCurrent = current && EqualsIgnoreCase(p, *current);
        if (shuffleStarted || !isCurrent) bag.push_back(p);
      }
      for (size_t i = bag.size(); i > 1; --i) {
        const size_t j = static_cast<size_t>(random(static_cast<int>(i)));
        std::swap(bag[i - 1], bag[j]);
      }
      shuffleStarted = true;
      if (bag.empty()) bag.push_back(files[0]);
      if (bag.size() > 1 && current && bag[0] == *current) std::swap(bag[0], bag[1]);
    }
    next = bag.front();
    bag.erase(bag.begin());
  } else if (mode == PlaybackMode::Random) {
    std::vector<std::wstring> candidates;
    for (const auto& p : files) {
      if (!current || !EqualsIgnoreCase(p, *current)) candidates.push_back(p);
    }
    next = candidates.empty() ? files[0] : candidates[static_cast<size_t>(random(static_cast<int>(candidates.size())))];
  } else {
    int index = -1;
    if (current) {
      const auto found = std::find_if(files.begin(), files.end(), [&](const std::wstring& p) { return EqualsIgnoreCase(p, *current); });
      index = found == files.end() ? -1 : static_cast<int>(found - files.begin());
    }
    const bool atEnd = index + 1 >= static_cast<int>(files.size());
    if (atEnd && ended && (mode == PlaybackMode::InOrder || mode == PlaybackMode::RepeatOne)) return std::nullopt;
    next = files[static_cast<size_t>(index + 1) % files.size()];
  }
  Select(next);
  return next;
}

std::optional<std::wstring> NavigationOrder::Previous(const std::vector<std::wstring>& files,
  const std::optional<std::wstring>& current, PlaybackMode mode)
{
  if (files.empty()) return std::nullopt;
  if (mode == PlaybackMode::Shuffle || mode == PlaybackMode::Random) {
    while (historyIndex > 0) {
      --historyIndex;
      const std::wstring& path = history[static_cast<size_t>(historyIndex)];
      if (ContainsPath(files, path)) return path;
    }
    return current ? *current : files[0];
  }
  int index = 0;
  if (current) {
    const auto found = std::find_if(files.begin(), files.end(), [&](const std::wstring& p) { return EqualsIgnoreCase(p, *current); });
    index = found == files.end() ? -1 : static_cast<int>(found - files.begin());
  }
  const int count = static_cast<int>(files.size());
  std::wstring previous = files[static_cast<size_t>((std::max(index, 0) - 1 + count) % count)];
  Select(previous);
  return previous;
}

// ===================== Folder tabs =======================

bool WindowPlacement::IsValid() const
{
  return std::isfinite(left) && std::isfinite(top) && std::isfinite(width) && std::isfinite(height) &&
    std::abs(left) <= 1'000'000 && std::abs(top) <= 1'000'000 &&
    width >= 900 && width <= 32768 && height >= 550 && height <= 32768;
}

static std::wstring KnownFolder(REFKNOWNFOLDERID id)
{
  PWSTR raw = nullptr;
  const HRESULT hr = SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &raw);
  std::wstring path = SUCCEEDED(hr) && raw ? raw : L"";
  CoTaskMemFree(raw);
  return path;
}

std::wstring FolderTabs::DefaultFolder(MediaKind kind)
{
  const std::wstring folder = KnownFolder(kind == MediaKind::Image ? FOLDERID_Pictures : FOLDERID_Videos);
  return !folder.empty() && DirectoryExists(folder) ? folder : KnownFolder(FOLDERID_Profile);
}

std::array<std::optional<std::wstring>, FolderTabCount>& FolderTabs::Tabs(ViewerSettings& settings, MediaKind kind)
{
  return kind == MediaKind::Image ? settings.imageTabs : settings.videoTabs;
}

int FolderTabs::Active(const ViewerSettings& settings, MediaKind kind)
{
  return kind == MediaKind::Image ? settings.imageTab : settings.videoTab;
}

void FolderTabs::SetActive(ViewerSettings& settings, MediaKind kind, int index)
{
  const int clamped = std::clamp(index, 0, FolderTabCount - 1);
  if (kind == MediaKind::Image) settings.imageTab = clamped;
  else settings.videoTab = clamped;
}

std::wstring FolderTabs::Folder(ViewerSettings& settings, MediaKind kind, int index)
{
  const auto& folder = Tabs(settings, kind)[static_cast<size_t>(std::clamp(index, 0, FolderTabCount - 1))];
  return folder && DirectoryExists(*folder) ? *folder : DefaultFolder(kind);
}

/*****************************************************************************
 * FolderTabs::Remember
 *
 * Moves the folder's entry to the front. When the list grows past
 * MaxFolderMemory the oldest entries go first, but a folder that is open in
 * a tab is never forgotten, so switching tabs always resumes its file.
 *
 *****************************************************************************/
void FolderTabs::Remember(ViewerSettings& settings, MediaKind kind, const std::wstring& file, double position)
{
  const std::wstring folder = DirectoryName(file);
  if (!settings.folderMemory) settings.folderMemory.emplace();
  auto& memory = *settings.folderMemory;
  std::erase_if(memory, [&](const FolderMemory& item) { return item.kind == kind && EqualsIgnoreCase(item.folder, folder); });
  memory.insert(memory.begin(), { kind, folder, file, std::isfinite(position) ? std::max(0.0, position) : 0.0 });
  auto isTab = [&](const FolderMemory& item) {
    for (const auto& tab : Tabs(settings, item.kind)) {
      if (tab && EqualsIgnoreCase(item.folder, *tab)) return true;
    }
    return false;
  };
  for (int i = static_cast<int>(memory.size()) - 1; i >= 0 && memory.size() > MaxFolderMemory; --i) {
    if (!isTab(memory[static_cast<size_t>(i)])) memory.erase(memory.begin() + i);
  }
}

const FolderMemory* FolderTabs::Recall(const ViewerSettings& settings, MediaKind kind, const std::wstring& folder)
{
  if (!settings.folderMemory) return nullptr;
  for (const auto& item : *settings.folderMemory) {
    if (item.kind == kind && EqualsIgnoreCase(item.folder, folder)) return &item;
  }
  return nullptr;
}

/*****************************************************************************
 * FolderTabs::ResumeTarget
 *
 * The remembered file; if it was deleted, the file now sorted in its place
 * (so a series continues where it was); otherwise the first file.
 *
 *****************************************************************************/
std::optional<std::wstring> FolderTabs::ResumeTarget(const std::vector<std::wstring>& files, const std::optional<std::wstring>& remembered)
{
  if (files.empty()) return std::nullopt;
  if (!remembered) return files[0];
  for (const auto& file : files) {
    if (EqualsIgnoreCase(file, *remembered)) return file;
  }
  const std::wstring name = FileName(*remembered);
  for (const auto& file : files) {
    if (FolderBrowser::NaturalCompare(FileName(file), name) > 0) return file;
  }
  return files.back();
}

// ===================== Settings document =======================

namespace {

[[noreturn]] void Invalid(const std::wstring& what)
{
  throw AppError(what, AppError::Kind::InvalidData);
}

// STJ's message style for a type mismatch, so the startup error names the property.
[[noreturn]] void Mismatch(const std::wstring& path)
{
  Invalid(L"The JSON value could not be converted. Path: $." + path + L".");
}

double ReadDouble(const json::Value& value, const std::wstring& name)
{
  if (value.type != json::Value::Type::Number) Mismatch(name);
  return value.number;
}

int ReadInt(const json::Value& value, const std::wstring& name)
{
  if (value.type != json::Value::Type::Number || value.numberText.find_first_of(".eE") != std::string::npos) Mismatch(name);
  if (value.number < std::numeric_limits<int>::min() || value.number > std::numeric_limits<int>::max()) Mismatch(name);
  return static_cast<int>(value.number);
}

bool ReadBool(const json::Value& value, const std::wstring& name)
{
  if (value.type != json::Value::Type::Bool) Mismatch(name);
  return value.boolean;
}

std::optional<std::wstring> ReadString(const json::Value& value, const std::wstring& name)
{
  if (value.type == json::Value::Type::Null) return std::nullopt;
  if (value.type != json::Value::Type::String) Mismatch(name);
  return value.string;
}

std::optional<WindowPlacement> ReadPlacement(const json::Value& value, const std::wstring& name)
{
  if (value.type == json::Value::Type::Null) return std::nullopt;
  if (value.type != json::Value::Type::Object) Mismatch(name);
  WindowPlacement placement;
  for (const auto& [key, item] : value.members) {
    if (key == L"Left") placement.left = ReadDouble(item, name + L".Left");
    else if (key == L"Top") placement.top = ReadDouble(item, name + L".Top");
    else if (key == L"Width") placement.width = ReadDouble(item, name + L".Width");
    else if (key == L"Height") placement.height = ReadDouble(item, name + L".Height");
    else if (key == L"Maximized") placement.maximized = ReadBool(item, name + L".Maximized");
  }
  return placement;
}

/*****************************************************************************
 * ReadCapabilities
 *
 * Lenient, unlike the 1.x keys: a damaged FormatCapabilities object only
 * means the formats are detected again, so it never fails the start-up.
 *
 *****************************************************************************/
std::optional<FormatCapabilities> ReadCapabilities(const json::Value& value)
{
  if (value.type != json::Value::Type::Object) return std::nullopt;
  FormatCapabilities capabilities;
  bool hasVersion = false, hasApp = false, hasImages = false, hasVideos = false;
  auto readList = [](const json::Value& list, std::vector<std::wstring>& target) {
    if (list.type != json::Value::Type::Array) return false;
    for (const json::Value& item : list.items) {
      if (item.type != json::Value::Type::String) return false;
      target.push_back(item.string);
    }
    return true;
  };
  for (const auto& [key, item] : value.members) {
    if (key == L"ProbeVersion") {
      const bool integer = item.type == json::Value::Type::Number && item.numberText.find_first_of(".eE") == std::string::npos &&
        item.number >= 0 && item.number <= std::numeric_limits<int>::max();
      if (!integer) return std::nullopt;
      capabilities.probeVersion = static_cast<int>(item.number);
      hasVersion = true;
    }
    else if (key == L"AppVersion") {
      if (item.type != json::Value::Type::String) return std::nullopt;
      capabilities.appVersion = item.string;
      hasApp = true;
    }
    else if (key == L"ImageExtensions") {
      capabilities.imageExtensions.clear();
      if (!readList(item, capabilities.imageExtensions)) return std::nullopt;
      hasImages = true;
    }
    else if (key == L"VideoExtensions") {
      capabilities.videoExtensions.clear();
      if (!readList(item, capabilities.videoExtensions)) return std::nullopt;
      hasVideos = true;
    }
  }
  if (!hasVersion || !hasApp || !hasImages || !hasVideos) return std::nullopt;
  return capabilities;
}

} // namespace

/*****************************************************************************
 * SettingsStore::Deserialize
 *
 * Parse, validate and normalise one settings document. Validation failures
 * are startup errors, exactly as in 1.x: a damaged file is reported rather
 * than silently replaced, so the user's folders and tabs are not lost.
 *
 *****************************************************************************/
ViewerSettings SettingsStore::Deserialize(const std::string& utf8, const std::wstring& path)
{
  const json::Value root = json::Parse(utf8);
  if (root.type == json::Value::Type::Null) Invalid(L"Empty settings document: " + path);
  if (root.type != json::Value::Type::Object) Mismatch(L"");
  ViewerSettings s;
  bool imageTabsNull = false, videoTabsNull = false, imageTabsLong = false, videoTabsLong = false;
  bool badMemory = false;
  int theme = 0, accent = 0, kind = 0, mode = 1;
  // ImageSizing replaced ActualSize, which is still written for older versions.
  std::optional<int> sizing;
  bool actualSize = false;
  auto readTabs = [&](const json::Value& value, const std::wstring& name,
    std::array<std::optional<std::wstring>, FolderTabCount>& tabs, bool& isNull, bool& tooLong) {
    tabs = {};
    if (value.type == json::Value::Type::Null) { isNull = true; return; }
    if (value.type != json::Value::Type::Array) Mismatch(name);
    tooLong = value.items.size() > FolderTabCount;
    for (size_t i = 0; i < value.items.size(); ++i) {
      auto folder = ReadString(value.items[i], name + L"[" + std::to_wstring(i) + L"]");
      if (i < FolderTabCount) tabs[i] = std::move(folder);
    }
  };
  for (const auto& [key, value] : root.members) {
    if (key == L"LastFile") s.lastFile = ReadString(value, key);
    else if (key == L"LastFolder") s.lastFolder = ReadString(value, key);
    else if (key == L"Kind") kind = ReadInt(value, key);
    else if (key == L"Position") s.position = ReadDouble(value, key);
    else if (key == L"InfoExpanded") s.infoExpanded = ReadBool(value, key);
    else if (key == L"ActualSize") actualSize = ReadBool(value, key);
    else if (key == L"ImageSizing") sizing = ReadInt(value, key);
    else if (key == L"SidebarWidth") s.sidebarWidth = ReadDouble(value, key);
    else if (key == L"Volume") s.volume = ReadDouble(value, key);
    else if (key == L"Muted") s.muted = ReadBool(value, key);
    else if (key == L"Theme") theme = ReadInt(value, key);
    else if (key == L"Accent") accent = ReadInt(value, key);
    else if (key == L"Mode") mode = ReadInt(value, key);
    else if (key == L"HardwareDecoding") s.hardwareDecoding = ReadBool(value, key);
    else if (key == L"ImageWindow") s.imageWindow = ReadPlacement(value, key);
    else if (key == L"VideoWindow") s.videoWindow = ReadPlacement(value, key);
    else if (key == L"ImageTabs") readTabs(value, key, s.imageTabs, imageTabsNull, imageTabsLong);
    else if (key == L"VideoTabs") readTabs(value, key, s.videoTabs, videoTabsNull, videoTabsLong);
    else if (key == L"ImageTab") s.imageTab = ReadInt(value, key);
    else if (key == L"VideoTab") s.videoTab = ReadInt(value, key);
    else if (key == L"FormatCapabilities") s.formatCapabilities = ReadCapabilities(value);
    else if (key == L"FolderMemory") {
      if (value.type == json::Value::Type::Null) { s.folderMemory.reset(); continue; }
      if (value.type != json::Value::Type::Array) Mismatch(key);
      s.folderMemory.emplace();
      for (size_t i = 0; i < value.items.size(); ++i) {
        const auto& item = value.items[i];
        const std::wstring at = key + L"[" + std::to_wstring(i) + L"]";
        if (item.type == json::Value::Type::Null) { badMemory = true; continue; }
        if (item.type != json::Value::Type::Object) Mismatch(at);
        FolderMemory entry;
        int itemKind = 0;
        bool hasFolder = true, hasFile = true;
        for (const auto& [field, fieldValue] : item.members) {
          if (field == L"Kind") itemKind = ReadInt(fieldValue, at + L".Kind");
          else if (field == L"Folder") { auto text = ReadString(fieldValue, at + L".Folder"); hasFolder = text.has_value(); entry.folder = text.value_or(L""); }
          else if (field == L"File") { auto text = ReadString(fieldValue, at + L".File"); hasFile = text.has_value(); entry.file = text.value_or(L""); }
          else if (field == L"Position") entry.position = ReadDouble(fieldValue, at + L".Position");
        }
        if (itemKind < 0 || itemKind > 1 || !hasFolder || !hasFile) badMemory = true;
        entry.kind = static_cast<MediaKind>(itemKind);
        s.folderMemory->push_back(std::move(entry));
      }
    }
  }
  const bool valid = theme >= 0 && theme <= 2 && accent >= 0 && accent <= 4 && kind >= 0 && kind <= 1 && mode >= 0 && mode <= 5 &&
    std::isfinite(s.volume) && std::isfinite(s.position) && std::isfinite(s.sidebarWidth) &&
    (!s.imageWindow || s.imageWindow->IsValid()) && (!s.videoWindow || s.videoWindow->IsValid()) &&
    !imageTabsNull && !imageTabsLong && !videoTabsNull && !videoTabsLong &&
    s.imageTab >= 0 && s.imageTab < FolderTabCount && s.videoTab >= 0 && s.videoTab < FolderTabCount && !badMemory;
  if (!valid) Invalid(L"Invalid viewer settings: " + path);
  s.theme = static_cast<AppTheme>(theme);
  s.accent = static_cast<AccentScheme>(accent);
  s.kind = static_cast<MediaKind>(kind);
  s.mode = static_cast<PlaybackMode>(mode);
  s.sizing = sizing && *sizing >= 0 && *sizing <= 2 ? static_cast<ImageSizing>(*sizing)
    : actualSize ? ImageSizing::Actual : ImageSizing::Auto;
  s.volume = std::clamp(s.volume, 0.0, MaxVolume);
  s.position = std::max(0.0, s.position);
  s.sidebarWidth = std::clamp(s.sidebarWidth, 170.0, 480.0);
  if (!s.folderMemory) {
    // Settings from before folder tabs: the last folder becomes the first tab of its kind
    s.folderMemory.emplace();
    if (s.lastFolder) {
      FolderTabs::Tabs(s, s.kind)[0] = s.lastFolder;
      FolderTabs::SetActive(s, s.kind, 0);
      const bool sameFolder = s.lastFile && EqualsIgnoreCase(*s.lastFolder, DirectoryName(*s.lastFile));
      if (sameFolder) s.folderMemory->push_back({ s.kind, *s.lastFolder, *s.lastFile, s.position });
    }
  }
  for (auto& item : *s.folderMemory) item.position = std::max(0.0, item.position);
  if (s.folderMemory->size() > MaxFolderMemory) s.folderMemory->resize(MaxFolderMemory);
  return s;
}

/*****************************************************************************
 * SettingsStore::Serialize
 *
 * The STJ layout of 1.x's ViewerSettings: same property order, enums as
 * numbers, and the computed IsValid that the WPF record serialised too.
 *
 *****************************************************************************/
std::string SettingsStore::Serialize(const ViewerSettings& s)
{
  json::Writer w;
  auto optionalString = [&](const std::optional<std::wstring>& value) {
    if (value) w.String(*value);
    else w.Null();
  };
  auto placement = [&](const std::optional<WindowPlacement>& value) {
    if (!value) { w.Null(); return; }
    w.BeginObject();
    w.Name(L"Left"); w.Number(value->left);
    w.Name(L"Top"); w.Number(value->top);
    w.Name(L"Width"); w.Number(value->width);
    w.Name(L"Height"); w.Number(value->height);
    w.Name(L"Maximized"); w.Bool(value->maximized);
    w.Name(L"IsValid"); w.Bool(value->IsValid());
    w.EndObject();
  };
  auto tabs = [&](const std::array<std::optional<std::wstring>, FolderTabCount>& value) {
    w.BeginArray();
    for (const auto& tab : value) optionalString(tab);
    w.EndArray();
  };
  w.BeginObject();
  w.Name(L"LastFile"); optionalString(s.lastFile);
  w.Name(L"LastFolder"); optionalString(s.lastFolder);
  w.Name(L"Kind"); w.Integer(static_cast<int>(s.kind));
  w.Name(L"Position"); w.Number(s.position);
  w.Name(L"InfoExpanded"); w.Bool(s.infoExpanded);
  w.Name(L"ActualSize"); w.Bool(s.sizing == ImageSizing::Actual);
  w.Name(L"ImageSizing"); w.Integer(static_cast<int>(s.sizing));
  w.Name(L"SidebarWidth"); w.Number(s.sidebarWidth);
  w.Name(L"Volume"); w.Number(s.volume);
  w.Name(L"Muted"); w.Bool(s.muted);
  w.Name(L"Theme"); w.Integer(static_cast<int>(s.theme));
  w.Name(L"Accent"); w.Integer(static_cast<int>(s.accent));
  w.Name(L"Mode"); w.Integer(static_cast<int>(s.mode));
  w.Name(L"HardwareDecoding"); w.Bool(s.hardwareDecoding);
  w.Name(L"ImageWindow"); placement(s.imageWindow);
  w.Name(L"VideoWindow"); placement(s.videoWindow);
  w.Name(L"ImageTabs"); tabs(s.imageTabs);
  w.Name(L"VideoTabs"); tabs(s.videoTabs);
  w.Name(L"ImageTab"); w.Integer(s.imageTab);
  w.Name(L"VideoTab"); w.Integer(s.videoTab);
  w.Name(L"FolderMemory");
  if (!s.folderMemory) {
    w.Null();
  } else {
    w.BeginArray();
    for (const auto& item : *s.folderMemory) {
      w.BeginObject();
      w.Name(L"Kind"); w.Integer(static_cast<int>(item.kind));
      w.Name(L"Folder"); w.String(item.folder);
      w.Name(L"File"); w.String(item.file);
      w.Name(L"Position"); w.Number(item.position);
      w.EndObject();
    }
    w.EndArray();
  }
  if (s.formatCapabilities) {
    const FormatCapabilities& capabilities = *s.formatCapabilities;
    auto list = [&](const std::vector<std::wstring>& extensions) {
      w.BeginArray();
      for (const auto& extension : extensions) w.String(extension);
      w.EndArray();
    };
    w.Name(L"FormatCapabilities");
    w.BeginObject();
    w.Name(L"ProbeVersion"); w.Integer(capabilities.probeVersion);
    w.Name(L"AppVersion"); w.String(capabilities.appVersion);
    w.Name(L"ImageExtensions"); list(capabilities.imageExtensions);
    w.Name(L"VideoExtensions"); list(capabilities.videoExtensions);
    w.EndObject();
  }
  w.EndObject();
  return w.Text();
}

// ===================== Settings store =======================

static std::wstring Sha256Hex(const std::string& data)
{
  unsigned char hash[32]{};
  const NTSTATUS status = BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0,
    reinterpret_cast<PUCHAR>(const_cast<char*>(data.data())), static_cast<ULONG>(data.size()), hash, sizeof(hash));
  if (status != 0) throw AppError(L"SHA-256 is not available.");
  std::wstring hex;
  for (unsigned char b : hash) {
    wchar_t pair[3];
    swprintf_s(pair, L"%02X", b);
    hex += pair;
  }
  return hex;
}

SettingsStore::SettingsStore(const std::wstring& directory, const std::wstring& productName) : product(productName)
{
  const int created = SHCreateDirectoryExW(nullptr, FullPath(directory).c_str(), nullptr);
  if (created != ERROR_SUCCESS && created != ERROR_ALREADY_EXISTS && created != ERROR_FILE_EXISTS) {
    ThrowFileError(static_cast<DWORD>(created), directory);
  }
  path = FullPath(CombinePath(directory, L"settings.json"));
  mutexName = L"Local\\" + product + L".Settings." + Sha256Hex(Narrow(ToUpperInvariant(path)));
}

/*****************************************************************************
 * SettingsStore::WithLock
 *
 * The same named mutex 1.x used, so a 1.x and a 2.0 window running side by
 * side also serialise their saves (WinIPV and WinVMP use their own name,
 * and their own settings file anyway). An abandoned mutex (a crashed instance)
 * still grants ownership.
 *
 *****************************************************************************/
template <typename F>
auto SettingsStore::WithLock(F action) -> decltype(action())
{
  UniqueHandle mutex(CreateMutexW(nullptr, FALSE, mutexName.c_str()));
  if (!mutex) throw AppError(L"Could not create the settings lock: " + SystemMessage(GetLastError()));
  const DWORD wait = WaitForSingleObject(mutex.get(), 5000);
  const bool acquired = wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED;
  if (!acquired) throw AppError(L"Another " + product + L" instance is still saving settings. Try again.", AppError::Kind::Busy);
  struct Release {
    HANDLE handle;
    ~Release() { ReleaseMutex(handle); }
  } release{ mutex.get() };
  return action();
}

static std::string ReadAllBytes(const std::wstring& path)
{
  UniqueHandle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
  if (file.get() == INVALID_HANDLE_VALUE) {
    const DWORD error = GetLastError();
    file.release();
    ThrowFileError(error, path);
  }
  LARGE_INTEGER size{};
  GetFileSizeEx(file.get(), &size);
  std::string data(static_cast<size_t>(size.QuadPart), '\0');
  DWORD read = 0;
  const BOOL ok = data.empty() || ReadFile(file.get(), data.data(), static_cast<DWORD>(data.size()), &read, nullptr);
  if (!ok) ThrowFileError(GetLastError(), path);
  data.resize(read);
  return data;
}

ViewerSettings SettingsStore::Read()
{
  if (!FileExists(path)) return {};
  return Deserialize(ReadAllBytes(path), path);
}

ViewerSettings SettingsStore::Load()
{
  return WithLock([this] { return Read(); });
}

/*****************************************************************************
 * SettingsStore::Save
 *
 * changedWindows lists the media kinds whose placement this window changed;
 * the other kinds keep what is on disk, so closing one window does not undo
 * another instance's window position. The document is written to a unique
 * temporary file and moved into place so readers never see half a file.
 *
 *****************************************************************************/
void SettingsStore::Save(ViewerSettings& settings, const std::set<MediaKind>* changedWindows)
{
  WithLock([&] {
    if (changedWindows && FileExists(path)) {
      const ViewerSettings latest = Read();
      if (!changedWindows->contains(MediaKind::Image)) settings.imageWindow = latest.imageWindow;
      if (!changedWindows->contains(MediaKind::Video)) settings.videoWindow = latest.videoWindow;
    }
    Write(settings);
  });
}

void SettingsStore::SaveFormatCapabilities(const FormatCapabilities& capabilities)
{
  WithLock([&] {
    ViewerSettings latest = Read();
    latest.formatCapabilities = capabilities;
    Write(latest);
  });
}

// Called with the lock held.
void SettingsStore::Write(const ViewerSettings& settings)
{
  GUID guid{};
  CoCreateGuid(&guid);
  wchar_t suffix[40];
  swprintf_s(suffix, L"%08lx%04hx%04hx%02x%02x%02x%02x%02x%02x%02x%02x", guid.Data1, guid.Data2, guid.Data3,
    guid.Data4[0], guid.Data4[1], guid.Data4[2], guid.Data4[3], guid.Data4[4], guid.Data4[5], guid.Data4[6], guid.Data4[7]);
  const std::wstring temporary = path + L"." + suffix + L".tmp";
  const std::string text = Serialize(settings);
  struct Cleanup {
    const std::wstring& file;
    ~Cleanup() { DeleteFileW(file.c_str()); }
  } cleanup{ temporary };
  {
    UniqueHandle file(CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (file.get() == INVALID_HANDLE_VALUE) {
      const DWORD error = GetLastError();
      file.release();
      ThrowFileError(error, temporary);
    }
    DWORD written = 0;
    const BOOL ok = WriteFile(file.get(), text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
    if (!ok || written != text.size()) ThrowFileError(GetLastError(), temporary);
  }
  const BOOL moved = MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
  if (!moved) ThrowFileError(GetLastError(), path);
}

} // namespace wvista
