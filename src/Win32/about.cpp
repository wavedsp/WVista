/************************************************************************
 *
 *  WVista - About dialog
 *
 *  FILE:      about.cpp
 *
 *  PURPOSE:   A painted, theme-following About box laid out like WinSap's:
 *             the 64 px application icon on the left, then the product
 *             name in the accent colour, what it is, the version from
 *             version.h, the copyright, the author and the licence note,
 *             with OK centred below. Enter or Escape closes it. It runs its
 *             own modal loop with the owner disabled, like
 *             Window.ShowDialog. Also the product's Help Topics page.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *             2026.11 WinSap layout; the keys moved to Help Topics
 *
 ************************************************************************/

#include "about.h"

#include "helpwindow.h"
#include "panel.h"
#include "product.h"
#include "resource.h"
#include "version.h"

#include <algorithm>
#include <cmath>

namespace wvista {

namespace {

constexpr float OuterWidth = 440;
constexpr float Margin = 24;
constexpr float IconSize = 64;
constexpr float IconGap = 22;

// Indexed by ProductId.
const wchar_t* const Subtitles[] = {
  L"Folder-focused image viewer and video player",
  L"Image and Photo Viewer for Windows",
  L"Movie and Video Player for Windows",
};

const wchar_t* ProductSubtitle()
{
  return Subtitles[static_cast<int>(Product::Current().id)];
}

const wchar_t* const Body =
  L"Version " WVISTA_VERSION_WSTRING L"\nCopyright 2026 Tian Wang\n\nTian Wang @ Bellevue WA, USA";

const wchar_t* const Licenses = L"Third-party licenses and source locations are in the licenses folder.";

class AboutWindow : public Panel {
public:
  HWND Open(HWND owner);
  float ClientWidth() const { return clientWidth; }
  float ContentHeight(float width) const;
  bool done = false;

protected:
  void OnPaint(Canvas& canvas) override;
  void OnLayout() override;
  bool OnMessage(UINT message, WPARAM wParam, LPARAM lParam, LRESULT& result) override;

private:
  struct Blocks {
    float title, subtitle, body, licenses;
  };
  Blocks Measure(float textWidth) const;
  Widget* ok = nullptr;
  HWND icon = nullptr;
  HICON iconImage = nullptr;
  HBRUSH background = nullptr;
  float clientWidth = OuterWidth;
};

TextStyle Wrapped(float size = 13, bool semibold = false)
{
  TextStyle style;
  style.size = size;
  style.semibold = semibold;
  style.wrap = true;
  style.ellipsis = false;
  style.centerVertically = false;
  return style;
}

AboutWindow::Blocks AboutWindow::Measure(float textWidth) const
{
  return { Gfx::Measure(Product::Current().name, Wrapped(22, true), textWidth).height,
    Gfx::Measure(ProductSubtitle(), Wrapped(), textWidth).height, Gfx::Measure(Body, Wrapped(), textWidth).height,
    Gfx::Measure(Licenses, Wrapped(12), textWidth).height };
}

float AboutWindow::ContentHeight(float w) const
{
  const Blocks blocks = Measure(w - 2 * Margin - IconSize - IconGap);
  const float text = blocks.title + 4 + blocks.subtitle + 14 + blocks.body + 14 + blocks.licenses;
  return Margin + std::max(IconSize, text) + 24 + Metrics::ButtonHeight + Margin;
}

HWND AboutWindow::Open(HWND owner)
{
  Create(owner, WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN, WS_EX_DLGMODALFRAME);
  SetWindowTextW(hwnd, (L"About " + std::wstring(Product::Current().name)).c_str());
  Theme::StyleWindow(hwnd);
  ok = &Add(WidgetType::Button);
  ok->text = L"OK";
  ok->onClick = [this] { done = true; };
  background = CreateSolidBrush(Theme::Current().windowBackground.ToColorRef());
  icon = CreateWindowExW(0, L"STATIC", nullptr, WS_CHILD | WS_VISIBLE | SS_ICON | SS_REALSIZECONTROL, 0, 0, 0, 0, hwnd, nullptr,
    GetModuleHandleW(nullptr), nullptr);

  // WPF's Width includes the frame; size the client so the outer width is 440 DIPs.
  const UINT dpi = GetDpiForWindow(owner);
  const float scale = dpi / 96.0f;
  RECT frame{ 0, 0, 100, 100 };
  AdjustWindowRectExForDpi(&frame, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME, dpi);
  const int frameWidth = (frame.right - frame.left) - 100;
  const int frameHeight = (frame.bottom - frame.top) - 100;
  const int outerWidth = static_cast<int>(std::lround(OuterWidth * scale));
  clientWidth = (outerWidth - frameWidth) / scale;
  const int outerHeight = static_cast<int>(std::lround(ContentHeight(clientWidth) * scale)) + frameHeight;
  RECT ownerRect{};
  GetWindowRect(owner, &ownerRect);
  const int x = (ownerRect.left + ownerRect.right - outerWidth) / 2;
  const int y = (ownerRect.top + ownerRect.bottom - outerHeight) / 2;
  SetWindowPos(hwnd, nullptr, x, y, outerWidth, outerHeight, SWP_NOZORDER | SWP_NOACTIVATE);

  const int iconPixels = static_cast<int>(std::lround(IconSize * scale));
  iconImage = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_WVISTA), IMAGE_ICON, iconPixels, iconPixels,
    LR_DEFAULTCOLOR));
  SendMessageW(icon, STM_SETICON, reinterpret_cast<WPARAM>(iconImage), 0);
  OnLayout();
  ShowWindow(hwnd, SW_SHOW);
  return hwnd;
}

void AboutWindow::OnLayout()
{
  if (!ok) return;
  const float buttonWidth = std::max(85.0f, Gfx::Measure(ok->text, TextStyle{}).width + 26);
  const float bottom = height - Margin;
  const float left = (width - buttonWidth) / 2;
  ok->rect = { left, bottom - Metrics::ButtonHeight, left + buttonWidth, bottom };
  const float s = Scale();
  const int size = static_cast<int>(std::lround(IconSize * s));
  SetWindowPos(icon, nullptr, static_cast<int>(std::lround(Margin * s)), static_cast<int>(std::lround(Margin * s)), size, size,
    SWP_NOZORDER | SWP_NOACTIVATE);
}

void AboutWindow::OnPaint(Canvas& c)
{
  const Palette& p = Theme::Current();
  c.Clear(p.windowBackground);
  const float left = Margin + IconSize + IconGap;
  const float right = width - Margin;
  const Blocks blocks = Measure(right - left);
  float y = Margin;
  c.Text(Product::Current().name, { left, y, right, y + blocks.title }, Wrapped(22, true), p.accentText);
  y += blocks.title + 4;
  c.Text(ProductSubtitle(), { left, y, right, y + blocks.subtitle }, Wrapped(), p.text);
  y += blocks.subtitle + 14;
  c.Text(Body, { left, y, right, y + blocks.body }, Wrapped(), p.text);
  y += blocks.body + 14;
  c.Text(Licenses, { left, y, right, y + blocks.licenses }, Wrapped(12), p.muted);
  DrawWidgets(c);
}

bool AboutWindow::OnMessage(UINT message, WPARAM wParam, LPARAM, LRESULT& result)
{
  switch (message) {
  case WM_CTLCOLORSTATIC:
    result = reinterpret_cast<LRESULT>(background);
    return true;
  case WM_GETDLGCODE:
    result = DLGC_WANTALLKEYS;
    return true;
  case WM_KEYDOWN:
    if (wParam == VK_RETURN || wParam == VK_ESCAPE) {
      done = true;
      result = 0;
      return true;
    }
    return false;
  case WM_CLOSE:
    done = true;
    result = 0;
    return true;
  case WM_DESTROY:
    if (iconImage) DestroyIcon(iconImage);
    iconImage = nullptr;
    if (background) DeleteObject(background);
    background = nullptr;
    return false;
  }
  return false;
}

} // namespace

/*****************************************************************************
 * ShowAbout
 *
 * Modal like ShowDialog: the owner is disabled while the nested loop runs,
 * and re-enabled before the dialog is destroyed so activation returns to it.
 *
 *****************************************************************************/
void ShowAbout(HWND owner)
{
  AboutWindow about;
  const HWND window = about.Open(owner);
  if (!window) return;
  EnableWindow(owner, FALSE);
  SetForegroundWindow(window);
  SetFocus(window);
  MSG message{};
  bool quit = false;
  while (!about.done) {
    const BOOL got = GetMessageW(&message, nullptr, 0, 0);
    if (got <= 0) {
      quit = true;
      break;
    }
    TranslateMessage(&message);
    DispatchMessageW(&message);
  }
  EnableWindow(owner, TRUE);
  SetActiveWindow(owner);
  DestroyWindow(window);
  if (quit) PostQuitMessage(static_cast<int>(message.wParam));
}

/*****************************************************************************
 * ShowHelpTopics
 *
 * One page per product: WinIPV leaves out video, WinVMP leaves out image
 * sizing and zoom. The page follows the light or dark palette and accent.
 *
 *****************************************************************************/
void ShowHelpTopics(HWND owner)
{
  const Product& product = Product::Current();
  const bool images = product.images, videos = product.videos;
  const std::wstring name = product.name;
  const std::wstring kinds = images && videos ? L"pictures and videos" : images ? L"pictures" : L"videos";
  std::wstring text = L"# " + name + L" Help\n" + name + L" shows the " + kinds +
    L" of a folder one at a time. Pick a file on the left, or step through the folder with the arrow keys.\n";

  text +=
    L"## Folders and tabs\n"
    L"- The list on the left shows the current folder's subfolders and " + kinds + L", in Explorer's "
    L"order. Double-click a folder, or select it and press Enter, to open it; **..** goes up.\n";
  if (images && videos)
    text += L"- The **Images / Videos** switch chooses what is shown. Each has its own three folder tabs below "
            L"the list, starting in Pictures and Videos.\n";
  else
    text += std::wstring(L"- The three folder tabs below the list each keep their own folder, starting in ") +
      (images ? L"Pictures" : L"Videos") + L".\n";
  text +=
    L"- Each folder remembers its selected file (the last 200 folders)" +
    std::wstring(videos ? L", and videos remember where they were paused" : L"") + L".\n"
    L"- Open a file or folder with **File > Open**, or drag and drop it onto the window.\n"
    L"The caret at the top right folds the file information; expand **EXIF / media metadata** there for "
    L"the full details.\n";

  if (images)
    text +=
      L"## Picture size and zoom\n"
      L"The three buttons beside the zoom percentage choose how a picture fits; the pressed one is in use:\n"
      L"Auto\tActual size when the picture fits, otherwise fit it to the window (the default)\n"
      L"1:1\tOne picture pixel on one screen pixel\n"
      L"Fit\tScale the whole picture to the window, small pictures too\n"
      L"Ctrl+wheel zooms around the pointer, from a quarter of the fitted size up to 3200%. While zoomed, "
      L"no button is pressed; click one to go back.\n"
      L"When a picture is larger than the window, drag it with the left mouse button, scroll with the wheel "
      L"(Shift+wheel sideways), or use W, A, S, D or Ctrl+arrow keys.\n"
      L"**Space** starts and stops a slideshow, three seconds a picture.\n";

  if (videos)
    text +=
      L"## Playing videos\n"
      L"The toolbar has play and pause, stop, previous and next file, the position bar, volume (up to 125%), "
      L"the playing order and fullscreen. Click a video to pause or resume it, double-click for fullscreen.\n"
      L"- Left and Right seek five seconds while playing, and step one frame while paused.\n"
      L"- Subtitles with the video's name (.srt or .ass) load by themselves. **Playback > Load subtitles** "
      L"picks another file, and the **CC** button and its arrow turn subtitles on and off and choose a "
      L"track.\n"
      L"- **Options > Hardware decoding** can be turned off if a video shows wrongly.\n";

  text +=
    L"## Playing order\n"
    L"The mode button decides what follows the current " + std::wstring(videos ? L"video" : L"picture") +
    L":\n"
    L"One file only\tStop after this file\n"
    L"In order\tThe next file; stop at the end of the folder\n"
    L"List loop\tThe next file; start again at the end\n"
    L"Shuffle\tEvery file once per cycle, then reshuffle\n"
    L"Random\tA fresh random choice each time\n"
    L"One file loop\tRepeat this file\n";

  text += L"## Shortcut keys\n### Files and window\n"
          L"Ctrl+O\tOpen a file\n"
          L"Ctrl+Shift+O\tOpen a folder\n"
          L"Ctrl+N\tAnother window\n"
          L"Enter\tOpen the selected folder\n"
          L"F5\tRefresh the folder\n"
          L"I\tFold or unfold the file information\n"
          L"F11\tFullscreen\n"
          L"Escape\tLeave fullscreen\n"
          L"Alt or F10\tMenu bar\n"
          L"F1\tHelp Topics\n";
  if (images)
    text += L"### Pictures\n"
            L"Left / Right\tPrevious or next picture\n"
            L"Space\tStart or stop the slideshow\n"
            L"Ctrl+Enter or Ctrl+0\tAuto size\n"
            L"0\tFit\n"
            L"1\tActual size (1:1)\n"
            L"Ctrl+Plus / Ctrl+Minus\tZoom in or out\n"
            L"Ctrl+wheel\tZoom around the pointer\n"
            L"W A S D or Ctrl+arrows\tMove a large picture\n";
  if (videos)
    text += L"### Videos\n"
            L"Space\tPlay or pause\n"
            L"Left / Right\tSeek five seconds, or one frame while paused\n"
            L"Ctrl+Left / Ctrl+Right\tPrevious or next video\n"
            L"Period / Comma\tNext or previous frame\n"
            L"Right-click\tPause or resume\n";

  text += L"## Settings and file types\n"
          L"Settings, folder tabs and remembered files are saved in %USERPROFILE%\\" +
    std::wstring(product.settingsFolder) +
    L"\\settings.json. **File > Register Open with associations** adds " + name +
    L" to Explorer's **Open with** list without changing your defaults. **Options > Appearance** chooses "
    L"Light, Dark or Follow system, and the accent colour.\n";

  const Palette& p = Theme::Current();
  const wavedsp::HelpTheme theme{ p.surface.ToColorRef(), p.text.ToColorRef(), p.accentText.ToColorRef(),
    p.accentText.ToColorRef(), p.muted.ToColorRef(), p.gridLine.ToColorRef(), p.dark };
  wavedsp::ShowHelp(owner, name + L" Help Topics", text, theme, MAKEINTRESOURCEW(IDI_WVISTA));
}

} // namespace wvista
