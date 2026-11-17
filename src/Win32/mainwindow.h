/************************************************************************
 *
 *  WVista - Main window
 *
 *  FILE:      mainwindow.h
 *
 *  PURPOSE:   The viewer window: menu bar, folder panel, divider, view,
 *             playback controls and status bar, plus every behaviour of
 *             1.x's MainWindow partial classes - folder browsing with tabs
 *             and per-folder memory, image decoding and prefetch, libmpv
 *             playback, subtitles, metadata, fullscreen and the separate
 *             image/video window placements.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#pragma once

#include "async.h"
#include "controlspanel.h"
#include "folderpanel.h"
#include "imageloader.h"
#include "menubar.h"
#include "models.h"
#include "mpvplayer.h"
#include "product.h"
#include "viewpanel.h"

#include <chrono>
#include <memory>
#include <optional>
#include <set>
#include <string>

namespace wvista {

class StatusBar;

class MainWindow {
public:
  MainWindow(SettingsStore& store, ViewerSettings& settings, std::optional<std::wstring> initialPath);
  ~MainWindow();
  MainWindow(const MainWindow&) = delete;
  MainWindow& operator=(const MainWindow&) = delete;
  // Creates and shows the window; throws AppError.
  void Create();
  HWND Handle() const { return hwnd; }
  // Window-wide keys and Alt menu access; true when the message was consumed.
  bool PreTranslate(MSG& message);

private:
  static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
  static LRESULT CALLBACK OverlayProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
  LRESULT Dispatch(UINT message, WPARAM wParam, LPARAM lParam);
  void Wire();

  // ===== Layout =====
  float Scale() const;
  int Px(float dip) const;
  void Layout();
  float FolderWidth(float panelsWidth) const;
  void PaintBackground();
  void DragDivider(int x);

  // ===== Operations =====
  void StartOperation(Task task);
  Task Guard(Task inner);
  void ShowError(const std::wstring& message);
  void FinishCloseIfReady();
  Task OpenPath(std::wstring path, bool restore = false);
  Task Browse(std::wstring path, MediaKind kind, bool autoSelect = true, std::optional<std::wstring> fromChild = {},
    std::optional<int> tab = {});
  Task ResumeFolder();
  Task OpenMedia(std::wstring path, bool paused = false, double position = 0);
  Task Prefetch(std::wstring path, int width, int height, bool actualSize, CancelToken token);
  void LoadDetail();
  Task Detail(std::wstring path, int width, int height, bool full, CancelToken token);
  Task LoadMetadata(std::wstring path, CancelToken token);
  Task SwitchTab(int index);
  void SelectFolderEntry(const std::wstring& path, bool directory);
  void RememberCurrent();
  void UpdateTabs();
  void RefreshBindings();
  void SetStatus(const std::wstring& text);
  void SetSummary(const std::wstring& text);
  void SetPlaybackState(const std::wstring& state);
  void SetInfo(const std::wstring& format, const std::wstring& color, const std::wstring& audio);
  void SetPlayGlyph(bool playing);
  void SetPositionEnabled(bool enabled);
  POINT PreviewSize() const;
  void QueuePrefetch(const std::wstring& path, POINT size);
  void InitializePlayer();
  bool IsCurrentKind(MediaKind kind) const;

  // ===== Playback =====
  void Poll();
  void Navigate(bool next, bool ended = false);
  void Seek(double seconds);
  void PlayPause();
  void Stop();
  void StepFrame(bool backwards);
  void FinishSeek();
  void CancelSeek();
  void MoveVideo(bool backwards);
  void ClickVideo();
  void HandleInput(const std::wstring& action);
  void SetSizing(ImageSizing sizing);
  void UpdateSizingControls();
  void SetVolume(double volume);
  void ToggleMute();
  void ShowModeMenu();
  bool HandleKey(UINT key);

  // ===== Subtitles =====
  void UpdateSubtitleControls();
  void SetSubtitlesVisible(bool visible);
  void ShowTrackMenu();
  void LoadSubtitles();

  // ===== Metadata =====
  void ResetMetadata(const std::optional<std::wstring>& path = {});
  void EnsureMetadata();

  // ===== Window =====
  void RememberWindowPlacement();
  void RestoreWindowPlacement();
  void EnterFullscreen();
  void ExitFullscreen();
  void PositionFullscreenControls();
  void ToggleFullscreenControls();
  void ToggleFullscreen();
  void ToggleInfo();
  void UpdateInfoVisibility();
  void Close();
  void ApplyTheme();

  // ===== Commands =====
  HMENU BuildMenu(int index);
  void Command(UINT id);
  void OpenFile();
  void OpenFolder();
  void NewWindow();
  void ShowInExplorer();
  void RegisterAssociations();
  void DetectFormats();
  void Refresh();
  void EnterFolder(const FolderEntry& entry);
  void FolderSelectionChanged();
  void FolderActivated();

  const Product& product = Product::Current();
  SettingsStore& store;
  ViewerSettings& settings;
  std::optional<std::wstring> initialPath;
  HWND hwnd = nullptr;
  HWND overlay = nullptr;
  MenuBar menu;
  FolderPanel folders;
  ViewPanel view;
  ControlsPanel controls;
  std::unique_ptr<StatusBar> status;
  ImageLoader images;
  NavigationOrder order;
  std::unique_ptr<MpvPlayer> player;
  CancelToken folderToken = NewCancelToken();
  CancelToken mediaToken = NewCancelToken();
  CancelToken prefetchToken = NewCancelToken();
  CancelToken metadataToken = NewCancelToken();
  std::optional<std::wstring> prefetchKey;
  // The sharper frame requested for the current zoom, so it loads once.
  std::optional<std::wstring> detailKey;
  std::optional<FolderView> folder;
  std::shared_ptr<const ImageFrame> currentImage;
  std::optional<std::wstring> currentPath;
  std::wstring statusText = L"Ready";
  std::wstring playbackState = L"Stopped";
  bool seeking = false;
  bool closing = false;
  bool eofHandled = false;
  bool slideShow = false;
  std::chrono::steady_clock::time_point slideDue;
  bool mediaFailed = false;
  int liveOperations = 0;
  double sidebarWidth = 245;
  bool draggingDivider = false;
  float dividerGrab = 0;
  bool altAlone = false;

  // Subtitles
  bool subtitlesChecked = true;
  std::vector<SubtitleTrack> subtitleTracks;
  std::optional<std::wstring> subtitlePath;
  std::optional<std::wstring> subtitleTrackCount;
  bool trackMenuOpen = false;

  // Metadata
  std::optional<std::wstring> metadataPath;
  std::optional<std::wstring> metadataIdentity;

  // Window
  MediaKind windowKind = MediaKind::Image;
  std::set<MediaKind> changedWindows;
  bool fullscreen = false;
  bool startMaximized = true;
  WINDOWPLACEMENT previousPlacement{ sizeof(WINDOWPLACEMENT) };
  RECT viewBorder{};       // the view including its border, client pixels
  RECT divider{};
  int borderPixels = 1;
  POINT lastViewSize{};
};

} // namespace wvista
