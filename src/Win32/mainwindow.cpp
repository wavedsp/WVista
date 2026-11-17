/************************************************************************
 *
 *  WVista - Main window
 *
 *  FILE:      mainwindow.cpp
 *
 *  PURPOSE:   Window creation, layout, the divider, menus and commands,
 *             keyboard shortcuts, fullscreen with its controls overlay,
 *             the per-kind window placements and closing. Media logic is
 *             in mainmedia.cpp.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *             2026.11 Repaint after a lost Direct2D device (lock, sleep)
 *
 ************************************************************************/

#include "mainwindow.h"

#include "about.h"
#include "associations.h"
#include "formatprobe.h"
#include "resource.h"

#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <windowsx.h>
#include <wtsapi32.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>

namespace wvista {

using Microsoft::WRL::ComPtr;

namespace {

const wchar_t* const WindowClass = L"WVistaMainWindow";
const wchar_t* const OverlayClass = L"WVistaFullscreenControls";
constexpr UINT_PTR PollTimer = 1;
constexpr UINT_PTR ResizeTimer = 2;
constexpr float MinWidth = 900;
constexpr float MinHeight = 550;
constexpr float MainMargin = 8;
constexpr float StatusHeight = 32;
constexpr float DividerWidth = 7;
constexpr float ControlsGap = 7;

// Direct2D surfaces can be lost while the session is locked, asleep or the
// display changes; an idle window would otherwise never paint again and
// keep showing whatever was left in them.
void RepaintTree(HWND window)
{
  if (window) RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

enum CommandId : UINT {
  OpenFileCommand = 100,
  OpenFolderCommand,
  NewWindowCommand,
  ExplorerCommand,
  AssociationsCommand,
  ExitCommand,
  FullscreenCommand,
  AutoSizeCommand,
  FitCommand,
  ActualSizeCommand,
  ZoomInCommand,
  ZoomOutCommand,
  InfoCommand,
  RefreshCommand,
  PlayPauseCommand,
  StopCommand,
  PreviousCommand,
  NextCommand,
  FrameNextCommand,
  FramePreviousCommand,
  LoadSubtitlesCommand,
  ShowSubtitlesCommand,
  ThemeSystemCommand,
  ThemeLightCommand,
  ThemeDarkCommand,
  AccentBlueCommand,
  AccentGreenCommand,
  AccentPurpleCommand,
  AccentGreyCommand,
  HardwareCommand,
  DetectFormatsCommand,
  AboutCommand,
  HelpCommand,
};

const wchar_t* const ModeNames[] = { L"One file only", L"In order", L"List loop", L"Shuffle", L"Random", L"One file loop" };

std::wstring ExecutablePath()
{
  return CombinePath(ExecutableDirectory(), Product::Current().executable);
}

/*****************************************************************************
 * PickPath
 *
 * The common item dialog for files and folders; nullopt when cancelled.
 *
 *****************************************************************************/
std::optional<std::wstring> PickPath(HWND owner, const wchar_t* title, const std::vector<COMDLG_FILTERSPEC>& filters,
  const std::wstring& folder, bool pickFolder)
{
  ComPtr<IFileOpenDialog> dialog;
  const HRESULT created = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog));
  if (FAILED(created)) throw AppError(L"The file dialog could not be opened: " + SystemMessage(static_cast<DWORD>(created)));
  FILEOPENDIALOGOPTIONS options = 0;
  dialog->GetOptions(&options);
  options |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | (pickFolder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST);
  dialog->SetOptions(options);
  dialog->SetTitle(title);
  if (!filters.empty()) dialog->SetFileTypes(static_cast<UINT>(filters.size()), filters.data());
  if (!folder.empty()) {
    ComPtr<IShellItem> start;
    const HRESULT found = SHCreateItemFromParsingName(folder.c_str(), nullptr, IID_PPV_ARGS(&start));
    if (SUCCEEDED(found)) dialog->SetFolder(start.Get());
  }
  const HRESULT shown = dialog->Show(owner);
  if (FAILED(shown)) return std::nullopt;
  ComPtr<IShellItem> item;
  const HRESULT result = dialog->GetResult(&item);
  if (FAILED(result)) return std::nullopt;
  wchar_t* path = nullptr;
  const HRESULT named = item->GetDisplayName(SIGDN_FILESYSPATH, &path);
  if (FAILED(named) || !path) return std::nullopt;
  std::wstring chosen = path;
  CoTaskMemFree(path);
  return chosen;
}

// Converts between screen and workspace coordinates (WINDOWPLACEMENT uses
// the latter, which differ when the taskbar is on the left or top).
POINT WorkspaceOffset(const RECT& rect)
{
  MONITORINFO info{ sizeof(info) };
  GetMonitorInfoW(MonitorFromRect(&rect, MONITOR_DEFAULTTONEAREST), &info);
  return { info.rcWork.left - info.rcMonitor.left, info.rcWork.top - info.rcMonitor.top };
}

} // namespace

// ===================== Status bar =======================

// WPF's StatusBar uses SystemFonts.StatusFontSize (9 pt).
static TextStyle StatusText()
{
  TextStyle style;
  style.size = 12;
  return style;
}

class StatusBar : public Panel {
public:
  HWND Create(HWND parent)
  {
    Panel::Create(parent);
    region = &Add(WidgetType::Region);
    return hwnd;
  }
  void SetText(const std::wstring& value)
  {
    if (value == text) return;
    text = value;
    region->tooltip = value;
    RefreshTooltip();
    Invalidate();
  }
  void SetSummary(const std::wstring& value)
  {
    if (value == summary) return;
    summary = value;
    OnLayout();
    Invalidate();
  }

protected:
  // StatusBar Padding 8,3 plus each item's padding; the separator sits between the two items.
  void OnLayout() override
  {
    const float summaryWidth = summary.empty() ? 0 : Gfx::Measure(summary, StatusText()).width;
    summaryRect = { width - 13 - summaryWidth, 0, width - 13, height };
    separator = summaryRect.left - 17;
    region->rect = { 13, 0, std::max(13.0f, separator - 8), height };
  }
  void OnPaint(Canvas& c) override
  {
    const Palette& p = Theme::Current();
    c.Clear(p.headerBackground);
    c.Text(text, region->rect, StatusText(), p.text);
    c.Text(summary, summaryRect, StatusText(), p.text);
    c.Fill(c.Snap(RectF{ separator, 5, separator + 1, height - 5 }), p.panelBorder);
  }

private:
  std::wstring text = L"Ready";
  std::wstring summary;
  RectF summaryRect;
  float separator = 0;
  Widget* region = nullptr;
};

// ===================== Creation =======================

MainWindow::MainWindow(SettingsStore& settingsStore, ViewerSettings& viewerSettings, std::optional<std::wstring> path)
  : store(settingsStore), settings(viewerSettings), initialPath(std::move(path)), status(std::make_unique<StatusBar>())
{
}

MainWindow::~MainWindow()
{
  player.reset();
  if (overlay) DestroyWindow(overlay);
}

void MainWindow::Create()
{
  const HINSTANCE instance = GetModuleHandleW(nullptr);
  WNDCLASSEXW windowClass{ sizeof(windowClass) };
  windowClass.lpfnWndProc = &Procedure;
  windowClass.hInstance = instance;
  windowClass.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_WVISTA));
  windowClass.hIconSm = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(IDI_WVISTA), IMAGE_ICON,
    GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
  windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  windowClass.lpszClassName = WindowClass;
  RegisterClassExW(&windowClass);
  WNDCLASSEXW overlayClass{ sizeof(overlayClass) };
  overlayClass.lpfnWndProc = &OverlayProcedure;
  overlayClass.hInstance = instance;
  overlayClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  overlayClass.lpszClassName = OverlayClass;
  RegisterClassExW(&overlayClass);

  const std::wstring kindSource = initialPath ? *initialPath : settings.lastFile.value_or(L"");
  windowKind = product.Accept(MediaFiles::GetKind(kindSource).value_or(settings.kind));
  sidebarWidth = settings.sidebarWidth;
  hwnd = CreateWindowExW(WS_EX_ACCEPTFILES, WindowClass, product.name, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT,
    CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, nullptr, nullptr, instance, this);
  if (!hwnd) throw AppError(L"The main window could not be created: " + SystemMessage(GetLastError()));
  Theme::StyleWindow(hwnd);
  WTSRegisterSessionNotification(hwnd, NOTIFY_FOR_THIS_SESSION);
  Async::SetDispatchWindow(hwnd);
  menu.Create(hwnd, { L"&File", L"&View", L"&Playback", L"&Options", L"&Help" });
  folders.Create(hwnd, product.BothKinds());
  view.Create(hwnd);
  if (!product.BothKinds()) {
    view.SetMessage(product.images ? L"Open an image or folder.\nDrop a file here, or press Ctrl+O."
                                   : L"Open a video or folder.\nDrop a file here, or press Ctrl+O.");
  }
  controls.Create(hwnd, product.images, product.videos);
  status->Create(hwnd);
  overlay = CreateWindowExW(WS_EX_TOOLWINDOW, OverlayClass, L"", WS_POPUP | WS_CLIPCHILDREN, 0, 0, 0, 0, hwnd, nullptr, instance, this);
  Wire();

  controls.volume->value = settings.volume;
  controls.mute->glyph = settings.muted ? 0xE74F : 0xE767;
  controls.mode->text = ModeNames[static_cast<int>(settings.mode)];
  UpdateInfoVisibility();
  RestoreWindowPlacement();
  ShowWindow(hwnd, startMaximized ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL);
  SetTimer(hwnd, PollTimer, 100, nullptr);

  // 1.x Window_Loaded: the initial path, or the active tab of the last kind resuming its remembered file.
  UpdateTabs();
  if (initialPath) {
    StartOperation(OpenPath(*initialPath));
  }
  else {
    const MediaKind kind = settings.kind;
    StartOperation(Browse(FolderTabs::Folder(settings, kind, FolderTabs::Active(settings, kind)), kind));
  }
  SetFocus(folders.list.Handle());
}

/*****************************************************************************
 * MainWindow::Wire
 *
 * Connects the painted controls to their 1.x click handlers.
 *
 *****************************************************************************/
void MainWindow::Wire()
{
  menu.onBuild = [this](int index) { return BuildMenu(index); };
  menu.onCommand = [this](UINT id) { Command(id); };
  folders.onOpenFolder = [this] { OpenFolder(); };
  folders.onKind = [this](MediaKind kind) {
    const bool current = folder && folder->kind == kind;
    if (!current) StartOperation(Browse(FolderTabs::Folder(settings, kind, FolderTabs::Active(settings, kind)), kind));
  };
  folders.onTab = [this](int index) { StartOperation(SwitchTab(index)); };
  folders.list.onSelectionChanged = [this] { FolderSelectionChanged(); };
  folders.list.onActivate = [this] { FolderActivated(); };
  folders.list.onContextMenu = [this](POINT screen) {
    HMENU popup = CreatePopupMenu();
    AppendMenuW(popup, MF_STRING, ExplorerCommand, L"Show in &Explorer");
    const UINT chosen = Theme::TrackMenu(popup, TPM_RETURNCMD | TPM_RIGHTBUTTON, screen.x, screen.y, hwnd);
    DestroyMenu(popup);
    if (chosen == ExplorerCommand) ShowInExplorer();
  };
  view.onImageClick = [this](int clicks) {
    if (clicks == 2) ToggleFullscreen();
    else ToggleFullscreenControls();
  };
  view.onVideoClick = [this](int clicks) {
    ClickVideo();
    if (clicks == 2) ToggleFullscreen();
  };
  view.onVideoRightClick = [this] { PlayPause(); };
  controls.onLayoutChanged = [this] {
    if (fullscreen) PositionFullscreenControls();
    else Layout();
  };
  controls.info->onClick = [this] { ToggleInfo(); };
  controls.expander->onClick = [this] {
    controls.SetMetadataExpanded(!controls.expander->active);
    if (controls.expander->active) EnsureMetadata();
  };
  controls.previous->onClick = [this] { Navigate(false); };
  controls.back->onClick = [this] { Seek(-5); };
  controls.stop->onClick = [this] { Stop(); };
  controls.play->onClick = [this] { PlayPause(); };
  controls.forward->onClick = [this] { Seek(5); };
  controls.next->onClick = [this] { Navigate(true); };
  view.onScaleChanged = [this] { UpdateSizingControls(); };
  controls.autoSize->onClick = [this] { SetSizing(ImageSizing::Auto); };
  controls.actualSize->onClick = [this] { SetSizing(ImageSizing::Actual); };
  controls.fit->onClick = [this] { SetSizing(ImageSizing::Fit); };
  controls.subtitles->onClick = [this] {
    UpdateSubtitleControls();
    SetSubtitlesVisible(!subtitlesChecked);
  };
  controls.tracks->onClick = [this] { ShowTrackMenu(); };
  controls.mute->onClick = [this] { ToggleMute(); };
  controls.volume->onChange = [this](double value) { SetVolume(value); };
  controls.volume->onWheel = [this](int delta) { SetVolume(controls.volume->value + delta); };
  controls.mode->onClick = [this] { ShowModeMenu(); };
  controls.fullscreen->onClick = [this] { ToggleFullscreen(); };
  controls.position->onChange = [this](double) {
    seeking = true;
    controls.SetTime(MediaFiles::Time(controls.position->value) + L" / " + MediaFiles::Time(controls.position->maximum));
  };
  controls.position->onRelease = [this] { FinishSeek(); };
}

// ===================== Layout =======================

float MainWindow::Scale() const
{
  return GetDpiForWindow(hwnd) / 96.0f;
}

int MainWindow::Px(float dip) const
{
  return static_cast<int>(std::lround(dip * Scale()));
}

// 1.x: MinWidth 170, MaxWidth = clamp(MainPanels width - 617, 170, 480).
float MainWindow::FolderWidth(float panelsWidth) const
{
  const float maximum = std::clamp(panelsWidth - 617, 170.0f, 480.0f);
  return std::clamp(static_cast<float>(sidebarWidth), 170.0f, maximum);
}

/*****************************************************************************
 * MainWindow::Layout
 *
 * MainWindow.xaml's DockPanel: menu on top, status bar at the bottom and
 * the three-column grid between with an 8 DIP margin; the right column
 * stacks the bordered view over the controls (7 DIPs apart).
 *
 *****************************************************************************/
void MainWindow::Layout()
{
  RECT client{};
  GetClientRect(hwnd, &client);
  if (client.right <= 0 || client.bottom <= 0) return;
  const float s = Scale();
  borderPixels = std::max(1, static_cast<int>(std::lround(s)));
  if (fullscreen) {
    viewBorder = client;
    divider = {};
    view.Place(0, 0, client.right, client.bottom);
    PositionFullscreenControls();
  }
  else {
    const float w = client.right / s;
    const float h = client.bottom / s;
    const int menuBottom = Px(MenuBar::BarHeight);
    const int statusTop = Px(h - StatusHeight);
    menu.Place(0, 0, client.right, menuBottom);
    status->Place(0, statusTop, client.right, client.bottom - statusTop);
    const float left = MainMargin;
    const float top = MenuBar::BarHeight + MainMargin;
    const float right = w - MainMargin;
    const float bottom = h - StatusHeight - MainMargin;
    const float folderWidth = FolderWidth(right - left);
    folders.Place(Px(left), Px(top), Px(left + folderWidth) - Px(left), Px(bottom) - Px(top));
    divider = { Px(left + folderWidth), Px(top), Px(left + folderWidth + DividerWidth), Px(bottom) };
    const float columnLeft = left + folderWidth + DividerWidth;
    const float controlsHeight = controls.DesiredHeight(right - columnLeft);
    const float controlsTop = bottom - controlsHeight;
    controls.Place(Px(columnLeft), Px(controlsTop), Px(right) - Px(columnLeft), Px(bottom) - Px(controlsTop));
    viewBorder = { Px(columnLeft), Px(top), Px(right), Px(controlsTop - ControlsGap) };
    view.Place(viewBorder.left + borderPixels, viewBorder.top + borderPixels, viewBorder.right - viewBorder.left - 2 * borderPixels,
      viewBorder.bottom - viewBorder.top - 2 * borderPixels);
  }
  InvalidateRect(hwnd, nullptr, FALSE);
  const POINT size{ viewBorder.right - viewBorder.left, viewBorder.bottom - viewBorder.top };
  const bool resized = size.x != lastViewSize.x || size.y != lastViewSize.y;
  lastViewSize = size;
  if (resized && currentImage && settings.sizing != ImageSizing::Actual && !view.Zoomed()) SetTimer(hwnd, ResizeTimer, 250, nullptr);
}

void MainWindow::PaintBackground()
{
  PAINTSTRUCT ps;
  const HDC dc = BeginPaint(hwnd, &ps);
  const Palette& p = Theme::Current();
  const HBRUSH background = CreateSolidBrush(p.windowBackground.ToColorRef());
  FillRect(dc, &ps.rcPaint, background);
  DeleteObject(background);
  if (!fullscreen) {
    const HBRUSH border = CreateSolidBrush(p.panelBorder.ToColorRef());
    const RECT& r = viewBorder;
    const int b = borderPixels;
    const RECT edges[4] = { { r.left, r.top, r.right, r.top + b }, { r.left, r.bottom - b, r.right, r.bottom },
      { r.left, r.top, r.left + b, r.bottom }, { r.right - b, r.top, r.right, r.bottom } };
    for (const RECT& edge : edges) FillRect(dc, &edge, border);
    DeleteObject(border);
  }
  EndPaint(hwnd, &ps);
}

void MainWindow::DragDivider(int x)
{
  const float s = Scale();
  RECT client{};
  GetClientRect(hwnd, &client);
  const float panelsWidth = client.right / s - 2 * MainMargin;
  sidebarWidth = x / s - dividerGrab - MainMargin;
  sidebarWidth = FolderWidth(panelsWidth);
  Layout();
}

void MainWindow::SetStatus(const std::wstring& text)
{
  statusText = text;
  status->SetText(text);
}

void MainWindow::SetSummary(const std::wstring& text)
{
  status->SetSummary(text);
}

// ===================== Window procedure =======================

LRESULT CALLBACK MainWindow::Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
  if (message == WM_NCCREATE) {
    const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
    SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    reinterpret_cast<MainWindow*>(create->lpCreateParams)->hwnd = window;
  }
  auto* self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
  if (!self) return DefWindowProcW(window, message, wParam, lParam);
  return self->Dispatch(message, wParam, lParam);
}

LRESULT CALLBACK MainWindow::OverlayProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
  switch (message) {
  case WM_ERASEBKGND:
    return 1;
  case WM_MOUSEACTIVATE:
    // Clicking the controls must not take activation (and keyboard focus) from the fullscreen window.
    return MA_NOACTIVATE;
  }
  return DefWindowProcW(window, message, wParam, lParam);
}

LRESULT MainWindow::Dispatch(UINT message, WPARAM wParam, LPARAM lParam)
{
  switch (message) {
  case Async::RunMessage:
    Async::Run(lParam);
    return 0;
  case WM_SIZE:
    Layout();
    return 0;
  case WM_ERASEBKGND:
    return 1;
  case WM_PAINT:
    PaintBackground();
    return 0;
  case WM_GETMINMAXINFO: {
    auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
    const UINT dpi = GetDpiForWindow(hwnd);
    RECT frame{ 0, 0, MulDiv(static_cast<int>(MinWidth), static_cast<int>(dpi), 96), MulDiv(static_cast<int>(MinHeight), static_cast<int>(dpi), 96) };
    // WPF's MinWidth/MinHeight include the frame, as does ptMinTrackSize.
    info->ptMinTrackSize = { frame.right, frame.bottom };
    return 0;
  }
  case WM_DPICHANGED: {
    const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
    SetWindowPos(hwnd, nullptr, suggested->left, suggested->top, suggested->right - suggested->left,
      suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
    Layout();
    return 0;
  }
  case WM_SETCURSOR: {
    POINT point{};
    GetCursorPos(&point);
    ScreenToClient(hwnd, &point);
    const bool overDivider = LOWORD(lParam) == HTCLIENT && PtInRect(&divider, point);
    if (overDivider || draggingDivider) {
      SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
      return TRUE;
    }
    break;
  }
  case WM_LBUTTONDOWN: {
    const POINT point{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
    if (!PtInRect(&divider, point)) break;
    draggingDivider = true;
    dividerGrab = (point.x - divider.left) / Scale();
    SetCapture(hwnd);
    return 0;
  }
  case WM_MOUSEMOVE:
    if (draggingDivider) DragDivider(GET_X_LPARAM(lParam));
    return 0;
  case WM_LBUTTONUP:
    if (draggingDivider) ReleaseCapture();
    return 0;
  case WM_CAPTURECHANGED:
    draggingDivider = false;
    return 0;
  case WM_TIMER:
    if (wParam == PollTimer) Poll();
    if (wParam == ResizeTimer) {
      KillTimer(hwnd, ResizeTimer);
      if (currentPath && currentImage && settings.sizing != ImageSizing::Actual && !view.Zoomed()) StartOperation(OpenMedia(*currentPath));
    }
    return 0;
  case WM_DROPFILES: {
    const HDROP drop = reinterpret_cast<HDROP>(wParam);
    const UINT length = DragQueryFileW(drop, 0, nullptr, 0);
    std::wstring path(length, L'\0');
    const UINT copied = length > 0 ? DragQueryFileW(drop, 0, path.data(), length + 1) : 0;
    DragFinish(drop);
    if (copied > 0) StartOperation(OpenPath(path));
    return 0;
  }
  case WM_SETTINGCHANGE: {
    const bool colours = lParam && lstrcmpiW(reinterpret_cast<const wchar_t*>(lParam), L"ImmersiveColorSet") == 0;
    if (colours && settings.theme == AppTheme::System) ApplyTheme();
    break;
  }
  case WM_INITMENU:
    // The title-bar system menu opens through DefWindowProc, not Theme::TrackMenu.
    Theme::ReassertMenuMode();
    break;
  case WM_ACTIVATE:
    if (LOWORD(wParam) == WA_INACTIVE && fullscreen && IsWindowVisible(overlay)) {
      const HWND other = reinterpret_cast<HWND>(lParam);
      // Popup menus and dialogs owned by the controls keep the overlay open.
      const bool ours = other && GetAncestor(other, GA_ROOTOWNER) == hwnd;
      if (!ours) ShowWindow(overlay, SW_HIDE);
    }
    break;
  case WM_WTSSESSION_CHANGE:
    if (wParam == WTS_SESSION_UNLOCK || wParam == WTS_CONSOLE_CONNECT || wParam == WTS_REMOTE_CONNECT) {
      RepaintTree(hwnd);
      RepaintTree(overlay);
    }
    return 0;
  case WM_DISPLAYCHANGE:
    RepaintTree(hwnd);
    RepaintTree(overlay);
    break;
  case WM_POWERBROADCAST:
    if (wParam == PBT_APMRESUMEAUTOMATIC) {
      RepaintTree(hwnd);
      RepaintTree(overlay);
    }
    break;
  case WM_CLOSE:
    Close();
    return 0;
  case WM_DESTROY:
    WTSUnRegisterSessionNotification(hwnd);
    KillTimer(hwnd, PollTimer);
    KillTimer(hwnd, ResizeTimer);
    Async::SetDispatchWindow(nullptr);
    PostQuitMessage(0);
    return 0;
  }
  return DefWindowProcW(hwnd, message, wParam, lParam);
}

// ===================== Keyboard =======================

/*****************************************************************************
 * MainWindow::PreTranslate
 *
 * Runs before TranslateMessage for every message of this window, its
 * children and the fullscreen overlay, so shortcuts work whichever painted
 * control has focus (1.x handled them on the window and PreviewKeyDown).
 * Alt alone and F10 enter the menu bar's keyboard mode; Alt+letter opens
 * a menu by its access key.
 *
 *****************************************************************************/
bool MainWindow::PreTranslate(MSG& message)
{
  const bool key = message.message >= WM_KEYFIRST && message.message <= WM_KEYLAST;
  if (!key || !hwnd || closing) return false;
  const HWND root = GetAncestor(message.hwnd, GA_ROOT);
  if (root != hwnd && root != overlay) return false;
  const bool menuKeyboard = menu.KeyboardMode() && GetFocus() == menu.Handle();
  const UINT vk = static_cast<UINT>(message.wParam);
  switch (message.message) {
  case WM_SYSKEYDOWN:
    if (vk == VK_MENU) {
      const bool repeat = (message.lParam & (1 << 30)) != 0;
      if (!repeat) altAlone = true;
      return true;
    }
    altAlone = false;
    if (vk == VK_F10 && !fullscreen) {
      menu.EnterKeyboardMode();
      return true;
    }
    return false;
  case WM_SYSKEYUP:
    if (vk == VK_MENU || vk == VK_F10) {
      const bool toggle = vk == VK_MENU && altAlone && !fullscreen;
      altAlone = false;
      if (toggle && menuKeyboard) SendMessageW(menu.Handle(), WM_KEYDOWN, VK_ESCAPE, 0);
      else if (toggle) menu.EnterKeyboardMode();
      return true;
    }
    return false;
  case WM_SYSCHAR: {
    if (message.wParam == L' ' || fullscreen) return false;
    const bool opened = menu.OpenByMnemonic(static_cast<wchar_t>(message.wParam));
    return opened;
  }
  case WM_KEYDOWN:
    altAlone = false;
    if (menuKeyboard) return false;
    return HandleKey(vk);
  }
  return false;
}

bool MainWindow::HandleKey(UINT key)
{
  if (key == VK_ESCAPE && fullscreen) {
    ExitFullscreen();
    return true;
  }
  if (key == VK_F11) {
    ToggleFullscreen();
    return true;
  }
  if (key == VK_F1 && !fullscreen) {
    ShowHelpTopics(hwnd);
    return true;
  }
  const bool control = GetKeyState(VK_CONTROL) < 0;
  const bool shift = GetKeyState(VK_SHIFT) < 0;
  if (control && key == 'O') {
    if (shift) OpenFolder();
    else OpenFile();
  }
  else if (control && key == 'N') NewWindow();
  else if (control && settings.kind == MediaKind::Image && key >= VK_LEFT && key <= VK_DOWN) {
    // Like A/D/W/S; plain Left/Right already change the picture.
    if (view.Pannable()) view.Pan(key == VK_LEFT ? -1 : key == VK_RIGHT ? 1 : 0, key == VK_UP ? -1 : key == VK_DOWN ? 1 : 0);
  }
  else if (key == VK_RIGHT) {
    if (control || settings.kind == MediaKind::Image) Navigate(true);
    else MoveVideo(false);
  }
  else if (key == VK_LEFT) {
    if (control || settings.kind == MediaKind::Image) Navigate(false);
    else MoveVideo(true);
  }
  else if (key == VK_SPACE) PlayPause();
  else if (key == 'I') ToggleInfo();
  // Both Enter keys send VK_RETURN whatever the Num Lock state, unlike the keypad 0.
  else if (control && (key == VK_RETURN || key == '0' || key == VK_NUMPAD0)) SetSizing(ImageSizing::Auto);
  else if (control && (key == VK_OEM_PLUS || key == VK_ADD)) view.ZoomBy(1.25);
  else if (control && (key == VK_OEM_MINUS || key == VK_SUBTRACT)) view.ZoomBy(1 / 1.25);
  else if (key == '0' || key == VK_NUMPAD0) SetSizing(ImageSizing::Fit);
  else if (key == '1' || key == VK_NUMPAD1) SetSizing(ImageSizing::Actual);
  else if (!control && (key == 'A' || key == 'D' || key == 'W' || key == 'S')) {
    if (!view.Pannable()) return false;
    view.Pan(key == 'A' ? -1 : key == 'D' ? 1 : 0, key == 'W' ? -1 : key == 'S' ? 1 : 0);
  }
  else if (key == VK_OEM_PERIOD) StepFrame(false);
  else if (key == VK_OEM_COMMA) StepFrame(true);
  else if (key == VK_F5) Refresh();
  else if (key == VK_RETURN) {
    const FolderEntry* entry = folders.list.SelectedEntry();
    if (!entry || !entry->isDirectory) return false;
    EnterFolder(*entry);
  }
  else return false;
  return true;
}

// ===================== Menus and commands =======================

HMENU MainWindow::BuildMenu(int index)
{
  UpdateSubtitleControls();
  HMENU popup = CreatePopupMenu();
  auto item = [popup](UINT id, const wchar_t* text, bool enabled = true, bool checked = false) {
    AppendMenuW(popup, MF_STRING | (enabled ? MF_ENABLED : MF_GRAYED) | (checked ? MF_CHECKED : MF_UNCHECKED), id, text);
  };
  auto separator = [popup] { AppendMenuW(popup, MF_SEPARATOR, 0, nullptr); };
  const bool image = IsCurrentKind(MediaKind::Image);
  switch (index) {
  case 0:
    item(OpenFileCommand, L"&Open file...\tCtrl+O");
    item(OpenFolderCommand, L"Open &folder...\tCtrl+Shift+O");
    item(NewWindowCommand, L"New &window\tCtrl+N");
    separator();
    item(ExplorerCommand, L"Show in &Explorer");
    item(AssociationsCommand, L"Register &Open with associations...");
    separator();
    item(ExitCommand, L"E&xit");
    break;
  case 1:
    item(FullscreenCommand, L"&Fullscreen\tF11");
    if (product.images) {
      const bool zoomed = view.Zoomed();
      item(AutoSizeCommand, L"A&uto size\tCtrl+Enter", image, !zoomed && settings.sizing == ImageSizing::Auto);
      item(FitCommand, L"&Fit image\t0", image, !zoomed && settings.sizing == ImageSizing::Fit);
      item(ActualSizeCommand, L"&Actual image size (1:1)\t1", image, !zoomed && settings.sizing == ImageSizing::Actual);
      item(ZoomInCommand, L"Zoom &in\tCtrl++", image);
      item(ZoomOutCommand, L"Zoom &out\tCtrl+-", image);
    }
    item(InfoCommand, L"File &information\tI");
    separator();
    item(RefreshCommand, L"&Refresh folder\tF5");
    break;
  case 2:
    item(PlayPauseCommand, L"&Play / Pause\tSpace");
    item(StopCommand, L"&Stop");
    item(PreviousCommand, L"&Previous file\tCtrl+Left");
    item(NextCommand, L"&Next file\tCtrl+Right");
    if (!product.videos) break;
    separator();
    item(FrameNextCommand, L"Next &frame\t.");
    item(FramePreviousCommand, L"Previous f&rame\t,");
    separator();
    item(LoadSubtitlesCommand, L"Load &subtitles...");
    item(ShowSubtitlesCommand, L"Show subtitles", controls.subtitles->enabled, subtitlesChecked);
    break;
  case 3: {
    HMENU appearance = CreatePopupMenu();
    auto choice = [appearance](UINT id, const wchar_t* text) { AppendMenuW(appearance, MF_STRING, id, text); };
    choice(ThemeSystemCommand, L"Follow &system");
    choice(ThemeLightCommand, L"&Light");
    choice(ThemeDarkCommand, L"&Dark");
    AppendMenuW(appearance, MF_SEPARATOR, 0, nullptr);
    choice(AccentBlueCommand, L"&Blue");
    choice(AccentGreenCommand, L"&Green");
    choice(AccentPurpleCommand, L"&Purple");
    choice(AccentGreyCommand, L"&Grey");
    AppendMenuW(popup, MF_POPUP, reinterpret_cast<UINT_PTR>(appearance), L"&Appearance");
    if (product.videos) item(HardwareCommand, L"&Hardware decoding", true, settings.hardwareDecoding);
    separator();
    item(DetectFormatsCommand, L"&Detect Supported Formats");
    break;
  }
  default:
    item(HelpCommand, L"&Help Topics\tF1");
    separator();
    item(AboutCommand, (L"&About " + std::wstring(product.name)).c_str());
    break;
  }
  return popup;
}

void MainWindow::Command(UINT id)
{
  switch (id) {
  case OpenFileCommand: OpenFile(); break;
  case OpenFolderCommand: OpenFolder(); break;
  case NewWindowCommand: NewWindow(); break;
  case ExplorerCommand: ShowInExplorer(); break;
  case AssociationsCommand: RegisterAssociations(); break;
  case ExitCommand: Close(); break;
  case FullscreenCommand: ToggleFullscreen(); break;
  case AutoSizeCommand: SetSizing(ImageSizing::Auto); break;
  case FitCommand: SetSizing(ImageSizing::Fit); break;
  case ActualSizeCommand: SetSizing(ImageSizing::Actual); break;
  case ZoomInCommand: view.ZoomBy(1.25); break;
  case ZoomOutCommand: view.ZoomBy(1 / 1.25); break;
  case InfoCommand: ToggleInfo(); break;
  case RefreshCommand: Refresh(); break;
  case PlayPauseCommand: PlayPause(); break;
  case StopCommand: Stop(); break;
  case PreviousCommand: Navigate(false); break;
  case NextCommand: Navigate(true); break;
  case FrameNextCommand: StepFrame(false); break;
  case FramePreviousCommand: StepFrame(true); break;
  case LoadSubtitlesCommand: LoadSubtitles(); break;
  case ShowSubtitlesCommand: SetSubtitlesVisible(!subtitlesChecked); break;
  case ThemeSystemCommand:
  case ThemeLightCommand:
  case ThemeDarkCommand:
    settings.theme = static_cast<AppTheme>(id - ThemeSystemCommand);
    ApplyTheme();
    break;
  case AccentBlueCommand: settings.accent = AccentScheme::Blue; ApplyTheme(); break;
  case AccentGreenCommand: settings.accent = AccentScheme::Green; ApplyTheme(); break;
  case AccentPurpleCommand: settings.accent = AccentScheme::Purple; ApplyTheme(); break;
  case AccentGreyCommand: settings.accent = AccentScheme::Grey; ApplyTheme(); break;
  case HardwareCommand:
    settings.hardwareDecoding = !settings.hardwareDecoding;
    if (player) player->Command({ "set", "hwdec", settings.hardwareDecoding ? "auto-safe" : "no" });
    SetStatus(settings.hardwareDecoding ? L"Hardware decoding: automatic; software fallback when unavailable."
                                        : L"Software video decoding selected.");
    break;
  case DetectFormatsCommand: DetectFormats(); break;
  case HelpCommand: ShowHelpTopics(hwnd); break;
  case AboutCommand: ShowAbout(hwnd); break;
  }
}

void MainWindow::ShowModeMenu()
{
  HMENU popup = CreatePopupMenu();
  for (int i = 0; i < 6; i++) {
    const UINT checked = i == static_cast<int>(settings.mode) ? MF_CHECKED : MF_UNCHECKED;
    AppendMenuW(popup, MF_STRING | checked, static_cast<UINT_PTR>(i) + 1, ModeNames[i]);
  }
  MENUITEMINFOW radio{ sizeof(radio) };
  radio.fMask = MIIM_FTYPE;
  radio.fType = MFT_STRING | MFT_RADIOCHECK;
  for (UINT i = 0; i < 6; i++) SetMenuItemInfoW(popup, i, TRUE, &radio);
  const float s = controls.Scale();
  const RectF& r = controls.mode->rect;
  POINT origin{ static_cast<LONG>(r.left * s), static_cast<LONG>((r.bottom + 1) * s) };
  ClientToScreen(controls.Handle(), &origin);
  controls.mode->active = true;
  controls.Invalidate();
  const UINT chosen = Theme::TrackMenu(popup, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN | TPM_LEFTBUTTON, origin.x, origin.y, hwnd);
  DestroyMenu(popup);
  controls.mode->active = false;
  if (chosen >= 1 && chosen <= 6) {
    settings.mode = static_cast<PlaybackMode>(chosen - 1);
    controls.mode->text = ModeNames[chosen - 1];
  }
  controls.Invalidate();
}

void MainWindow::OpenFile()
{
  std::wstring patterns;
  for (const std::wstring& extension : product.Extensions()) {
    if (!patterns.empty()) patterns += L";";
    patterns += L"*" + extension;
  }
  const wchar_t* kinds = product.BothKinds() ? L"Images and videos" : product.images ? L"Images" : L"Videos";
  const wchar_t* title = product.BothKinds() ? L"Open image or video" : product.images ? L"Open image" : L"Open video";
  const std::vector<COMDLG_FILTERSPEC> filters{ { kinds, patterns.c_str() }, { L"All files", L"*.*" } };
  const std::optional<std::wstring> path = PickPath(hwnd, title, filters, L"", false);
  if (path) StartOperation(OpenPath(*path));
}

void MainWindow::OpenFolder()
{
  const std::optional<std::wstring> path = PickPath(hwnd, L"Open media folder", {}, folder ? folder->path : L"", true);
  if (path) StartOperation(Browse(*path, settings.kind));
}

void MainWindow::LoadSubtitles()
{
  const bool loaded = player && player->State().loaded && IsCurrentKind(MediaKind::Video);
  if (!loaded) {
    SetStatus(L"Open a video before loading subtitles.");
    return;
  }
  const std::vector<COMDLG_FILTERSPEC> filters{ { L"Subtitles (*.srt;*.ass)", L"*.srt;*.ass" } };
  const std::optional<std::wstring> path = PickPath(hwnd, L"Load subtitles", filters, DirectoryName(*currentPath), false);
  if (!path || !player) return;
  player->Command({ "sub-add", Narrow(*path), "select" });
  subtitlesChecked = true;
  player->Command({ "set", "sub-visibility", "yes" });
  SetStatus(L"Loading subtitles: " + FileName(*path));
}

void MainWindow::NewWindow()
{
  const HINSTANCE started = ShellExecuteW(hwnd, nullptr, ExecutablePath().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
  const bool failed = reinterpret_cast<INT_PTR>(started) <= 32;
  if (failed) SetStatus(L"Could not open a new window: " + SystemMessage(GetLastError()));
}

void MainWindow::ShowInExplorer()
{
  const FolderEntry* entry = folders.list.SelectedEntry();
  std::optional<std::wstring> path = entry ? std::optional<std::wstring>(entry->path) : currentPath;
  if (!path && folder) path = folder->path;
  if (!path) return;
  const std::wstring arguments = L"/select,\"" + *path + L"\"";
  const HINSTANCE started = ShellExecuteW(hwnd, nullptr, L"explorer.exe", arguments.c_str(), nullptr, SW_SHOWNORMAL);
  const bool failed = reinterpret_cast<INT_PTR>(started) <= 32;
  if (failed) SetStatus(L"Could not open Explorer: " + SystemMessage(GetLastError()));
}

void MainWindow::DetectFormats()
{
  HCURSOR previous = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
  FormatProbe::Prepare(store, settings, product, true);
  SetCursor(previous);
  auto join = [](const std::vector<std::wstring>& list) {
    std::wstring text;
    for (const std::wstring& extension : list) text += (text.empty() ? L"" : L" ") + extension;
    return text;
  };
  std::wstring text;
  if (product.images) {
    const auto& list = MediaFiles::Supported(MediaKind::Image);
    text += L"Images (" + std::to_wstring(list.size()) + L"):\n" + join(list) + L"\n\n";
  }
  if (product.videos) {
    const auto& list = MediaFiles::Supported(MediaKind::Video);
    text += L"Videos (" + std::to_wstring(list.size()) + L"):\n" + join(list) + L"\n\n";
  }
  text += L"Press F5 to refresh the current folder with these formats.";
  const std::wstring caption = std::wstring(product.name) + L" supported formats";
  MessageBoxW(hwnd, text.c_str(), caption.c_str(), MB_OK | MB_ICONINFORMATION);
}

void MainWindow::RegisterAssociations()
{
  const std::wstring name = product.name;
  const wchar_t* kinds = product.BothKinds() ? L"images and videos" : product.images ? L"images" : L"videos";
  const std::wstring question = L"Register " + name + L" in Open with for supported " + kinds +
    L"?\n\nThis does not change your default apps.";
  const std::wstring caption = name + L" associations";
  const int answer = MessageBoxW(hwnd, question.c_str(), caption.c_str(), MB_OKCANCEL | MB_ICONQUESTION);
  if (answer != IDOK) return;
  try {
    Associations::Register(product, ExecutablePath());
    SetStatus(name + L" registered in Open with. Right-click a file > Open with > Choose another app to set defaults.");
  }
  catch (const AppError& failure) {
    SetStatus(L"Could not register associations: " + failure.Message());
  }
}

void MainWindow::Refresh()
{
  if (!folder) return;
  const std::wstring path = folder->path;
  const std::optional<std::wstring> file = currentPath;
  struct Local {
    static Task Run(MainWindow* window, std::wstring path, std::optional<std::wstring> file)
    {
      const bool exists = file && FileExists(*file);
      co_await window->Browse(path, window->settings.kind, !exists);
      if (file && FileExists(*file)) co_await window->OpenMedia(*file);
    }
  };
  StartOperation(Local::Run(this, path, file));
}

void MainWindow::EnterFolder(const FolderEntry& entry)
{
  std::optional<std::wstring> child;
  if (entry.isParent && folder) child = folder->path;
  StartOperation(Browse(entry.path, settings.kind, true, child));
}

void MainWindow::FolderSelectionChanged()
{
  const FolderEntry* entry = folders.list.SelectedEntry();
  if (!entry || entry->isDirectory) return;
  slideShow = false;
  StartOperation(OpenMedia(entry->path));
}

void MainWindow::FolderActivated()
{
  const FolderEntry* entry = folders.list.SelectedEntry();
  if (!entry) return;
  if (entry->isDirectory) {
    EnterFolder(*entry);
    return;
  }
  // Double-clicking the video loaded paused on entering the folder (or a finished one) plays it.
  if (entry->path != currentPath || !IsCurrentKind(MediaKind::Video) || !player) return;
  const VideoState state = player->State();
  if (state.loaded && (state.paused || state.ended)) PlayPause();
}

void MainWindow::ApplyTheme()
{
  Theme::Apply(settings.theme, settings.accent);
  Theme::StyleWindow(hwnd);
  menu.ThemeChanged();
  folders.ThemeChanged();
  view.ThemeChanged();
  controls.ThemeChanged();
  status->ThemeChanged();
  InvalidateRect(hwnd, nullptr, FALSE);
}

// ===================== Window placement and fullscreen =======================

void MainWindow::RememberWindowPlacement()
{
  WINDOWPLACEMENT placement{ sizeof(placement) };
  if (fullscreen) placement = previousPlacement;
  else GetWindowPlacement(hwnd, &placement);
  RECT bounds = placement.rcNormalPosition;
  if (bounds.right <= bounds.left || bounds.bottom <= bounds.top) return;
  const POINT offset = WorkspaceOffset(bounds);
  OffsetRect(&bounds, offset.x, offset.y);
  // Placements are stored in WPF units, which follow the primary monitor's scale.
  const double s = GetDpiForSystem() / 96.0;
  WindowPlacement stored;
  stored.left = bounds.left / s;
  stored.top = bounds.top / s;
  stored.width = std::max<double>(MinWidth, (bounds.right - bounds.left) / s);
  stored.height = std::max<double>(MinHeight, (bounds.bottom - bounds.top) / s);
  stored.maximized = placement.showCmd == SW_SHOWMAXIMIZED;
  if (!stored.IsValid()) return;
  if (windowKind == MediaKind::Image) settings.imageWindow = stored;
  else settings.videoWindow = stored;
  changedWindows.insert(windowKind);
}

/*****************************************************************************
 * MainWindow::RestoreWindowPlacement
 *
 * A missing placement, or one with less than 100 x 100 DIPs on the virtual
 * screen, is centred there instead; windows are maximized unless the
 * placement says otherwise.
 *
 *****************************************************************************/
void MainWindow::RestoreWindowPlacement()
{
  const std::optional<WindowPlacement>& placement = windowKind == MediaKind::Image ? settings.imageWindow : settings.videoWindow;
  const double s = GetDpiForSystem() / 96.0;
  const RECT desktop{ GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
    GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN),
    GetSystemMetrics(SM_YVIRTUALSCREEN) + GetSystemMetrics(SM_CYVIRTUALSCREEN) };
  double left = 0, top = 0, width = 1180 * s, height = 780 * s;
  if (placement) {
    left = placement->left * s;
    top = placement->top * s;
    width = placement->width * s;
    height = placement->height * s;
  }
  const double visibleWidth = std::min<double>(left + width, desktop.right) - std::max<double>(left, desktop.left);
  const double visibleHeight = std::min<double>(top + height, desktop.bottom) - std::max<double>(top, desktop.top);
  const bool onScreen = placement && visibleWidth >= 100 * s && visibleHeight >= 100 * s;
  if (!onScreen) {
    left = desktop.left + std::max(0.0, (desktop.right - desktop.left - width) / 2);
    top = desktop.top + std::max(0.0, (desktop.bottom - desktop.top - height) / 2);
  }
  RECT bounds{ static_cast<LONG>(std::lround(left)), static_cast<LONG>(std::lround(top)), static_cast<LONG>(std::lround(left + width)),
    static_cast<LONG>(std::lround(top + height)) };
  const bool maximized = !placement || placement->maximized;
  const POINT offset = WorkspaceOffset(bounds);
  OffsetRect(&bounds, -offset.x, -offset.y);
  if (fullscreen) {
    previousPlacement.rcNormalPosition = bounds;
    previousPlacement.showCmd = maximized ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
    return;
  }
  const bool visible = IsWindowVisible(hwnd) != FALSE;
  WINDOWPLACEMENT target{ sizeof(target) };
  target.rcNormalPosition = bounds;
  target.showCmd = !visible ? SW_HIDE : maximized ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
  startMaximized = maximized;
  SetWindowPlacement(hwnd, &target);
}

void MainWindow::EnterFullscreen()
{
  if (fullscreen) return;
  previousPlacement = { sizeof(previousPlacement) };
  GetWindowPlacement(hwnd, &previousPlacement);
  fullscreen = true;
  ShowWindow(menu.Handle(), SW_HIDE);
  ShowWindow(status->Handle(), SW_HIDE);
  ShowWindow(folders.Handle(), SW_HIDE);
  SetParent(controls.Handle(), overlay);
  ShowWindow(overlay, SW_HIDE);
  MONITORINFO monitor{ sizeof(monitor) };
  GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor);
  const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
  SetWindowLongPtrW(hwnd, GWL_STYLE, style & ~static_cast<LONG_PTR>(WS_OVERLAPPEDWINDOW));
  const RECT& r = monitor.rcMonitor;
  SetWindowPos(hwnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
    SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
  Layout();
}

void MainWindow::ExitFullscreen()
{
  if (!fullscreen) return;
  ShowWindow(overlay, SW_HIDE);
  SetParent(controls.Handle(), hwnd);
  fullscreen = false;
  const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
  SetWindowLongPtrW(hwnd, GWL_STYLE, style | WS_OVERLAPPEDWINDOW);
  WINDOWPLACEMENT placement = previousPlacement;
  if (placement.showCmd == SW_SHOWMINIMIZED || placement.showCmd == SW_MINIMIZE) placement.showCmd = SW_SHOWMAXIMIZED;
  SetWindowPlacement(hwnd, &placement);
  SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
  ShowWindow(menu.Handle(), SW_SHOWNA);
  ShowWindow(status->Handle(), SW_SHOWNA);
  ShowWindow(folders.Handle(), SW_SHOWNA);
  Layout();
  SetFocus(folders.list.Handle());
}

/*****************************************************************************
 * MainWindow::PositionFullscreenControls
 *
 * 1.x's Popup placed at the view's bottom with a negative offset of its own
 * height: the controls at full view width (at least 610 DIPs) overlapping
 * the bottom of the picture.
 *
 *****************************************************************************/
void MainWindow::PositionFullscreenControls()
{
  if (!fullscreen) return;
  const float s = Scale();
  RECT client{};
  GetClientRect(hwnd, &client);
  const float width = std::max(610.0f, client.right / s);
  const float height = controls.DesiredHeight(width);
  POINT origin{ 0, client.bottom };
  ClientToScreen(hwnd, &origin);
  const int pixelsWide = static_cast<int>(std::lround(width * s));
  const int pixelsHigh = static_cast<int>(std::lround(height * s));
  SetWindowPos(overlay, HWND_TOP, origin.x, origin.y - pixelsHigh, pixelsWide, pixelsHigh, SWP_NOACTIVATE);
  controls.Place(0, 0, pixelsWide, pixelsHigh);
}

void MainWindow::ToggleFullscreenControls()
{
  if (!fullscreen) return;
  const bool open = IsWindowVisible(overlay) != FALSE;
  if (open) {
    ShowWindow(overlay, SW_HIDE);
    return;
  }
  PositionFullscreenControls();
  ShowWindow(overlay, SW_SHOWNOACTIVATE);
}

void MainWindow::ToggleFullscreen()
{
  if (fullscreen) ExitFullscreen();
  else EnterFullscreen();
}

void MainWindow::ToggleInfo()
{
  settings.infoExpanded = !settings.infoExpanded;
  UpdateInfoVisibility();
}

void MainWindow::UpdateInfoVisibility()
{
  controls.SetInfoExpanded(settings.infoExpanded);
}

/*****************************************************************************
 * MainWindow::Close
 *
 * 1.x Window_Closing: save the last view at once, then destroy the window
 * only after every running operation has finished.
 *
 *****************************************************************************/
void MainWindow::Close()
{
  if (closing) return;
  closing = true;
  CancelSeek();
  KillTimer(hwnd, PollTimer);
  KillTimer(hwnd, ResizeTimer);
  ShowWindow(overlay, SW_HIDE);
  RememberCurrent();
  settings.lastFile = currentPath;
  settings.lastFolder = folder ? std::optional<std::wstring>(folder->path) : std::nullopt;
  if (!fullscreen) {
    RECT client{};
    GetClientRect(hwnd, &client);
    sidebarWidth = FolderWidth(client.right / Scale() - 2 * MainMargin);
    settings.sidebarWidth = sidebarWidth;
  }
  const VideoState videoState = player ? player->State() : VideoState{};
  settings.position = player && currentPath && videoState.path == *currentPath ? videoState.position : 0;
  folderToken->store(true);
  mediaToken->store(true);
  prefetchToken->store(true);
  metadataToken->store(true);
  try {
    RememberWindowPlacement();
    store.Save(settings, &changedWindows);
  }
  catch (const AppError& failure) {
    const std::wstring text = std::wstring(product.name) + L" could not save its last-view settings.\n\n" + failure.Message();
    MessageBoxW(hwnd, text.c_str(), product.name, MB_OK | MB_ICONERROR);
  }
  FinishCloseIfReady();
}

void MainWindow::FinishCloseIfReady()
{
  if (!closing || liveOperations > 0 || !hwnd || !IsWindow(hwnd)) return;
  player.reset();
  images.Clear();
  const HWND window = hwnd;
  DestroyWindow(window);
}

} // namespace wvista
