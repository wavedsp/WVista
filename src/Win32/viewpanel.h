/************************************************************************
 *
 *  WVista - View panel
 *
 *  FILE:      viewpanel.h
 *
 *  PURPOSE:   The media area: the centred message, the image (Auto, Fit
 *             or 1:1, or zoomed; dragged, scrolled or moved with W/A/S/D
 *             while larger than the view) and the child window libmpv
 *             renders video into. The three layers mirror 1.x's Viewport
 *             grid (ViewMessage, ImageScroll, Video) and are shown and
 *             hidden the same way.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#pragma once

#include "imageloader.h"
#include "models.h"
#include "panel.h"

#include <optional>

namespace wvista {

class ViewPanel : public Panel {
public:
  HWND Create(HWND parent);
  HWND VideoWindow() const { return video; }
  void SetMessage(const std::wstring& text);
  void SetMessageVisible(bool visible);
  void SetImageVisible(bool visible);
  // Null clears Photo.Source. Shows the image in sizing mode and drops any zoom.
  void SetImage(std::shared_ptr<const ImageFrame> frame, ImageSizing sizing);
  // A sharper decode of the picture on screen, swapped in keeping zoom and position.
  void SetDetail(std::shared_ptr<const ImageFrame> frame);
  void SetVideoVisible(bool visible);
  bool ImageVisible() const { return imageVisible; }
  const ImageFrame* Image() const { return image.get(); }
  // Zooms by factor, keeping the image point under anchor (client pixels) or
  // the view centre in place. The sizing buttons are released while zoomed.
  void ZoomBy(double factor, std::optional<POINT> anchor = std::nullopt);
  bool Zoomed() const { return zoom.has_value(); }
  // Screen pixels per original image pixel, as shown.
  double DisplayScale() const;
  // Zoomed in further than the decoded bitmap has pixels for.
  bool NeedsDetail() const;
  // Larger than the view in either direction, so it can be dragged.
  bool Pannable() const;
  // Moves the image by a step of the view in each direction (-1, 0, 1).
  void Pan(int dx, int dy);
  // 1.x's ImageScroll PreviewMouseLeftButtonUp: click count 1 or 2.
  std::function<void(int clicks)> onImageClick;
  // A double-click reports 1 and then 2, like onImageClick.
  std::function<void(int clicks)> onVideoClick;
  std::function<void()> onVideoRightClick;
  // The scale shown or the zoom changed (resizing changes Fit and Auto too).
  std::function<void()> onScaleChanged;
  void ThemeChanged() override;

protected:
  void OnPaint(Canvas& canvas) override;
  void OnLayout() override;
  bool OnMessage(UINT message, WPARAM wParam, LPARAM lParam, LRESULT& result) override;

private:
  void UpdateScrollbars();
  void ScrollTo(int x, int y);
  void HandleScroll(int bar, WPARAM wParam);
  // The view in device pixels without scrollbars, which only zoom and 1:1 show.
  SIZE OuterSize() const;
  double FitScale() const;
  // The shown image size in device pixels.
  SIZE DisplaySize() const;
  bool Scrolling() const { return imageVisible && image && (zoom || sizing == ImageSizing::Actual); }
  void ScaleChanged();
  RectF ImageRect() const;
  std::shared_ptr<DeviceImage> Uploaded(Canvas& c);
  static std::shared_ptr<DeviceImage> TryUpload(Canvas& c, const ImageFrame& frame);
  std::wstring message = L"Open an image, video or folder.\nDrop a file here, or press Ctrl+O.";
  bool messageVisible = true;
  bool imageVisible = false;
  std::shared_ptr<const ImageFrame> image;
  std::shared_ptr<DeviceImage> uploaded;
  // Fit mode: the image resampled to its on-screen pixel size, and that size.
  std::shared_ptr<DeviceImage> fitted;
  SIZE fittedSize{};
  ImageSizing sizing = ImageSizing::Auto;
  std::optional<double> zoom;     // screen pixels per original pixel, set by zooming
  int scrollX = 0, scrollY = 0;   // device pixels into the shown image, while larger than the view
  bool doubleClick = false;
  // A button-up only counts as a click when the press started in the view.
  bool pressed = false;
  // Dragging the image: where the press was and the scroll position then.
  bool dragging = false;
  bool dragMoved = false;
  POINT dragStart{};
  POINT dragScroll{};
  HWND video = nullptr;
};

} // namespace wvista
