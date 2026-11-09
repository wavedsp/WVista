/************************************************************************
 *
 *  WVista - View panel
 *
 *  FILE:      viewpanel.h
 *
 *  PURPOSE:   The media area: the centred message, the image (fit with
 *             Uniform stretch, or one image pixel per screen pixel with
 *             scrollbars) and the child window libmpv renders video into.
 *             The three layers mirror 1.x's Viewport grid (ViewMessage,
 *             ImageScroll, Video) and are shown and hidden the same way.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#pragma once

#include "imageloader.h"
#include "panel.h"

namespace wvista {

class ViewPanel : public Panel {
public:
  HWND Create(HWND parent);
  HWND VideoWindow() const { return video; }
  void SetMessage(const std::wstring& text);
  void SetMessageVisible(bool visible);
  void SetImageVisible(bool visible);
  // Null clears Photo.Source.
  void SetImage(std::shared_ptr<const ImageFrame> frame, bool actualSize);
  void SetVideoVisible(bool visible);
  bool ImageVisible() const { return imageVisible; }
  // 1.x's ImageScroll PreviewMouseLeftButtonUp: click count 1 or 2.
  std::function<void(int clicks)> onImageClick;
  // A double-click reports 1 and then 2, like onImageClick.
  std::function<void(int clicks)> onVideoClick;
  std::function<void()> onVideoRightClick;
  void ThemeChanged() override;

protected:
  void OnPaint(Canvas& canvas) override;
  void OnLayout() override;
  bool OnMessage(UINT message, WPARAM wParam, LPARAM lParam, LRESULT& result) override;

private:
  void UpdateScrollbars();
  void ScrollTo(int x, int y);
  void HandleScroll(int bar, WPARAM wParam);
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
  bool actual = false;
  int scrollX = 0, scrollY = 0;   // device pixels, actual size only
  bool doubleClick = false;
  // A button-up only counts as a click when the press started in the view.
  bool pressed = false;
  HWND video = nullptr;
};

} // namespace wvista
