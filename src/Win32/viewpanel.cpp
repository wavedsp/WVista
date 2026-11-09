/************************************************************************
 *
 *  WVista - View panel
 *
 *  FILE:      viewpanel.cpp
 *
 *  PURPOSE:   Paints the message and the image with Direct2D and hosts
 *             the video child window. In actual-size mode the bitmap is
 *             drawn at one bitmap pixel per device pixel, centred while
 *             it fits and scrollable otherwise, like 1.x's ScrollViewer.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#include "viewpanel.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

namespace wvista {

namespace {

constexpr wchar_t VideoClass[] = L"WVistaVideo";
// WPF's ScrollViewer moves 3 lines of 16 DIPs per wheel notch.
constexpr float WheelStep = 48;

// libmpv's embedded window answers WM_NCHITTEST with HTTRANSPARENT, so mouse
// buttons over the video land here; the view panel interprets them.
LRESULT CALLBACK VideoProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
  switch (msg) {
  case WM_LBUTTONDOWN:
  case WM_LBUTTONDBLCLK:
  case WM_LBUTTONUP:
  case WM_RBUTTONUP:
    return SendMessageW(GetParent(hwnd), msg, wParam, lParam);
  }
  return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void RegisterVideoClass()
{
  static bool registered = false;
  if (registered) return;
  WNDCLASSEXW wc{ sizeof(wc) };
  wc.style = CS_DBLCLKS;
  wc.lpfnWndProc = VideoProc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
  wc.lpszClassName = VideoClass;
  RegisterClassExW(&wc);
  registered = true;
}

} // namespace

HWND ViewPanel::Create(HWND parent)
{
  Panel::Create(parent);
  RegisterVideoClass();
  video = CreateWindowExW(0, VideoClass, L"", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 0, 0, hwnd, nullptr,
    GetModuleHandleW(nullptr), nullptr);
  if (!video) throw AppError(L"The video window could not be created: " + SystemMessage(GetLastError()));
  Theme::StyleScrollbars(hwnd);
  return hwnd;
}

void ViewPanel::ThemeChanged()
{
  Theme::StyleScrollbars(hwnd);
  Panel::ThemeChanged();
}

void ViewPanel::SetMessage(const std::wstring& text)
{
  if (text == message) return;
  message = text;
  Invalidate();
}

void ViewPanel::SetMessageVisible(bool visible)
{
  messageVisible = visible;
  Invalidate();
}

void ViewPanel::SetImageVisible(bool visible)
{
  imageVisible = visible;
  UpdateScrollbars();
  Invalidate();
}

void ViewPanel::SetImage(std::shared_ptr<const ImageFrame> frame, bool actualSize)
{
  const bool changed = frame != image;
  image = std::move(frame);
  actual = actualSize;
  if (changed) {
    uploaded.reset();
    fitted.reset();
    scrollX = scrollY = 0;
  }
  UpdateScrollbars();
  Invalidate();
}

void ViewPanel::SetVideoVisible(bool visible)
{
  ShowWindow(video, visible ? SW_SHOWNA : SW_HIDE);
}

void ViewPanel::OnLayout()
{
  UpdateScrollbars();
  RECT client{};
  GetClientRect(hwnd, &client);
  SetWindowPos(video, nullptr, 0, 0, client.right, client.bottom, SWP_NOZORDER | SWP_NOACTIVATE);
}

/*****************************************************************************
 * ViewPanel::UpdateScrollbars
 *
 * Scrollbars exist only for an actual-size image larger than the view.
 * Showing one bar shrinks the other dimension, so the check runs twice
 * the way ScrollViewer settles its Auto bars.
 *
 *****************************************************************************/
void ViewPanel::UpdateScrollbars()
{
  if (!hwnd) return;
  const bool scrollable = imageVisible && image && actual;
  if (!scrollable) {
    scrollX = scrollY = 0;
    ShowScrollBar(hwnd, SB_BOTH, FALSE);
    return;
  }
  RECT window{};
  GetWindowRect(hwnd, &window);
  const UINT dpi = GetDpiForWindow(hwnd);
  const int barWidth = GetSystemMetricsForDpi(SM_CXVSCROLL, dpi);
  const int barHeight = GetSystemMetricsForDpi(SM_CYHSCROLL, dpi);
  const int outerWidth = window.right - window.left;
  const int outerHeight = window.bottom - window.top;
  bool horizontal = image->pixelWidth > outerWidth;
  bool vertical = image->pixelHeight > outerHeight - (horizontal ? barHeight : 0);
  horizontal = image->pixelWidth > outerWidth - (vertical ? barWidth : 0);
  const int viewWidth = outerWidth - (vertical ? barWidth : 0);
  const int viewHeight = outerHeight - (horizontal ? barHeight : 0);
  scrollX = horizontal ? std::clamp(scrollX, 0, image->pixelWidth - viewWidth) : 0;
  scrollY = vertical ? std::clamp(scrollY, 0, image->pixelHeight - viewHeight) : 0;
  ShowScrollBar(hwnd, SB_HORZ, horizontal);
  ShowScrollBar(hwnd, SB_VERT, vertical);
  SCROLLINFO info{ sizeof(info), SIF_RANGE | SIF_PAGE | SIF_POS };
  if (horizontal) {
    info.nMax = image->pixelWidth - 1;
    info.nPage = static_cast<UINT>(viewWidth);
    info.nPos = scrollX;
    SetScrollInfo(hwnd, SB_HORZ, &info, TRUE);
  }
  if (vertical) {
    info.nMax = image->pixelHeight - 1;
    info.nPage = static_cast<UINT>(viewHeight);
    info.nPos = scrollY;
    SetScrollInfo(hwnd, SB_VERT, &info, TRUE);
  }
}

void ViewPanel::ScrollTo(int x, int y)
{
  scrollX = x;
  scrollY = y;
  UpdateScrollbars();
  Invalidate();
}

void ViewPanel::HandleScroll(int bar, WPARAM wParam)
{
  SCROLLINFO info{ sizeof(info), SIF_ALL };
  GetScrollInfo(hwnd, bar, &info);
  const int line = static_cast<int>(16 * Scale());
  int position = info.nPos;
  switch (LOWORD(wParam)) {
  case SB_LINEUP: position -= line; break;
  case SB_LINEDOWN: position += line; break;
  case SB_PAGEUP: position -= static_cast<int>(info.nPage); break;
  case SB_PAGEDOWN: position += static_cast<int>(info.nPage); break;
  case SB_TOP: position = 0; break;
  case SB_BOTTOM: position = info.nMax; break;
  case SB_THUMBTRACK:
  case SB_THUMBPOSITION: position = info.nTrackPos; break;
  default: return;
  }
  if (bar == SB_HORZ) ScrollTo(position, scrollY);
  else ScrollTo(scrollX, position);
}

RectF ViewPanel::ImageRect() const
{
  if (!image || image->pixelWidth <= 0 || image->pixelHeight <= 0) return {};
  const float s = Scale();
  if (actual) {
    const float w = image->pixelWidth / s;
    const float h = image->pixelHeight / s;
    const float left = w <= width ? std::round((width - w) / 2 * s) / s : -scrollX / s;
    const float top = h <= height ? std::round((height - h) / 2 * s) / s : -scrollY / s;
    return { left, top, left + w, top + h };
  }
  // Stretch="Uniform" scales up as well as down.
  const float ratio = std::min(width / image->pixelWidth, height / image->pixelHeight);
  const float w = image->pixelWidth * ratio;
  const float h = image->pixelHeight * ratio;
  const float left = (width - w) / 2;
  const float top = (height - h) / 2;
  return { left, top, left + w, top + h };
}

void ViewPanel::OnPaint(Canvas& c)
{
  const Palette& p = Theme::Current();
  c.Clear(p.windowBackground);
  if (messageVisible) {
    TextStyle style;
    style.size = 16;
    style.wrap = true;
    style.ellipsis = false;
    style.align = DWRITE_TEXT_ALIGNMENT_CENTER;
    c.Text(message, { 30, 30, std::max(30.0f, width - 30), std::max(30.0f, height - 30) }, style, p.muted);
  }
  if (!imageVisible || !image) return;
  const RectF dest = ImageRect();
  c.PushClip({ 0, 0, width, height });
  if (actual) {
    const std::shared_ptr<DeviceImage> device = Uploaded(c);
    if (device) c.DrawImage(*device, c.Snap(dest), false);
  }
  else {
    // Snapped to device pixels so the resampled bitmap is copied 1:1.
    const RectF placed = c.Snap(dest);
    const float s = Scale();
    const SIZE pixels{ std::lround(placed.Width() * s), std::lround(placed.Height() * s) };
    const bool exact = pixels.cx == image->pixelWidth && pixels.cy == image->pixelHeight;
    if (exact) {
      const std::shared_ptr<DeviceImage> device = Uploaded(c);
      if (device) c.DrawImage(*device, placed, false);
    }
    else {
      const bool stale = !fitted || fitted->generation != c.Generation() || fittedSize.cx != pixels.cx || fittedSize.cy != pixels.cy;
      if (stale) {
        fitted.reset();
        const std::shared_ptr<const ImageFrame> scaled = pixels.cx > 0 && pixels.cy > 0 ? ScaleForDisplay(*image, pixels.cx, pixels.cy) : nullptr;
        if (scaled) {
          fitted = TryUpload(c, *scaled);
          fittedSize = pixels;
        }
      }
      if (fitted) {
        c.DrawImage(*fitted, placed, false);
      }
      else {
        // Resampling failed: let Direct2D scale the decoded bitmap instead.
        const std::shared_ptr<DeviceImage> device = Uploaded(c);
        if (device) c.DrawImage(*device, dest, true);
      }
    }
  }
  c.PopClip();
}

std::shared_ptr<DeviceImage> ViewPanel::Uploaded(Canvas& c)
{
  const bool stale = !uploaded || uploaded->generation != c.Generation();
  if (stale) uploaded = TryUpload(c, *image);
  return uploaded;
}

std::shared_ptr<DeviceImage> ViewPanel::TryUpload(Canvas& c, const ImageFrame& frame)
{
  try {
    return c.Upload(frame);
  }
  catch (const AppError&) {
    // Out of video memory: leave the view empty rather than fail the paint.
    return nullptr;
  }
}
bool ViewPanel::OnMessage(UINT msg, WPARAM wParam, LPARAM, LRESULT& result)
{
  switch (msg) {
  case WM_HSCROLL:
    HandleScroll(SB_HORZ, wParam);
    result = 0;
    return true;
  case WM_VSCROLL:
    HandleScroll(SB_VERT, wParam);
    result = 0;
    return true;
  case WM_MOUSEWHEEL: {
    if (!(imageVisible && image && actual)) return false;
    const int notches = GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA;
    ScrollTo(scrollX, scrollY - static_cast<int>(notches * WheelStep * Scale()));
    result = 0;
    return true;
  }
  case WM_LBUTTONDOWN:
    pressed = true;
    result = 0;
    return true;
  case WM_LBUTTONDBLCLK:
    pressed = true;
    doubleClick = true;
    result = 0;
    return true;
  case WM_LBUTTONUP: {
    const int clicks = doubleClick ? 2 : 1;
    const bool click = pressed;
    doubleClick = false;
    pressed = false;
    if (click && imageVisible && onImageClick) onImageClick(clicks);
    else if (click && IsWindowVisible(video) && onVideoClick) onVideoClick(clicks);
    result = 0;
    return true;
  }
  case WM_RBUTTONUP:
    if (!IsWindowVisible(video) || !onVideoRightClick) return false;
    onVideoRightClick();
    result = 0;
    return true;
  }
  return false;
}

} // namespace wvista
