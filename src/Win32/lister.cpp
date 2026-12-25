/************************************************************************
 *
 *  WVista - Total Commander Lister Plugin
 *
 *  FILE:      lister.cpp
 *
 *  PURPOSE:   WVista.wlx64, WVista's image view inside Total Commander's
 *             Lister (F3) and Quick View (Ctrl+Q): the same decoders and
 *             the same Auto, 1:1 and Fit sizing, with a slim button bar
 *             below the image and the same commands on a right-click menu.
 *             Images only; videos stay with Lister's own player.
 *
 *             Lister subclasses the window ListLoad returns to catch its
 *             own keys (Esc, N, P, 1-7 ...), so the view keeps only the
 *             plugin's shortcuts and posts every other key to that window.
 *             Previous and Next post Lister's own P and N when it was given
 *             several files, and otherwise walk the images of the folder.
 *
 *             The code runs inside Total Commander: nothing here may change
 *             process-wide state, and no exception may leave an export.
 *
 *             Settings (sizing, button bar) live in the [WVista] section of
 *             the ini file Lister names in ListSetDefaultParams.
 *
 *  Update:    2026.12 Created
 *
 ************************************************************************/

#include "imageloader.h"
#include "models.h"
#include "viewpanel.h"

#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <objbase.h>
#include <shlwapi.h>

#include <algorithm>
#include <cmath>
#include <deque>
#include <iterator>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace wvista {

namespace {

// ===================== Lister plugin interface (listplug.h) =======================

constexpr int lc_newparams = 2;

constexpr int lcp_fittowindow = 2;
constexpr int lcp_forceshow = 16;
constexpr int lcp_fitlargeronly = 32;
constexpr int lcp_darkmode = 128;
constexpr int SizingFlags = lcp_fittowindow | lcp_fitlargeronly;

constexpr WORD itm_focus = 0xFFF8;

constexpr int LISTPLUGIN_OK = 0;
constexpr int LISTPLUGIN_ERROR = 1;

// ===================== Plugin constants =======================

constexpr wchar_t ClassName[] = L"WVista.Lister";
constexpr wchar_t Section[] = L"WVista";

// GIF is left to Lister, which plays the animation; WVista shows one frame.
constexpr const wchar_t* Extensions[] = { L"jpg", L"jpeg", L"jpe", L"jfif", L"heic", L"heif", L"png", L"bmp", L"webp", L"avif",
  L"tif", L"tiff", L"jxl", L"hdr", L"exr", L"psd" };

constexpr UINT ResultMessage = WM_APP + 1;   // a worker finished a decode
constexpr UINT MenuMessage = WM_APP + 2;     // open the menu at lParam (screen)
constexpr UINT ResizeTimer = 1;              // decode again once a resize settles
constexpr UINT LoadingTimer = 2;             // say "Opening" only when a decode takes a while
constexpr float BarHeight = 36;              // DIPs
constexpr double ZoomStep = 1.25;

enum Command {
  PreviousCommand = 100, NextCommand, AutoCommand, ActualCommand, FitCommand, ZoomInCommand, ZoomOutCommand, BarCommand
};

std::wstring iniPath;   // from ListSetDefaultParams; empty keeps settings for the session only

HINSTANCE Module() { return reinterpret_cast<HINSTANCE>(&__ImageBase); }

int ReadNumber(const wchar_t* key, int fallback)
{
  return iniPath.empty() ? fallback : static_cast<int>(GetPrivateProfileIntW(Section, key, fallback, iniPath.c_str()));
}

void WriteNumber(const wchar_t* key, int value)
{
  if (!iniPath.empty()) WritePrivateProfileStringW(Section, key, std::to_wstring(value).c_str(), iniPath.c_str());
}

std::wstring FromAnsi(const char* text)
{
  const int length = MultiByteToWideChar(CP_ACP, 0, text, -1, nullptr, 0);
  if (length <= 0) return {};
  std::wstring wide(static_cast<size_t>(length), L'\0');
  MultiByteToWideChar(CP_ACP, 0, text, -1, wide.data(), length);
  wide.resize(static_cast<size_t>(length) - 1);
  return wide;
}

// Lister's N / P offers every file of the panel, without asking the detect string.
bool KnownExtension(const std::wstring& path)
{
  const std::wstring extension = Extension(path);
  return std::any_of(std::begin(Extensions), std::end(Extensions),
    [&](const wchar_t* known) { return EqualsIgnoreCase(extension, std::wstring(L".") + known); });
}

// MULTIMEDIA puts the plugin ahead of Lister's internal image viewer.
std::string DetectString()
{
  std::string text;
  for (const wchar_t* extension : Extensions) {
    text += (text.empty() ? "MULTIMEDIA & (EXT=\"" : " | EXT=\"") + Narrow(ToUpperInvariant(extension)) + "\"";
  }
  return text + ")";
}

// The image after (step 1) or before (step -1) file in its folder, in the
// natural name order of WVista's folder list; empty past either end.
std::wstring Neighbour(const std::wstring& file, int step)
{
  const std::wstring folder = DirectoryName(file), name = FileName(file);
  std::wstring best;
  WIN32_FIND_DATAW data{};
  const HANDLE find = FindFirstFileExW(CombinePath(folder, L"*").c_str(), FindExInfoBasic, &data, FindExSearchNameMatch, nullptr,
    FIND_FIRST_EX_LARGE_FETCH);
  if (find == INVALID_HANDLE_VALUE) return {};
  const std::unique_ptr<void, decltype(&FindClose)> closer(find, FindClose);
  do {
    if (data.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
    const std::wstring candidate = data.cFileName;
    if (!KnownExtension(candidate) || EqualsIgnoreCase(candidate, name)) continue;
    if (FolderBrowser::NaturalCompare(candidate, name) * step <= 0) continue;
    if (best.empty() || FolderBrowser::NaturalCompare(candidate, best) * step < 0) best = candidate;
  } while (FindNextFileW(find, &data));
  return best.empty() ? best : CombinePath(folder, best);
}

// ===================== Button bar =======================

class ButtonBar : public Panel {
public:
  void Create(HWND parent, bool navigation)
  {
    Panel::Create(parent);
    navigable = navigation;
    previous = Make(WidgetType::Transport, L"Previous file (P)", PreviousCommand);
    previous->glyph = 0xE892;
    next = Make(WidgetType::Transport, L"Next file (N)", NextCommand);
    next->glyph = 0xE893;
    autoSize = Make(WidgetType::Button, L"1:1 while the image fits the view, otherwise fit it (Ctrl+0)", AutoCommand);
    autoSize->text = L"Auto";
    actualSize = Make(WidgetType::Button, L"One image pixel per screen pixel (Ctrl+1)", ActualCommand);
    actualSize->text = L"1:1";
    fit = Make(WidgetType::Button, L"Fit the entire image in the view, enlarging a small one (Ctrl+2)", FitCommand);
    fit->text = L"Fit";
    zoomOut = Make(WidgetType::Icon, L"Zoom out (Ctrl+Minus, Ctrl+wheel)", ZoomOutCommand);
    zoomOut->glyph = 0xE71F;
    zoomIn = Make(WidgetType::Icon, L"Zoom in (Ctrl+Plus, Ctrl+wheel)", ZoomInCommand);
    zoomIn->glyph = 0xE8A3;
    menu = &Add(WidgetType::Icon);
    menu->glyph = 0xE712;
    menu->tooltip = L"Menu (right-click)";
    menu->onClick = [this] {
      POINT at{ static_cast<LONG>(menu->rect.left * Scale()), 0 };
      ClientToScreen(hwnd, &at);
      PostMessageW(GetParent(hwnd), MenuMessage, 0, MAKELPARAM(at.x, at.y));
    };
    infoRegion = &Add(WidgetType::Region);
  }

  void Update(const ViewPanel& view, ImageSizing sizing)
  {
    const bool image = view.ImageVisible() && view.Image();
    const bool latched = image && !view.Zoomed();
    autoSize->active = latched && sizing == ImageSizing::Auto;
    actualSize->active = latched && sizing == ImageSizing::Actual;
    fit->active = latched && sizing == ImageSizing::Fit;
    zoomOut->enabled = zoomIn->enabled = image;
    zoomText = image ? std::to_wstring(std::lround(view.DisplayScale() * 100)) + L" %" : L"";
    Invalidate();
  }

  void SetInfo(const std::wstring& text, const std::wstring& tip)
  {
    info = text;
    infoRegion->tooltip = tip;
    RefreshTooltip();
    Invalidate();
  }

protected:
  // As the bar narrows, as in Quick View, the text goes first, then the zoom,
  // Previous and Next, and last the sizing buttons. The menu always stays.
  void OnLayout() override
  {
    constexpr float Edge = 6, Gap = 4, Icon = 32, ZoomText = 50, MinimumInfo = 80;
    const TextStyle style;
    auto textWidth = [&](const Widget* button) { return Gfx::Measure(button->text, style).width + 16; };
    const float sizing = textWidth(autoSize) + textWidth(actualSize) + textWidth(fit) + 3 * Gap;
    const float navigation = navigable ? 2 * Icon + Gap : 0;
    const float zoom = 2 * Icon + ZoomText;
    float room = width - 2 * Edge - Icon - sizing;
    const bool showNavigation = navigable && room >= navigation;
    if (showNavigation) room -= navigation;
    zoomShown = room >= zoom;
    if (zoomShown) room -= zoom;
    infoShown = zoomShown && room >= MinimumInfo;

    const float top = 4, bottom = height - 3;
    float x = Edge;
    auto place = [&](Widget* widget, float w) {
      widget->rect = { x, top, x + w, bottom };
      x += w;
    };
    previous->visible = next->visible = showNavigation;
    if (showNavigation) {
      place(previous, Icon);
      place(next, Icon);
      x += Gap;
    }
    for (Widget* button : { autoSize, actualSize, fit }) {
      place(button, textWidth(button));
      button->visible = x <= width - Edge - Icon;
      x += Gap;
    }
    zoomOut->visible = zoomIn->visible = zoomShown;
    if (zoomShown) {
      place(zoomOut, Icon);
      zoomRect = { x, top, x + ZoomText, bottom };
      x += ZoomText;
      place(zoomIn, Icon);
    }
    menu->rect = { width - Edge - Icon, top, width - Edge, bottom };
    infoRegion->visible = infoShown;
    infoRegion->rect = { x + 8, top, std::max(x + 8, menu->rect.left - 8), bottom };
  }

  void OnPaint(Canvas& c) override
  {
    const Palette& p = Theme::Current();
    c.Clear(p.headerBackground);
    c.Border({ 0, 0, width, height }, 0, 1, 0, 0, p.panelBorder);
    TextStyle style;
    if (infoShown) c.Text(info, infoRegion->rect, style, p.muted);
    style.align = DWRITE_TEXT_ALIGNMENT_CENTER;
    if (zoomShown) c.Text(zoomText, zoomRect, style, p.text);
    DrawWidgets(c);
  }

private:
  // Clicks are posted: a command may end in Lister closing this window.
  Widget* Make(WidgetType type, const wchar_t* tip, int command)
  {
    Widget* widget = &Add(type);
    widget->tooltip = tip;
    widget->onClick = [this, command] { PostMessageW(GetParent(hwnd), WM_COMMAND, static_cast<WPARAM>(command), 0); };
    return widget;
  }

  Widget *previous = nullptr, *next = nullptr, *autoSize = nullptr, *actualSize = nullptr, *fit = nullptr;
  Widget *zoomOut = nullptr, *zoomIn = nullptr, *menu = nullptr, *infoRegion = nullptr;
  bool navigable = false, zoomShown = false, infoShown = false;
  RectF zoomRect;
  std::wstring info, zoomText;
};

// ===================== Decoding on worker threads =======================

// What a decode was for, so its result can be applied or dropped.
struct Request {
  enum class Kind { Open, Resize, Detail };
  Kind kind = Kind::Open;
  std::wstring path;
  POINT size{};
  bool actual = false;
  ImageSizing sizing = ImageSizing::Auto;
  CancelToken token;
};

struct Result {
  Request request;
  std::shared_ptr<const ImageFrame> frame;
  std::wstring error;
};

// Shared by the window and its workers, which may outlive it.
struct Channel {
  std::mutex lock;
  HWND window = nullptr;   // null once the window is gone
  std::deque<Result> results;
  ImageLoader loader;
};

struct ComApartment {
  ComApartment() : result(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {}
  ~ComApartment() { if (SUCCEEDED(result)) CoUninitialize(); }
  ComApartment(const ComApartment&) = delete;
  ComApartment& operator=(const ComApartment&) = delete;
  const HRESULT result;
};

void Decode(std::shared_ptr<Channel> channel, Request request)
{
  try {
    const ComApartment com;
    Result result;
    result.request = request;
    try {
      ThrowIfCancelled(request.token);
      result.frame = channel->loader.Load(request.path, request.size.x, request.size.y, request.actual, request.token);
    }
    catch (const Cancelled&) {
      return;
    }
    catch (const AppError& failure) {
      result.error = failure.Message();
    }
    catch (const std::exception&) {
      result.error = L"There is not enough memory for this image.";
    }
    if (request.token->load()) return;
    const std::lock_guard guard(channel->lock);
    if (!channel->window) return;
    channel->results.push_back(std::move(result));
    PostMessageW(channel->window, ResultMessage, 0, 0);
  }
  catch (...) {
    // Nothing to report to; an exception must not end Total Commander.
  }
}

// ===================== Viewer =======================

class Viewer {
public:
  explicit Viewer(int showFlags, bool quickView) : flags(showFlags), quick(quickView) {}

  static Viewer* From(HWND handle)
  {
    wchar_t name[32]{};
    if (!handle || !GetClassNameW(handle, name, static_cast<int>(std::size(name))) || wcscmp(name, ClassName) != 0) return nullptr;
    return reinterpret_cast<Viewer*>(GetWindowLongPtrW(handle, GWLP_USERDATA));
  }

  void Initialize()
  {
    Theme::SetPalette((flags & lcp_darkmode) != 0, AccentScheme::Blue);
    const int saved = ReadNumber(L"Sizing", static_cast<int>(ImageSizing::Auto));
    if (saved >= 0 && saved <= static_cast<int>(ImageSizing::Actual)) sizing = static_cast<ImageSizing>(saved);
    showBar = ReadNumber(L"ShowControls", 1) != 0;
    channel->window = window;
    view.Create(window);
    view.SetMessage(L"");
    view.onScaleChanged = [this] {
      bar.Update(view, shownSizing);
      LoadDetail();
    };
    view.onImageClick = [this](int clicks) {
      if (clicks == 2) SetSizing(shownSizing == ImageSizing::Auto && !view.Zoomed() ? ImageSizing::Actual : ImageSizing::Auto);
    };
    bar.Create(window, !quick);
    SetWindowSubclass(view.Handle(), ChildProcedure, 1, reinterpret_cast<DWORD_PTR>(this));
    SetWindowSubclass(bar.Handle(), ChildProcedure, 1, reinterpret_cast<DWORD_PTR>(this));
    Layout();
  }

  // The picture on screen stays until the new one is ready.
  void Open(const std::wstring& file)
  {
    path = file;
    bar.SetInfo(L"", path);
    SetTimer(window, LoadingTimer, 400, nullptr);
    Load(Request::Kind::Open, sizing);
  }

  void Focus() const { SetFocus(view.Handle()); }

  void SetFlags(int showFlags)
  {
    const int changed = flags ^ showFlags;
    flags = showFlags;
    if (changed & lcp_darkmode) {
      Theme::SetPalette((flags & lcp_darkmode) != 0, AccentScheme::Blue);
      view.ThemeChanged();
      bar.ThemeChanged();
    }
    // Lister's own Fit to window (F) and Fit larger only (L).
    if (changed & SizingFlags) {
      sizing = !(flags & lcp_fittowindow) ? ImageSizing::Actual : flags & lcp_fitlargeronly ? ImageSizing::Auto : ImageSizing::Fit;
      WriteNumber(L"Sizing", static_cast<int>(sizing));
      sizingFromLister = true;
    }
  }

  // Lister's lc_newparams, without a new file following.
  void NewParameters(int showFlags)
  {
    SetFlags(showFlags);
    if (sizingFromLister) Resize(sizing);
    sizingFromLister = false;
  }

  void Next(const std::wstring& file, int showFlags)
  {
    SetFlags(showFlags);
    sizingFromLister = false;
    Retitle(file);
    browsed = false;
    Open(file);
  }

  static LRESULT CALLBACK Procedure(HWND handle, UINT message, WPARAM wParam, LPARAM lParam)
  {
    if (message == WM_NCCREATE) {
      auto* viewer = static_cast<Viewer*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
      viewer->window = handle;
      SetWindowLongPtrW(handle, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(viewer));
    }
    auto* viewer = reinterpret_cast<Viewer*>(GetWindowLongPtrW(handle, GWLP_USERDATA));
    if (message == WM_NCDESTROY) {
      SetWindowLongPtrW(handle, GWLP_USERDATA, 0);
      delete viewer;
      return DefWindowProcW(handle, message, wParam, lParam);
    }
    if (viewer) {
      try {
        LRESULT result = 0;
        if (viewer->Handle(message, wParam, lParam, result)) return result;
      }
      catch (const std::exception&) {
        // Out of memory at worst; the message falls through to the default.
      }
    }
    return DefWindowProcW(handle, message, wParam, lParam);
  }

private:
  // ===================== Loading =======================

  // The decode bound: the view in device pixels, rounded up to 128 so small
  // resizes reuse the cached frame.
  POINT PreviewSize() const
  {
    RECT bounds{};
    GetWindowRect(view.Handle(), &bounds);
    auto bound = [](LONG pixels) { return std::clamp((pixels + 127) / 128 * 128, 256L, 4096L); };
    return { bound(bounds.right - bounds.left), bound(bounds.bottom - bounds.top) };
  }

  void Load(Request::Kind kind, ImageSizing mode)
  {
    token->store(true);
    token = NewCancelToken();
    detailWidth = 0;
    opening = kind == Request::Kind::Open;
    Request request{ kind, path, PreviewSize(), mode == ImageSizing::Actual, mode, token };
    loadedSize = request.size;
    Start(std::move(request));
  }

  void Start(Request request)
  {
    if (auto cached = channel->loader.TryCached(request.path, request.size.x, request.size.y, request.actual)) {
      Apply({ std::move(request), std::move(cached), L"" });
      return;
    }
    try {
      std::thread(Decode, channel, request).detach();
    }
    catch (const std::system_error&) {
      Apply({ std::move(request), nullptr, L"The image decoder could not be started." });
    }
  }

  void TakeResults()
  {
    std::deque<Result> results;
    {
      const std::lock_guard guard(channel->lock);
      results.swap(channel->results);
    }
    for (Result& result : results) {
      if (!result.request.token->load()) Apply(std::move(result));
    }
  }

  void Apply(Result result)
  {
    const Request& request = result.request;
    if (request.kind == Request::Kind::Detail) {
      if (result.frame && view.Zoomed()) view.SetDetail(result.frame);
      return;
    }
    // A resize only sharpens the picture; a zoom made meanwhile wins.
    if (request.kind == Request::Kind::Resize && (!result.frame || view.Zoomed())) return;
    if (!result.frame && request.actual) {
      // 1:1 is limited to 24 megapixels, so a larger photo shows with Auto.
      Load(Request::Kind::Open, ImageSizing::Auto);
      return;
    }
    KillTimer(window, LoadingTimer);
    ListerHasFiles();
    opening = false;
    shownSizing = request.sizing;
    if (!result.frame) {
      view.SetImageVisible(false);
      view.SetImage(nullptr, shownSizing);
      view.SetMessage(FileName(path) + L"\n" + result.error);
      view.SetMessageVisible(true);
      bar.SetInfo(L"", path);
      return;
    }
    const ImageFrame& frame = *result.frame;
    view.SetMessageVisible(false);
    view.SetImageVisible(true);
    view.SetImage(result.frame, shownSizing);
    const auto kilobytes = static_cast<uint64_t>(std::llround(static_cast<double>(frame.fileSize) / 1024.0));
    const std::wstring size = std::to_wstring(frame.width) + L" x " + std::to_wstring(frame.height);
    std::wstring details = path + L"\n" + frame.format + L", " + size + L", " + std::to_wstring(frame.depth) + L"-bit, " +
      FormatThousands(kilobytes) + L" KB\n" + frame.colorDescription;
    if (sizing == ImageSizing::Actual && shownSizing != ImageSizing::Actual)
      details += L"\nToo large for 1:1 (24 megapixels), so shown with Auto; zoom in for detail";
    bar.SetInfo(size + L"  " + frame.format + L"  " + FormatThousands(kilobytes) + L" KB", details);
    bar.Update(view, shownSizing);
    // The view may have changed while this was decoding.
    SetTimer(window, ResizeTimer, 250, nullptr);
  }

  // Zooming past the decoded resolution loads a sharper frame: full size, or
  // about 24 megapixels of a larger image.
  void LoadDetail()
  {
    const ImageFrame* shown = view.Image();
    if (opening || !shown || !view.NeedsDetail()) return;
    const double pixels = static_cast<double>(shown->width) * shown->height;
    const bool full = pixels <= 24e6;
    const double shrink = full ? 1.0 : std::sqrt(24e6 / pixels);
    const int width = static_cast<int>(std::ceil(shown->width * shrink));
    if (width == detailWidth) return;
    detailWidth = width;
    const LONG height = static_cast<LONG>(std::ceil(shown->height * shrink));
    Start({ Request::Kind::Detail, path, { width, height }, full, shownSizing, token });
  }

  // ===================== Commands =======================

  void SetSizing(ImageSizing mode)
  {
    sizing = mode;
    WriteNumber(L"Sizing", static_cast<int>(mode));
    Resize(mode);
  }

  // Choosing a mode, even the current one, also ends a zoom.
  void Resize(ImageSizing mode)
  {
    if (!path.empty()) Load(Request::Kind::Open, mode);
  }

  void Zoom(double factor) { view.ZoomBy(factor); }

  void ToggleBar()
  {
    showBar = !showBar;
    WriteNumber(L"ShowControls", showBar ? 1 : 0);
    Layout();
  }

  // Lister's own key, handled by its subclass of our window.
  void PressListerKey(wchar_t letter)
  {
    if (quick) return;
    PostMessageW(window, WM_KEYDOWN, static_cast<WPARAM>(letter), 1);
    PostMessageW(window, WM_KEYUP, static_cast<WPARAM>(letter), static_cast<LPARAM>(0xC0000001));
  }

  // Lister ignores N and P when F3 was pressed on one file. It adds its << and
  // >> items to the menu bar only when it has several, which tells the two
  // apart; full screen has no menu bar, so the last answer is kept.
  bool ListerHasFiles()
  {
    if (const HMENU menu = GetMenu(GetParent(window))) {
      int buttons = 0;
      for (int i = GetMenuItemCount(menu) - 1; i >= 0; --i) buttons += GetSubMenu(menu, i) == nullptr;
      listerHasFiles = buttons >= 3;   // <<, >> and their separator, besides the percentage
    }
    return listerHasFiles;
  }

  void Step(int step)
  {
    if (quick) return;
    if (ListerHasFiles()) {
      PressListerKey(step < 0 ? L'P' : L'N');
      return;
    }
    const std::wstring file = Neighbour(path, step);
    if (file.empty()) return;
    Retitle(file);
    browsed = true;
    Open(file);
  }

  // Lister's title names the file it opened; keep it on the one shown.
  void Retitle(const std::wstring& file) const
  {
    const HWND lister = GetParent(window);
    std::wstring title(static_cast<size_t>(GetWindowTextLengthW(lister)) + 1, L'\0');
    title.resize(static_cast<size_t>(GetWindowTextW(lister, title.data(), static_cast<int>(title.size()))));
    const wchar_t* found = path.empty() ? nullptr : StrStrIW(title.c_str(), path.c_str());
    if (!found) return;
    title.replace(static_cast<size_t>(found - title.c_str()), path.size(), file);
    SetWindowTextW(lister, title.c_str());
  }

  void Run(int command)
  {
    switch (command) {
    case PreviousCommand: Step(-1); break;
    case NextCommand: Step(1); break;
    case AutoCommand: SetSizing(ImageSizing::Auto); break;
    case ActualCommand: SetSizing(ImageSizing::Actual); break;
    case FitCommand: SetSizing(ImageSizing::Fit); break;
    case ZoomInCommand: Zoom(ZoomStep); break;
    case ZoomOutCommand: Zoom(1 / ZoomStep); break;
    case BarCommand: ToggleBar(); break;
    }
  }

  // Runs no code of this object after the menu: Lister may close the window
  // while it is open.
  void Menu(POINT at) const
  {
    const HMENU menu = CreatePopupMenu();
    if (!menu) return;
    const bool image = view.ImageVisible() && view.Image();
    const UINT enabled = image ? MF_STRING : MF_STRING | MF_GRAYED;
    auto mode = [&](ImageSizing value) { return MF_STRING | (image && !view.Zoomed() && shownSizing == value ? MF_CHECKED : 0u); };
    AppendMenuW(menu, mode(ImageSizing::Auto), AutoCommand, L"&Auto size\tCtrl+0");
    AppendMenuW(menu, mode(ImageSizing::Actual), ActualCommand, L"Actual size (&1:1)\tCtrl+1");
    AppendMenuW(menu, mode(ImageSizing::Fit), FitCommand, L"&Fit to window\tCtrl+2");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, enabled, ZoomInCommand, L"Zoom &in\tCtrl+Plus");
    AppendMenuW(menu, enabled, ZoomOutCommand, L"Zoom &out\tCtrl+Minus");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    if (!quick) {
      AppendMenuW(menu, MF_STRING, PreviousCommand, L"&Previous file\tP");
      AppendMenuW(menu, MF_STRING, NextCommand, L"&Next file\tN");
      AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    }
    AppendMenuW(menu, MF_STRING | (showBar ? MF_CHECKED : 0u), BarCommand, L"Show control &buttons\tCtrl+B");
    const HWND owner = window;
    const int command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, at.x, at.y, 0, owner, nullptr);
    DestroyMenu(menu);
    if (command && IsWindow(owner)) PostMessageW(owner, WM_COMMAND, static_cast<WPARAM>(command), 0);
  }

  // ===================== Keyboard =======================

  // The plugin's own keys; everything else belongs to Lister.
  bool Shortcut(WPARAM key)
  {
    const bool shift = GetKeyState(VK_SHIFT) < 0;
    if (shift && key != VK_OEM_PLUS) return false;
    if (GetKeyState(VK_CONTROL) < 0) {
      switch (key) {
      case '0': case VK_NUMPAD0: case VK_RETURN: Run(AutoCommand); return true;
      case '1': case VK_NUMPAD1: Run(ActualCommand); return true;
      case '2': case VK_NUMPAD2: Run(FitCommand); return true;
      case VK_OEM_PLUS: case VK_ADD: Run(ZoomInCommand); return true;
      case VK_OEM_MINUS: case VK_SUBTRACT: Run(ZoomOutCommand); return true;
      case 'B': Run(BarCommand); return true;
      }
      return false;
    }
    switch (key) {
    case '0': case VK_NUMPAD0: Run(FitCommand); return true;
    case 'N': case 'P':
      if (quick) return false;
      Run(key == 'P' ? PreviousCommand : NextCommand);
      return true;
    case VK_F2:
      // Lister would reload the file it opened.
      if (!browsed) return false;
      Open(path);
      return true;
    case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN:
      if (view.Pannable()) {
        view.Pan(key == VK_LEFT ? -1 : key == VK_RIGHT ? 1 : 0, key == VK_UP ? -1 : key == VK_DOWN ? 1 : 0);
        return true;
      }
      if (quick) return false;
      if (key == VK_LEFT || key == VK_RIGHT) Run(key == VK_LEFT ? PreviousCommand : NextCommand);
      return true;
    case VK_PRIOR: case VK_NEXT:
      if (quick) return false;
      Run(key == VK_PRIOR ? PreviousCommand : NextCommand);
      return true;
    }
    return false;
  }

  static LRESULT CALLBACK ChildProcedure(HWND control, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data)
  {
    auto& viewer = *reinterpret_cast<Viewer*>(data);
    switch (message) {
    case WM_KEYDOWN:
      viewer.swallowCharacter = true;
      // A key passed on makes its character again from the posted message, so
      // the one made here is dropped either way.
      if (!viewer.Shortcut(wParam)) PostMessageW(viewer.window, message, wParam, lParam);
      return 0;
    case WM_KEYUP:
      PostMessageW(viewer.window, message, wParam, lParam);
      return 0;
    case WM_CHAR:
      if (!viewer.swallowCharacter) PostMessageW(viewer.window, message, wParam, lParam);
      viewer.swallowCharacter = false;
      return 0;
    case WM_SETFOCUS:
      viewer.ReportFocus();
      break;
    case WM_NCDESTROY:
      RemoveWindowSubclass(control, ChildProcedure, id);
      break;
    }
    return DefSubclassProc(control, message, wParam, lParam);
  }

  // Total Commander 11.57 and later mark the Quick View panel as active.
  void ReportFocus() const
  {
    if (quick) PostMessageW(GetParent(window), WM_COMMAND, MAKEWPARAM(0, itm_focus), reinterpret_cast<LPARAM>(window));
  }

  // ===================== Window =======================

  void Layout()
  {
    if (!view.Handle() || !bar.Handle()) return;
    RECT client{};
    GetClientRect(window, &client);
    const int height = showBar ? std::min(static_cast<int>(std::lround(BarHeight * view.Scale())), static_cast<int>(client.bottom)) : 0;
    ShowWindow(bar.Handle(), showBar ? SW_SHOWNA : SW_HIDE);
    view.Place(0, 0, client.right, client.bottom - height);
    if (showBar) bar.Place(0, client.bottom - height, client.right, height);
    SetTimer(window, ResizeTimer, 250, nullptr);
  }

  // A larger view needs more pixels, unless the frame already has them all.
  void ViewResized()
  {
    const ImageFrame* shown = view.Image();
    if (opening || !shown || shownSizing == ImageSizing::Actual || view.Zoomed() || shown->pixelWidth >= shown->width) return;
    const POINT size = PreviewSize();
    if (size.x != loadedSize.x || size.y != loadedSize.y) Load(Request::Kind::Resize, shownSizing);
  }

  bool Handle(UINT message, WPARAM wParam, LPARAM lParam, LRESULT& result)
  {
    result = 0;
    switch (message) {
    case WM_SIZE:
    case WM_DPICHANGED_AFTERPARENT:
      Layout();
      return true;
    case WM_SETFOCUS:
      Focus();
      return true;
    case WM_PARENTNOTIFY:
      if (LOWORD(wParam) == WM_LBUTTONDOWN || LOWORD(wParam) == WM_RBUTTONDOWN || LOWORD(wParam) == WM_MBUTTONDOWN) Focus();
      return false;
    case WM_ERASEBKGND:
      result = 1;
      return true;
    case WM_TIMER:
      KillTimer(window, wParam);
      if (wParam == ResizeTimer) ViewResized();
      else if (wParam == LoadingTimer) {
        view.SetImageVisible(false);
        view.SetMessage(L"Opening " + FileName(path) + L"...");
        view.SetMessageVisible(true);
        bar.Update(view, shownSizing);
      }
      return true;
    case ResultMessage:
      TakeResults();
      return true;
    case WM_COMMAND:
      if (lParam != 0) return false;
      Run(LOWORD(wParam));
      return true;
    case WM_CONTEXTMENU: {
      POINT at{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
      if (lParam == -1) {
        at = { 16, 16 };
        ClientToScreen(window, &at);
      }
      PostMessageW(window, MenuMessage, 0, MAKELPARAM(at.x, at.y));
      return true;
    }
    case MenuMessage:
      Menu({ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) });
      return true;
    case WM_DESTROY: {
      token->store(true);
      const std::lock_guard guard(channel->lock);
      channel->window = nullptr;
      channel->results.clear();
      return false;
    }
    }
    return false;
  }

  HWND window = nullptr;
  int flags = 0;                               // Lister's ShowFlags
  bool quick = false;                          // in the Quick View panel, which has no N / P
  bool showBar = true;
  bool sizingFromLister = false;
  bool listerHasFiles = false;                 // several files were selected for F3
  bool browsed = false;                        // showing a file Lister did not open
  bool swallowCharacter = false;
  bool opening = false;                        // the picture on screen may still be the last file's
  ImageSizing sizing = ImageSizing::Auto;      // the user's choice
  ImageSizing shownSizing = ImageSizing::Auto; // the picture's; Auto when it is too large for 1:1
  std::wstring path;
  POINT loadedSize{};
  int detailWidth = 0;                         // the sharper decode already asked for
  CancelToken token = NewCancelToken();
  std::shared_ptr<Channel> channel = std::make_shared<Channel>();
  ViewPanel view;
  ButtonBar bar;
};

// Once per process. The DLL stays loaded: its workers, window classes and
// ImageMagick must not outlive its code.
bool Prepare()
{
  static const bool ready = [] {
    HMODULE pinned = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, ClassName, &pinned)) return false;
    std::wstring file(32768, L'\0');
    file.resize(GetModuleFileNameW(Module(), file.data(), static_cast<DWORD>(file.size())));
    Magick::SetDirectory(CombinePath(DirectoryName(file), L"imagemagick"), true);
    INITCOMMONCONTROLSEX controls{ sizeof(controls), ICC_WIN95_CLASSES };
    InitCommonControlsEx(&controls);
    Gfx::Factory();
    Gfx::Writer();
    WNDCLASSEXW windowClass{ sizeof(windowClass) };
    windowClass.lpfnWndProc = Viewer::Procedure;
    windowClass.hInstance = Module();
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.lpszClassName = ClassName;
    return RegisterClassExW(&windowClass) != 0;
  }();
  return ready;
}

HWND Load(HWND parent, const std::wstring& file, int flags)
{
  if (!(flags & lcp_forceshow) && !KnownExtension(file)) return nullptr;
  if (!FileExists(file) || !Prepare()) return nullptr;
  // The view scales images through WIC on this thread. Left initialized: the
  // WIC factory is kept for the life of the process.
  static const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
  static_cast<void>(com);
  RECT rect{};
  GetClientRect(parent, &rect);
  const bool quick = GetAncestor(parent, GA_ROOT) != parent;
  auto owned = std::make_unique<Viewer>(flags, quick);
  const HWND window = CreateWindowExW(0, ClassName, L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0, rect.right, rect.bottom,
    parent, nullptr, Module(), owned.get());
  if (!window) return nullptr;
  // The window owns the viewer from here; WM_NCDESTROY deletes it.
  Viewer* viewer = owned.release();
  try {
    viewer->Initialize();
    viewer->Open(file);
  }
  catch (const std::exception&) {
    DestroyWindow(window);
    return nullptr;
  }
  // Quick View keeps the focus on the file list.
  if (!quick) viewer->Focus();
  return window;
}

} // namespace

} // namespace wvista

// ===================== Exports =======================

using namespace wvista;

extern "C" {

HWND __stdcall ListLoadW(HWND parentWin, WCHAR* fileToLoad, int showFlags)
{
  try {
    return fileToLoad ? Load(parentWin, fileToLoad, showFlags) : nullptr;
  }
  catch (...) {
    return nullptr;
  }
}

HWND __stdcall ListLoad(HWND parentWin, char* fileToLoad, int showFlags)
{
  try {
    return fileToLoad ? Load(parentWin, FromAnsi(fileToLoad), showFlags) : nullptr;
  }
  catch (...) {
    return nullptr;
  }
}

// Next or previous file in the same window.
int __stdcall ListLoadNextW(HWND, HWND pluginWin, WCHAR* fileToLoad, int showFlags)
{
  try {
    Viewer* viewer = Viewer::From(pluginWin);
    if (!viewer || !fileToLoad) return LISTPLUGIN_ERROR;
    const std::wstring file = fileToLoad;
    if ((!(showFlags & lcp_forceshow) && !KnownExtension(file)) || !FileExists(file)) return LISTPLUGIN_ERROR;
    viewer->Next(file, showFlags);
    return LISTPLUGIN_OK;
  }
  catch (...) {
    return LISTPLUGIN_ERROR;
  }
}

int __stdcall ListLoadNext(HWND parentWin, HWND pluginWin, char* fileToLoad, int showFlags)
{
  try {
    if (!fileToLoad) return LISTPLUGIN_ERROR;
    std::wstring file = FromAnsi(fileToLoad);
    return ListLoadNextW(parentWin, pluginWin, file.data(), showFlags);
  }
  catch (...) {
    return LISTPLUGIN_ERROR;
  }
}

void __stdcall ListCloseWindow(HWND listWin)
{
  if (Viewer::From(listWin)) DestroyWindow(listWin);
}

void __stdcall ListGetDetectString(char* detectString, int maxlen)
{
  try {
    if (detectString && maxlen > 0) strncpy_s(detectString, static_cast<size_t>(maxlen), DetectString().c_str(), _TRUNCATE);
  }
  catch (...) {
  }
}

int __stdcall ListSendCommand(HWND listWin, int command, int parameter)
{
  try {
    Viewer* viewer = Viewer::From(listWin);
    if (!viewer || command != lc_newparams) return LISTPLUGIN_ERROR;
    viewer->NewParameters(parameter);
    return LISTPLUGIN_OK;
  }
  catch (...) {
    return LISTPLUGIN_ERROR;
  }
}

struct ListDefaultParamStruct {
  int size;
  DWORD PluginInterfaceVersionLow;
  DWORD PluginInterfaceVersionHi;
  char DefaultIniName[MAX_PATH];
};

void __stdcall ListSetDefaultParams(ListDefaultParamStruct* dps)
{
  try {
    if (dps && dps->size >= static_cast<int>(sizeof(ListDefaultParamStruct))) iniPath = FromAnsi(dps->DefaultIniName);
  }
  catch (...) {
  }
}

} // extern "C"
