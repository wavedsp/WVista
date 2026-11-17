/************************************************************************
 *
 *  WVista - View panel
 *
 *  FILE:      viewpanel.cpp
 *
 *  PURPOSE:   Paints the message and the image with Direct2D and hosts
 *             the video child window. The image is shown at a scale in
 *             screen pixels per original image pixel: 1 for 1:1, the
 *             fitted scale for Fit, the smaller of the two for Auto, or
 *             the zoom set with Ctrl+wheel. It is centred while it fits
 *             and can be scrolled, dragged and moved otherwise, like
 *             1.x's ScrollViewer.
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
// Ctrl+wheel zooms by this factor per notch; beyond 4x pixels are drawn square.
constexpr double ZoomStep = 1.25;
constexpr double MaxZoom = 32;
constexpr float SharpZoom = 4;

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

void ViewPanel::SetImage(std::shared_ptr<const ImageFrame> frame, ImageSizing mode)
{
  const bool changed = frame != image;
  const bool reset = changed || zoom || mode != sizing;
  image = std::move(frame);
  sizing = mode;
  zoom.reset();
  if (changed) {
    uploaded.reset();
    fitted.reset();
  }
  if (reset) scrollX = scrollY = 0;
  UpdateScrollbars();
  Invalidate();
  ScaleChanged();
}

void ViewPanel::SetDetail(std::shared_ptr<const ImageFrame> frame)
{
  if (!image || !frame || frame == image) return;
  // The scale is kept per original pixel, so the view stays where it was.
  image = std::move(frame);
  uploaded.reset();
  fitted.reset();
  UpdateScrollbars();
  Invalidate();
  ScaleChanged();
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
  ScaleChanged();
}

void ViewPanel::ScaleChanged()
{
  if (onScaleChanged) onScaleChanged();
}

SIZE ViewPanel::OuterSize() const
{
  RECT window{};
  GetWindowRect(hwnd, &window);
  return { window.right - window.left, window.bottom - window.top };
}

double ViewPanel::FitScale() const
{
  if (!image || image->width <= 0 || image->height <= 0) return 1;
  const SIZE outer = OuterSize();
  return std::max(1e-6, std::min(static_cast<double>(outer.cx) / image->width, static_cast<double>(outer.cy) / image->height));
}

double ViewPanel::DisplayScale() const
{
  if (!image || image->width <= 0 || image->height <= 0) return 1;
  if (zoom) return *zoom;
  switch (sizing) {
  case ImageSizing::Actual: return static_cast<double>(image->pixelWidth) / image->width;
  case ImageSizing::Fit: return FitScale();
  default: return std::min(FitScale(), 1.0);
  }
}

SIZE ViewPanel::DisplaySize() const
{
  if (!image || image->pixelWidth <= 0 || image->pixelHeight <= 0) return {};
  if (!zoom && sizing == ImageSizing::Actual) return { image->pixelWidth, image->pixelHeight };
  const double scale = DisplayScale();
  const int w = image->width > 0 ? image->width : image->pixelWidth;
  const int h = image->height > 0 ? image->height : image->pixelHeight;
  return { std::max(1L, std::lround(w * scale)), std::max(1L, std::lround(h * scale)) };
}

bool ViewPanel::NeedsDetail() const
{
  return image && zoom && image->width > 0 && *zoom > static_cast<double>(image->pixelWidth) / image->width * 1.001;
}

bool ViewPanel::Pannable() const
{
  if (!Scrolling()) return false;
  RECT client{};
  GetClientRect(hwnd, &client);
  const SIZE shown = DisplaySize();
  return shown.cx > client.right || shown.cy > client.bottom;
}

/*****************************************************************************
 * ViewPanel::ZoomBy
 *
 * Zooms between a quarter of the smaller of Fit and 1:1 and 3200 %,
 * stopping at 100 % and at the fitted size on the way through so both are
 * easy to land on. The image point under the anchor stays under it.
 *
 *****************************************************************************/
void ViewPanel::ZoomBy(double factor, std::optional<POINT> anchor)
{
  if (!imageVisible || !image || image->width <= 0 || image->height <= 0) return;
  const double before = DisplayScale();
  const double fit = FitScale();
  double after = std::clamp(before * factor, std::min(fit, 1.0) / 4, std::max(MaxZoom, fit));
  double nearest = after;
  for (const double stop : { 1.0, fit }) {
    const bool crossed = (before < stop && after > stop) || (before > stop && after < stop);
    if (crossed && std::abs(std::log(stop / before)) < std::abs(std::log(nearest / before))) nearest = stop;
  }
  after = nearest;
  if (std::abs(after - before) < before * 1e-9) return;
  RECT client{};
  GetClientRect(hwnd, &client);
  const POINT at = anchor.value_or(POINT{ client.right / 2, client.bottom / 2 });
  const RectF shown = ImageRect();
  const float s = Scale();
  const double u = (at.x - shown.left * s) / before;
  const double v = (at.y - shown.top * s) / before;
  zoom = after;
  scrollX = static_cast<int>(std::lround(u * after - at.x));
  scrollY = static_cast<int>(std::lround(v * after - at.y));
  UpdateScrollbars();
  Invalidate();
  ScaleChanged();
}

void ViewPanel::Pan(int dx, int dy)
{
  if (!Pannable()) return;
  RECT client{};
  GetClientRect(hwnd, &client);
  const int least = static_cast<int>(48 * Scale());
  ScrollTo(scrollX + dx * std::max(least, static_cast<int>(client.right / 10)),
    scrollY + dy * std::max(least, static_cast<int>(client.bottom / 10)));
}

/*****************************************************************************
 * ViewPanel::UpdateScrollbars
 *
 * Scrollbars exist only for a 1:1 or zoomed image larger than the view.
 * Showing one bar shrinks the other dimension, so the check runs twice
 * the way ScrollViewer settles its Auto bars.
 *
 *****************************************************************************/
void ViewPanel::UpdateScrollbars()
{
  if (!hwnd) return;
  if (!Scrolling()) {
    scrollX = scrollY = 0;
    ShowScrollBar(hwnd, SB_BOTH, FALSE);
    return;
  }
  const SIZE shown = DisplaySize();
  const UINT dpi = GetDpiForWindow(hwnd);
  const int barWidth = GetSystemMetricsForDpi(SM_CXVSCROLL, dpi);
  const int barHeight = GetSystemMetricsForDpi(SM_CYHSCROLL, dpi);
  const SIZE outer = OuterSize();
  bool horizontal = shown.cx > outer.cx;
  bool vertical = shown.cy > outer.cy - (horizontal ? barHeight : 0);
  horizontal = shown.cx > outer.cx - (vertical ? barWidth : 0);
  const int viewWidth = outer.cx - (vertical ? barWidth : 0);
  const int viewHeight = outer.cy - (horizontal ? barHeight : 0);
  scrollX = horizontal ? std::clamp(scrollX, 0, static_cast<int>(shown.cx) - viewWidth) : 0;
  scrollY = vertical ? std::clamp(scrollY, 0, static_cast<int>(shown.cy) - viewHeight) : 0;
  ShowScrollBar(hwnd, SB_HORZ, horizontal);
  ShowScrollBar(hwnd, SB_VERT, vertical);
  SCROLLINFO info{ sizeof(info), SIF_RANGE | SIF_PAGE | SIF_POS };
  if (horizontal) {
    info.nMax = shown.cx - 1;
    info.nPage = static_cast<UINT>(viewWidth);
    info.nPos = scrollX;
    SetScrollInfo(hwnd, SB_HORZ, &info, TRUE);
  }
  if (vertical) {
    info.nMax = shown.cy - 1;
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

// In DIPs, on whole device pixels: centred along a direction it fits in,
// otherwise scrolled.
RectF ViewPanel::ImageRect() const
{
  const SIZE shown = DisplaySize();
  if (shown.cx <= 0 || shown.cy <= 0) return {};
  const float s = Scale();
  RECT client{};
  GetClientRect(hwnd, &client);
  const int left = shown.cx <= client.right ? (client.right - shown.cx) / 2 : -scrollX;
  const int top = shown.cy <= client.bottom ? (client.bottom - shown.cy) / 2 : -scrollY;
  return { left / s, top / s, (left + shown.cx) / s, (top + shown.cy) / s };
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
  const SIZE pixels = DisplaySize();
  c.PushClip({ 0, 0, width, height });
  const bool exact = pixels.cx == image->pixelWidth && pixels.cy == image->pixelHeight;
  const float s = Scale();
  // Resampled once on the CPU while the whole image is on screen; a zoomed
  // view larger than the window is scaled by Direct2D as it is drawn.
  const bool resample = !exact && (!zoom || (pixels.cx <= width * s + 1 && pixels.cy <= height * s + 1 && pixels.cx < image->pixelWidth));
  if (exact) {
    const std::shared_ptr<DeviceImage> device = Uploaded(c);
    if (device) c.DrawImage(*device, dest, false);
  }
  else if (resample) {
    const bool stale = !fitted || fitted->generation != c.Generation() || fittedSize.cx != pixels.cx || fittedSize.cy != pixels.cy;
    if (stale) {
      fitted.reset();
      const std::shared_ptr<const ImageFrame> scaled = ScaleForDisplay(*image, pixels.cx, pixels.cy);
      if (scaled) {
        fitted = TryUpload(c, *scaled);
        fittedSize = pixels;
      }
    }
    if (fitted) {
      c.DrawImage(*fitted, dest, false);
    }
    else {
      // Resampling failed: let Direct2D scale the decoded bitmap instead.
      const std::shared_ptr<DeviceImage> device = Uploaded(c);
      if (device) c.DrawImage(*device, dest, true);
    }
  }
  else {
    const std::shared_ptr<DeviceImage> device = Uploaded(c);
    const float magnification = static_cast<float>(pixels.cx) / image->pixelWidth;
    if (device) c.DrawImage(*device, dest, magnification < SharpZoom);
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
bool ViewPanel::OnMessage(UINT msg, WPARAM wParam, LPARAM lParam, LRESULT& result)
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
    if (!(imageVisible && image)) return false;
    const double notches = static_cast<double>(GET_WHEEL_DELTA_WPARAM(wParam)) / WHEEL_DELTA;
    // Ctrl+wheel, and a touchpad pinch, which arrives as one.
    if (GET_KEYSTATE_WPARAM(wParam) & MK_CONTROL) {
      POINT at{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
      ScreenToClient(hwnd, &at);
      ZoomBy(std::pow(ZoomStep, notches), at);
      result = 0;
      return true;
    }
    if (!Scrolling()) return false;
    const int step = static_cast<int>(std::lround(notches * WheelStep * Scale()));
    if (GET_KEYSTATE_WPARAM(wParam) & MK_SHIFT) ScrollTo(scrollX - step, scrollY);
    else ScrollTo(scrollX, scrollY - step);
    result = 0;
    return true;
  }
  case WM_MOUSEHWHEEL: {
    if (!Scrolling()) return false;
    const double notches = static_cast<double>(GET_WHEEL_DELTA_WPARAM(wParam)) / WHEEL_DELTA;
    ScrollTo(scrollX + static_cast<int>(std::lround(notches * WheelStep * Scale())), scrollY);
    result = 0;
    return true;
  }
  case WM_SETCURSOR:
    if (LOWORD(lParam) != HTCLIENT || !Pannable()) return false;
    SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
    result = TRUE;
    return true;
  case WM_LBUTTONDOWN:
    pressed = true;
    dragMoved = false;
    dragging = Pannable();
    if (dragging) {
      dragStart = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
      dragScroll = { scrollX, scrollY };
      SetCapture(hwnd);
    }
    result = 0;
    return true;
  case WM_MOUSEMOVE: {
    if (!dragging || GetCapture() != hwnd) return false;
    const int dx = GET_X_LPARAM(lParam) - dragStart.x;
    const int dy = GET_Y_LPARAM(lParam) - dragStart.y;
    // A press that barely moves is still a click.
    if (!dragMoved && std::abs(dx) < GetSystemMetrics(SM_CXDRAG) && std::abs(dy) < GetSystemMetrics(SM_CYDRAG)) return false;
    dragMoved = true;
    ScrollTo(dragScroll.x - dx, dragScroll.y - dy);
    result = 0;
    return true;
  }
  case WM_CAPTURECHANGED:
    dragging = false;
    return false;
  case WM_LBUTTONDBLCLK:
    pressed = true;
    doubleClick = true;
    result = 0;
    return true;
  case WM_LBUTTONUP: {
    const bool dragged = dragging && dragMoved;
    if (dragging) {
      dragging = false;
      ReleaseCapture();
    }
    const int clicks = doubleClick ? 2 : 1;
    const bool click = pressed && !dragged;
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
