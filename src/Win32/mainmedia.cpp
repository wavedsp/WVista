/************************************************************************
 *
 *  WVista - Main window media operations
 *
 *  FILE:      mainmedia.cpp
 *
 *  PURPOSE:   Folder browsing, opening images and videos, prefetch,
 *             playback control, subtitles and the metadata panel - the
 *             1.x MainWindow.xaml.cs, .Playback.cs, .Subtitles.cs and
 *             .Metadata.cs logic. Long steps are member coroutines whose
 *             worker-thread parts run in Background; every one is started
 *             through Guard so errors reach ShowError and closing can wait
 *             for them.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#include "mainwindow.h"

#include <shlobj.h>

#include <algorithm>
#include <cmath>

namespace wvista {

namespace {

const wchar_t PlayGlyph = 0xE768;
const wchar_t PauseGlyph = 0xE769;

std::wstring UserProfile()
{
  wchar_t* path = nullptr;
  const HRESULT hr = SHGetKnownFolderPath(FOLDERID_Profile, 0, nullptr, &path);
  std::wstring result = SUCCEEDED(hr) && path ? path : L"";
  CoTaskMemFree(path);
  return result;
}

std::optional<WIN32_FILE_ATTRIBUTE_DATA> FileData(const std::wstring& path)
{
  WIN32_FILE_ATTRIBUTE_DATA data{};
  const BOOL found = GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data);
  if (!found) return std::nullopt;
  return data;
}

uint64_t FileSize(const WIN32_FILE_ATTRIBUTE_DATA& data)
{
  return (static_cast<uint64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
}

// .NET's "yyyy-MM-dd HH:mm:ss" of FileInfo.LastWriteTime (local time).
std::wstring LocalTime(const FILETIME& utc)
{
  SYSTEMTIME universal{}, local{};
  FileTimeToSystemTime(&utc, &universal);
  SystemTimeToTzSpecificLocalTime(nullptr, &universal, &local);
  wchar_t text[32];
  swprintf_s(text, L"%04u-%02u-%02u %02u:%02u:%02u", local.wYear, local.wMonth, local.wDay, local.wHour, local.wMinute,
    local.wSecond);
  return text;
}

std::wstring KindName(MediaKind kind)
{
  return kind == MediaKind::Image ? L"image" : L"video";
}

bool IsKind(const std::optional<std::wstring>& path, MediaKind kind)
{
  if (!path) return false;
  const std::optional<MediaKind> found = MediaFiles::GetKind(*path);
  return found && *found == kind;
}

} // namespace

// ===================== Operations =======================

void MainWindow::StartOperation(Task task)
{
  Guard(std::move(task)).Detach();
}

/*****************************************************************************
 * MainWindow::Guard
 *
 * 1.x's GuardAsync plus the bookkeeping that lets WM_CLOSE wait for every
 * running operation before the window and the player are destroyed.
 *
 *****************************************************************************/
Task MainWindow::Guard(Task inner)
{
  liveOperations++;
  std::optional<std::wstring> error;
  try {
    co_await inner;
  }
  catch (const Cancelled&) {
  }
  catch (const AppError& failure) {
    error = failure.Message();
  }
  catch (const std::exception& failure) {
    error = Widen(failure.what());
  }
  liveOperations--;
  if (error) ShowError(*error);
  FinishCloseIfReady();
}

void MainWindow::ShowError(const std::wstring& message)
{
  if (closing) return;
  SetStatus(message);
  slideShow = false;
  view.SetVideoVisible(false);
  view.SetImageVisible(false);
  view.SetMessage(message);
  view.SetMessageVisible(true);
  if (fullscreen) ExitFullscreen();
  SetPlaybackState(L"Error");
  mediaFailed = true;
  mediaToken->store(true);
  prefetchToken->store(true);
  prefetchKey.reset();
  SetPositionEnabled(false);
  SetPlayGlyph(false);
  const bool playerOpen = player && !player->State().path.empty();
  if (playerOpen) player->Stop();
}

bool MainWindow::IsCurrentKind(MediaKind kind) const
{
  return IsKind(currentPath, kind);
}

Task MainWindow::OpenPath(std::wstring path, bool restore)
{
  path = FullPath(path);
  if (DirectoryExists(path)) {
    co_await Browse(path, settings.kind);
    co_return;
  }
  if (!FileExists(path)) throw AppError(L"The selected file no longer exists.");
  const std::wstring refusal = product.Refusal(path);
  if (!refusal.empty()) {
    // A dialog rather than ShowError, so whatever is on screen keeps playing;
    // a refused start-up file still opens its folder in this product's kind.
    MessageBoxW(hwnd, refusal.c_str(), product.name, MB_OK | MB_ICONINFORMATION);
    if (!folder) co_await Browse(DirectoryName(path), settings.kind);
    co_return;
  }
  const std::optional<MediaKind> kind = MediaFiles::GetKind(path);
  if (!kind) throw AppError(L"This file extension is not supported.");
  const std::wstring directory = DirectoryName(path);
  const bool sameFolder = folder && folder->path == directory && folder->kind == *kind;
  if (!sameFolder) co_await Browse(directory, *kind, false);
  co_await OpenMedia(path, restore && *kind == MediaKind::Video, restore ? settings.position : 0);
}

/*****************************************************************************
 * MainWindow::Browse
 *
 * autoSelect resumes the folder's remembered file (or the first one).
 * fromChild (going up with "..") keeps the current file on screen and
 * selects the folder that was left. tab makes that folder tab active once
 * the folder is read.
 *
 *****************************************************************************/
Task MainWindow::Browse(std::wstring path, MediaKind kind, bool autoSelect, std::optional<std::wstring> fromChild,
  std::optional<int> tab)
{
  path = FullPath(path);
  folderToken->store(true);
  folderToken = NewCancelToken();
  const CancelToken token = folderToken;
  RememberCurrent();
  const bool keep = fromChild && currentPath && folder && folder->kind == kind;
  if (!keep) {
    mediaToken->store(true);
    prefetchToken->store(true);
    prefetchKey.reset();
    slideShow = false;
    if (player) player->Stop();
    currentPath.reset();
    ResetMetadata();
    mediaFailed = false;
    currentImage.reset();
    view.SetImage(nullptr, settings.sizing);
    view.SetVideoVisible(false);
    view.SetImageVisible(false);
    view.SetMessageVisible(true);
    view.SetMessage(L"Reading folder...");
  }
  SetStatus(L"Opening " + path);
  FolderView result = co_await Background([path, kind, token] { return FolderBrowser::Read(path, kind, token); });
  ThrowIfCancelled(token);
  if (closing) co_return;
  if (windowKind != kind) {
    RememberWindowPlacement();
    windowKind = kind;
    RestoreWindowPlacement();
  }
  folder = std::move(result);
  order.Reset();
  settings.kind = kind;
  settings.lastFolder = folder->path;
  if (tab) FolderTabs::SetActive(settings, kind, *tab);
  FolderTabs::Tabs(settings, kind)[static_cast<size_t>(FolderTabs::Active(settings, kind))] = folder->path;
  folders.list.SetEntries(folder->entries);
  RefreshBindings();
  UpdateTabs();
  SetStatus(folder->path);
  if (keep) {
    if (currentPath) order.Select(*currentPath);
  }
  else {
    SetPlaybackState(L"Stopped");
    SetInfo(L"", L"", L"");
    SetPositionEnabled(false);
    view.SetMessage(folder->files.empty() ? L"No " + KindName(kind) + L" files in this folder." : L"Select a file to view.");
  }
  if (fromChild) SelectFolderEntry(*fromChild, true);
  if (autoSelect && !keep && !currentPath) co_await ResumeFolder();
}

Task MainWindow::ResumeFolder()
{
  if (!folder) co_return;
  const FolderMemory* found = FolderTabs::Recall(settings, folder->kind, folder->path);
  const std::optional<FolderMemory> memory = found ? std::optional<FolderMemory>(*found) : std::nullopt;
  const std::optional<std::wstring> target =
    FolderTabs::ResumeTarget(folder->files, memory ? std::optional<std::wstring>(memory->file) : std::nullopt);
  if (!target) {
    // No media here: select the first subfolder instead of "..".
    for (const FolderEntry& entry : folder->entries) {
      if (!entry.isDirectory || entry.isParent) continue;
      SelectFolderEntry(entry.path, true);
      break;
    }
    co_return;
  }
  const bool exact = memory && EqualsIgnoreCase(*target, memory->file);
  const bool video = folder->kind == MediaKind::Video;
  // Videos are loaded paused so entering a folder or switching tabs never starts sound by itself.
  co_await OpenMedia(*target, video, exact && video ? memory->position : 0);
  if (memory && !exact) SetStatus(L"The last viewed file is no longer available: " + memory->file);
}

void MainWindow::SelectFolderEntry(const std::wstring& path, bool directory)
{
  const std::vector<FolderEntry>& entries = folders.list.Entries();
  for (size_t i = 0; i < entries.size(); i++) {
    const FolderEntry& entry = entries[i];
    const bool match = entry.isDirectory == directory && (!directory || !entry.isParent) && EqualsIgnoreCase(entry.path, path);
    if (!match) continue;
    folders.list.Select(static_cast<int>(i));
    return;
  }
  if (!directory) folders.list.Select(-1);
}

void MainWindow::RememberCurrent()
{
  if (!currentPath) return;
  const std::optional<MediaKind> kind = MediaFiles::GetKind(*currentPath);
  if (!kind) return;
  double position = 0;
  if (*kind == MediaKind::Video && player) {
    const VideoState state = player->State();
    if (state.loaded && !state.ended && EqualsIgnoreCase(*currentPath, state.path)) position = state.position;
  }
  FolderTabs::Remember(settings, *kind, *currentPath, position);
}

Task MainWindow::SwitchTab(int index)
{
  const MediaKind kind = settings.kind;
  const bool current = index == FolderTabs::Active(settings, kind) && folder && folder->kind == kind;
  if (!current) {
    try {
      co_await Browse(FolderTabs::Folder(settings, kind, index), kind, true, std::nullopt, index);
    }
    catch (...) {
      UpdateTabs();
      throw;
    }
  }
  UpdateTabs();
}

void MainWindow::UpdateTabs()
{
  const MediaKind kind = folder ? folder->kind : settings.kind;
  const int active = FolderTabs::Active(settings, kind);
  const std::wstring home = UserProfile();
  for (int i = 0; i < FolderTabCount; i++) {
    const std::wstring path = FolderTabs::Folder(settings, kind, i);
    const std::wstring name = EqualsIgnoreCase(path, home) ? L"Home" : FileName(TrimEndingSeparator(path));
    folders.SetTab(i, name.empty() ? path : name, path, i == active);
  }
  folders.SetKind(kind);
}

void MainWindow::RefreshBindings()
{
  const std::wstring title = product.Title(currentPath);
  SetWindowTextW(hwnd, title.c_str());
  controls.SetFileHeading(currentPath ? FileName(*currentPath) : L"No file open", currentPath.value_or(L""));
  controls.SetCurrentPath(currentPath.value_or(L""));
  std::wstring heading = L"Choose a folder";
  std::wstring summary;
  if (folder) {
    heading = FileName(TrimEndingSeparator(folder->path));
    if (heading.empty()) heading = folder->path;
    summary = std::to_wstring(folder->files.size()) + (folder->kind == MediaKind::Image ? L" images" : L" videos");
  }
  folders.SetHeading(heading, folder ? folder->path : L"");
  SetSummary(summary);
}

void MainWindow::SetPlaybackState(const std::wstring& state)
{
  playbackState = state;
  controls.SetPlaybackState(state);
}

void MainWindow::SetInfo(const std::wstring& format, const std::wstring& color, const std::wstring& audio)
{
  controls.SetInfo(format, color, audio);
}

void MainWindow::SetPlayGlyph(bool playing)
{
  const wchar_t glyph = playing ? PauseGlyph : PlayGlyph;
  if (controls.play->glyph == glyph) return;
  controls.play->glyph = glyph;
  controls.Refresh();
}

void MainWindow::SetPositionEnabled(bool enabled)
{
  if (controls.position->enabled == enabled) return;
  controls.position->enabled = enabled;
  controls.Refresh();
}

/*****************************************************************************
 * MainWindow::OpenMedia
 *
 * Shows an image or starts a video. paused and position restore a video's
 * remembered state; images ignore both.
 *
 *****************************************************************************/
Task MainWindow::OpenMedia(std::wstring path, bool paused, double position)
{
  CancelSeek();
  folderToken->store(true);
  mediaToken->store(true);
  mediaToken = NewCancelToken();
  const CancelToken token = mediaToken;
  currentPath = path;
  ResetMetadata(path);
  mediaFailed = false;
  currentImage.reset();
  eofHandled = false;
  SetInfo(L"", L"", L"");
  SetPlaybackState(L"Loading");
  view.SetMessage(L"Opening " + FileName(path) + L"...");
  view.SetMessageVisible(true);
  SetStatus(path);
  SelectFolderEntry(path, false);
  order.Select(path);
  RefreshBindings();
  if (IsKind(path, MediaKind::Image)) {
    if (player) player->Stop();
    view.SetVideoVisible(false);
    view.SetImageVisible(true);
    ThrowIfCancelled(token);
    const POINT size = PreviewSize();
    const bool actual = settings.sizing == ImageSizing::Actual;
    std::shared_ptr<const ImageFrame> frame = images.TryCached(path, size.x, size.y, actual);
    if (!frame) {
      ImageLoader* loader = &images;
      frame = co_await Background([loader, path, size, actual, token] { return loader->Load(path, size.x, size.y, actual, token); });
    }
    ThrowIfCancelled(token);
    if (closing) co_return;
    currentImage = frame;
    detailKey.reset();
    view.SetImage(frame, settings.sizing);
    view.SetMessageVisible(false);
    const std::wstring kb = FormatThousands(static_cast<uint64_t>(std::llround(static_cast<double>(frame->fileSize) / 1024.0)));
    const std::wstring format = frame->format + L" | " + std::to_wstring(frame->width) + L" x " + std::to_wstring(frame->height) +
      L" | " + std::to_wstring(frame->depth) + L"-bit | " + kb + L" KB";
    std::wstring audio = L"Image";
    if (frame->format == L"Heic" || frame->format == L"Heif") {
      audio = frame->toneMapped ? L"HDR primary image rendered to SDR; auxiliary gain maps are not applied."
                                : L"Primary SDR rendition; auxiliary HDR gain maps are not applied on SDR.";
    }
    else if (frame->format == L"Gif" || frame->format == L"Tiff") {
      audio = L"First image/frame; animation and multi-page navigation are not enabled.";
    }
    SetInfo(format, frame->colorDescription, audio);
    SetPlaybackState(slideShow ? L"Slideshow" : L"Image");
    SetPlayGlyph(slideShow);
    size_t index = 0;
    const size_t count = folder ? folder->files.size() : 0;
    if (folder) {
      const auto found = std::find(folder->files.begin(), folder->files.end(), path);
      index = found == folder->files.end() ? 0 : static_cast<size_t>(found - folder->files.begin()) + 1;
    }
    controls.SetTime(std::to_wstring(index) + L" / " + std::to_wstring(count));
    SetPositionEnabled(false);
    SetStatus(frame->toneMapped ? L"HDR image tone-mapped to SDR sRGB" : L"SDR sRGB image");
    QueuePrefetch(path, size);
    EnsureMetadata();
  }
  else {
    view.SetImage(nullptr, settings.sizing);
    view.SetImageVisible(false);
    view.SetVideoVisible(true);
    InitializePlayer();
    if (!player) co_return;
    ThrowIfCancelled(token);
    player->SetVolume(settings.volume);
    player->SetMuted(settings.muted);
    player->Open(path, paused, position);
  }
}

// The decode bound: the view in device pixels, rounded up to 128 so small
// resizes reuse the cached frame.
POINT MainWindow::PreviewSize() const
{
  const RECT bounds = viewBorder;
  const double width = bounds.right - bounds.left;
  const double height = bounds.bottom - bounds.top;
  return { static_cast<LONG>(std::clamp(std::ceil(width / 128) * 128, 256.0, 4096.0)),
    static_cast<LONG>(std::clamp(std::ceil(height / 128) * 128, 256.0, 4096.0)) };
}

void MainWindow::QueuePrefetch(const std::wstring& path, POINT size)
{
  if (!folder) return;
  const std::vector<std::wstring>& files = folder->files;
  const auto found = std::find(files.begin(), files.end(), path);
  if (found == files.end() || found + 1 == files.end()) return;
  const std::wstring next = *(found + 1);
  const std::wstring key = next + L"|" + std::to_wstring(size.x) + L"x" + std::to_wstring(size.y) + L"|" +
    (settings.sizing == ImageSizing::Actual ? L"1" : L"0");
  if (prefetchKey && *prefetchKey == key) return;
  prefetchToken->store(true);
  prefetchToken = NewCancelToken();
  prefetchKey = key;
  StartOperation(Prefetch(next, size.x, size.y, settings.sizing == ImageSizing::Actual, prefetchToken));
}

Task MainWindow::Prefetch(std::wstring path, int width, int height, bool actualSize, CancelToken token)
{
  try {
    ImageLoader* loader = &images;
    co_await Background([loader, path, width, height, actualSize, token] { loader->Load(path, width, height, actualSize, token); });
  }
  catch (const Cancelled&) {
  }
  catch (const AppError& failure) {
    OutputDebugStringW((L"WVista could not prefetch " + path + L": " + failure.Message() + L"\n").c_str());
  }
  catch (const std::exception&) {
  }
}

/*****************************************************************************
 * MainWindow::LoadDetail
 *
 * Zooming past the decoded resolution loads a sharper frame: the image at
 * full size, or scaled to about 24 megapixels when larger, the 1:1 limit.
 *
 *****************************************************************************/
void MainWindow::LoadDetail()
{
  const ImageFrame* shown = view.Image();
  if (!currentPath || !shown || !view.NeedsDetail() || !IsCurrentKind(MediaKind::Image)) return;
  const double pixels = static_cast<double>(shown->width) * shown->height;
  const bool full = pixels <= 24e6;
  const double shrink = full ? 1.0 : std::sqrt(24e6 / pixels);
  const int width = static_cast<int>(std::ceil(shown->width * shrink));
  const int height = static_cast<int>(std::ceil(shown->height * shrink));
  const std::wstring key = *currentPath + L"|" + std::to_wstring(width) + L"x" + std::to_wstring(height);
  if (detailKey == key) return;
  detailKey = key;
  StartOperation(Detail(*currentPath, width, height, full, mediaToken));
}

Task MainWindow::Detail(std::wstring path, int width, int height, bool full, CancelToken token)
{
  try {
    ImageLoader* loader = &images;
    const std::shared_ptr<const ImageFrame> frame = co_await Background([loader, path, width, height, full, token] {
      return loader->Load(path, width, height, full, token);
    });
    if (closing || token->load() || currentPath != path || !view.Zoomed()) co_return;
    view.SetDetail(frame);
  }
  catch (const Cancelled&) {
  }
  catch (const AppError& failure) {
    OutputDebugStringW((L"WVista could not load detail for " + path + L": " + failure.Message() + L"\n").c_str());
  }
  catch (const std::exception&) {
  }
}

void MainWindow::InitializePlayer()
{
  if (player || closing || !IsCurrentKind(MediaKind::Video)) return;
  try {
    player = std::make_unique<MpvPlayer>(view.VideoWindow(), settings.hardwareDecoding);
    player->Command({ "set", "sub-visibility", subtitlesChecked ? "yes" : "no" });
    MpvPlayer* engine = player.get();
    player->onError = [this, engine](const std::wstring& message) {
      const std::wstring failedPath = engine->State().path;
      Async::Post([this, failedPath, message] {
        const bool relevant = IsCurrentKind(MediaKind::Video) && (failedPath.empty() || EqualsIgnoreCase(failedPath, *currentPath));
        if (relevant) ShowError(message);
      });
    };
    player->onInput = [this](const std::wstring& action) { Async::Post([this, action] { HandleInput(action); }); };
  }
  catch (const AppError& failure) {
    player.reset();
    ShowError(L"Video engine initialization failed: " + failure.Message());
  }
}

// ===================== Playback =======================

/*****************************************************************************
 * MainWindow::Poll
 *
 * The 100 ms tick: slideshow timing, mirroring mpv's state into the
 * controls and moving on at the end of a video.
 *
 *****************************************************************************/
void MainWindow::Poll()
{
  if (closing) return;
  UpdateSubtitleControls();
  if (mediaFailed) return;
  const auto now = std::chrono::steady_clock::now();
  if (slideShow && now >= slideDue) {
    slideDue = now + std::chrono::seconds(3);
    Navigate(true, true);
  }
  if (!IsCurrentKind(MediaKind::Video) || !player) return;
  const VideoState state = player->State();
  if (!state.loaded || state.path != *currentPath) return;
  EnsureMetadata();
  view.SetMessageVisible(false);
  SetPlaybackState(state.ended ? L"Finished" : state.paused ? L"Paused" : L"Playing");
  SetPlayGlyph(!(state.paused || state.ended));
  Widget& slider = *controls.position;
  if (!seeking) {
    slider.maximum = std::max(state.duration, 0.1);
    slider.value = std::clamp(state.position, 0.0, slider.maximum);
  }
  slider.enabled = state.duration > 0;
  controls.Invalidate();
  controls.SetTime(MediaFiles::Time(seeking ? slider.value : state.position) + L" / " + MediaFiles::Time(state.duration));
  const std::wstring decoder = state.decoder == L"no" || state.decoder.empty() ? L"software" : state.decoder;
  SetInfo(state.description, state.color + L" -> SDR sRGB / BT.2390 tone mapping", state.audio + L" | Decoder: " + decoder);
  if (state.ended && !eofHandled) {
    eofHandled = true;
    Navigate(true, true);
  }
}

void MainWindow::Navigate(bool next, bool ended)
{
  if (!folder || closing) return;
  const std::optional<std::wstring> target = next ? order.Next(folder->files, currentPath, settings.mode, ended)
                                                  : order.Previous(folder->files, currentPath, settings.mode);
  if (!target) {
    slideShow = false;
    SetPlaybackState(currentImage ? L"Image" : L"Finished");
    SetPlayGlyph(false);
    SetStatus(L"End of folder.");
    return;
  }
  StartOperation(OpenMedia(*target));
}

void MainWindow::Seek(double seconds)
{
  if (!player || !IsCurrentKind(MediaKind::Video) || !player->State().loaded) return;
  eofHandled = false;
  player->Seek(seconds);
}

void MainWindow::PlayPause()
{
  if (!currentPath) return;
  if (IsCurrentKind(MediaKind::Image)) {
    slideShow = !slideShow;
    slideDue = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    SetPlaybackState(slideShow ? L"Slideshow" : L"Image");
    SetPlayGlyph(slideShow);
    return;
  }
  const VideoState state = player ? player->State() : VideoState{};
  if (player && state.loaded) {
    if (state.ended) {
      eofHandled = false;
      player->Seek(0, true);
      player->Command({ "set", "pause", "no" });
    }
    else {
      player->Pause();
    }
    return;
  }
  StartOperation(OpenMedia(*currentPath));
}

void MainWindow::Stop()
{
  CancelSeek();
  slideShow = false;
  mediaToken->store(true);
  if (player) player->Stop();
  if (!currentImage) {
    view.SetVideoVisible(false);
    view.SetMessage(L"Stopped");
    view.SetMessageVisible(true);
  }
  SetPlaybackState(currentImage ? L"Image" : L"Stopped");
  SetPlayGlyph(false);
  controls.position->enabled = false;
  controls.position->value = 0;
  controls.Refresh();
  if (!currentImage) controls.SetTime(L"0:00 / 0:00");
}

void MainWindow::StepFrame(bool backwards)
{
  const bool loaded = player && player->State().loaded;
  if (loaded && IsCurrentKind(MediaKind::Video)) player->FrameStep(backwards);
}

void MainWindow::FinishSeek()
{
  if (!seeking) return;
  seeking = false;
  if (closing) return;
  const bool loaded = player && player->State().loaded;
  if (loaded) {
    eofHandled = false;
    player->Seek(controls.position->value, true);
  }
}

void MainWindow::CancelSeek()
{
  seeking = false;
  if (controls.position->dragging) ReleaseCapture();
}

void MainWindow::MoveVideo(bool backwards)
{
  const bool paused = player && player->State().paused;
  if (paused) StepFrame(backwards);
  else Seek(backwards ? -5 : 5);
}

/*****************************************************************************
 * MainWindow::ClickVideo
 *
 * A click on the video pauses or resumes it. A double-click delivers two
 * clicks before the fullscreen toggle, so the pause state ends where it
 * started. In fullscreen the control overlay follows the pause state: it
 * appears when the click pauses and hides when the click resumes.
 *
 *****************************************************************************/
void MainWindow::ClickVideo()
{
  const VideoState state = player ? player->State() : VideoState{};
  const bool pausing = state.loaded && !state.paused && !state.ended;
  PlayPause();
  if (!fullscreen) return;
  if (pausing) {
    PositionFullscreenControls();
    ShowWindow(overlay, SW_SHOWNOACTIVATE);
  }
  else {
    ShowWindow(overlay, SW_HIDE);
  }
}

void MainWindow::HandleInput(const std::wstring& action)
{
  if (closing) return;
  if (action == L"fullscreen") ToggleFullscreen();
  else if (action == L"escape") {
    if (fullscreen) ExitFullscreen();
  }
  else if (action == L"pause") PlayPause();
  else if (action == L"right") MoveVideo(false);
  else if (action == L"left") MoveVideo(true);
  else if (action == L"next") Navigate(true);
  else if (action == L"previous") Navigate(false);
  else if (action == L"frame-next") StepFrame(false);
  else if (action == L"frame-previous") StepFrame(true);
}

// Choosing a mode, even the current one, also ends a zoom.
void MainWindow::SetSizing(ImageSizing sizing)
{
  if (!IsCurrentKind(MediaKind::Image)) return;
  settings.sizing = sizing;
  StartOperation(OpenMedia(*currentPath));
}

// Shows the sizing mode as a pressed button unless zoomed, the scale beside
// it, and starts a sharper decode when zoomed past the decoded pixels.
void MainWindow::UpdateSizingControls()
{
  const bool image = IsCurrentKind(MediaKind::Image) && view.Image();
  const bool zoomed = view.Zoomed();
  bool changed = false;
  auto set = [&changed](Widget* button, bool active) {
    changed |= button->active != active;
    button->active = active;
  };
  set(controls.autoSize, image && !zoomed && settings.sizing == ImageSizing::Auto);
  set(controls.actualSize, image && !zoomed && settings.sizing == ImageSizing::Actual);
  set(controls.fit, image && !zoomed && settings.sizing == ImageSizing::Fit);
  if (changed) controls.Refresh();
  controls.SetZoomText(image ? std::to_wstring(std::lround(view.DisplayScale() * 100)) + L" %" : L"");
  LoadDetail();
}

void MainWindow::SetVolume(double volume)
{
  settings.volume = std::clamp(volume, 0.0, MaxVolume);
  controls.volume->value = settings.volume;
  if (player) player->SetVolume(settings.volume);
  controls.Refresh();
}

void MainWindow::ToggleMute()
{
  settings.muted = !settings.muted;
  if (player) player->SetMuted(settings.muted);
  controls.mute->glyph = settings.muted ? 0xE74F : 0xE767;
  controls.Refresh();
}

// ===================== Subtitles =======================

void MainWindow::UpdateSubtitleControls()
{
  const bool image = IsCurrentKind(MediaKind::Image);
  const bool sizingChanged = controls.autoSize->enabled != image || controls.actualSize->enabled != image || controls.fit->enabled != image;
  controls.autoSize->enabled = image;
  controls.actualSize->enabled = image;
  controls.fit->enabled = image;
  bool loaded = false;
  if (!mediaFailed && !image && player) {
    const VideoState state = player->State();
    loaded = state.loaded && currentPath && state.path == *currentPath;
  }
  const std::optional<std::wstring> path = loaded ? currentPath : std::nullopt;
  const std::optional<std::wstring> count = loaded ? player->Property("track-list/count") : std::nullopt;
  if (path != subtitlePath || count != subtitleTrackCount) {
    subtitlePath = path;
    subtitleTrackCount = count;
    subtitleTracks = loaded ? player->ReadSubtitleTracks() : std::vector<SubtitleTrack>{};
    if (trackMenuOpen) EndMenu();
  }
  const bool available = loaded && !subtitleTracks.empty();
  const bool visible = available && player->Property("sub-visibility") == L"yes" && player->Property("sid") != L"no";
  if (loaded) subtitlesChecked = visible;
  const std::wstring tooltip = !available ? L"No subtitles available" : visible ? L"Turn subtitles off" : L"Turn subtitles on";
  const Tone tone = visible ? Tone::Accent : Tone::Muted;
  const bool changed = sizingChanged || controls.subtitles->enabled != available || controls.tracks->enabled != available ||
    controls.subtitles->tooltip != tooltip || controls.subtitles->tone != tone;
  if (!changed) return;
  controls.subtitles->enabled = available;
  controls.tracks->enabled = available;
  controls.subtitles->tooltip = tooltip;
  controls.subtitles->tone = tone;
  controls.Refresh();
}

void MainWindow::SetSubtitlesVisible(bool visible)
{
  UpdateSubtitleControls();
  if (!controls.subtitles->enabled || !player) return;
  if (visible && player->Property("sid") == L"no") player->Command({ "set", "sid", std::to_string(subtitleTracks[0].id) });
  subtitlesChecked = visible;
  player->Command({ "set", "sub-visibility", visible ? "yes" : "no" });
}

void MainWindow::ShowTrackMenu()
{
  UpdateSubtitleControls();
  if (!controls.tracks->enabled || !player) return;
  const std::optional<std::wstring> path = currentPath;
  const std::vector<SubtitleTrack> tracks = player->ReadSubtitleTracks();
  HMENU popup = CreatePopupMenu();
  for (size_t i = 0; i < tracks.size(); i++) {
    const SubtitleTrack& track = tracks[i];
    std::wstring title = Trim(track.title).empty() ? L"Subtitle " + std::to_wstring(track.id) : track.title;
    if (!Trim(track.language).empty()) title += L" (" + track.language + L")";
    if (track.external) title += L" [external]";
    const UINT checked = track.selected && subtitlesChecked ? MF_CHECKED : MF_UNCHECKED;
    AppendMenuW(popup, MF_STRING | checked, i + 1, title.c_str());
  }
  const float s = controls.Scale();
  const RectF& r = controls.tracks->rect;
  POINT origin{ static_cast<LONG>(r.left * s), static_cast<LONG>((r.bottom + 1) * s) };
  ClientToScreen(controls.Handle(), &origin);
  trackMenuOpen = true;
  const UINT chosen = Theme::TrackMenu(popup, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN | TPM_LEFTBUTTON, origin.x, origin.y,
    hwnd);
  trackMenuOpen = false;
  DestroyMenu(popup);
  if (chosen == 0 || chosen > tracks.size() || !player) return;
  const bool sameFile = currentPath == path && player->State().loaded;
  if (!sameFile) return;
  player->Command({ "set", "sid", std::to_string(tracks[chosen - 1].id) });
  subtitlesChecked = true;
  player->Command({ "set", "sub-visibility", "yes" });
}

// ===================== Metadata =======================

void MainWindow::ResetMetadata(const std::optional<std::wstring>& path)
{
  std::optional<std::wstring> identity;
  if (path) {
    const std::wstring full = FullPath(*path);
    const std::optional<WIN32_FILE_ATTRIBUTE_DATA> data = FileData(full);
    identity = full;
    if (data) {
      const uint64_t ticks = (static_cast<uint64_t>(data->ftLastWriteTime.dwHighDateTime) << 32) | data->ftLastWriteTime.dwLowDateTime;
      *identity += L"|" + std::to_wstring(FileSize(*data)) + L"|" + std::to_wstring(ticks);
    }
    if (identity == metadataIdentity) return;
  }
  metadataToken->store(true);
  metadataToken = NewCancelToken();
  metadataIdentity = identity;
  metadataPath.reset();
  controls.grid.SetRows({});
  controls.SetMetadataStatus(L"Open a file to read its metadata.");
}

void MainWindow::EnsureMetadata()
{
  if (!controls.expander->active || !currentPath || metadataPath == currentPath || closing) return;
  const bool videoLoaded = player && player->State().loaded;
  if (IsCurrentKind(MediaKind::Video) && !videoLoaded) {
    controls.SetMetadataStatus(L"Metadata is available after the video has loaded.");
    return;
  }
  metadataPath = currentPath;
  StartOperation(LoadMetadata(*currentPath, metadataToken));
}

Task MainWindow::LoadMetadata(std::wstring path, CancelToken token)
{
  controls.SetMetadataStatus(L"Reading metadata...");
  try {
    std::vector<MediaDetail> details;
    if (IsKind(path, MediaKind::Image)) details = co_await Background([path, token] { return Magick::ReadMetadata(path, token); });
    else details = player->ReadMetadata();
    ThrowIfCancelled(token);
    if (closing || currentPath != path) co_return;
    const std::wstring full = FullPath(path);
    const std::optional<WIN32_FILE_ATTRIBUTE_DATA> data = FileData(full);
    if (!data) throw AppError(L"Could not find file '" + full + L"'.");
    std::vector<MediaDetail> rows{
      { L"File / Path", full },
      { L"File / Size", FormatThousands(FileSize(*data)) + L" bytes" },
      { L"File / Modified", LocalTime(data->ftLastWriteTime) },
    };
    rows.insert(rows.end(), details.begin(), details.end());
    controls.grid.SetRows(std::move(rows));
    controls.SetMetadataStatus(FormatThousands(details.size()) + L" metadata fields. Values can be selected and copied.");
    if (fullscreen) PositionFullscreenControls();
  }
  catch (const Cancelled&) {
  }
  catch (const AppError& failure) {
    if (!token->load() && !closing && currentPath == path) controls.SetMetadataStatus(L"Could not read metadata: " + failure.Message());
  }
}

} // namespace wvista
