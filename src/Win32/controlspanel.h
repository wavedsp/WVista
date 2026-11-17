/************************************************************************
 *
 *  WVista - Controls panel
 *
 *  FILE:      controlspanel.h
 *
 *  PURPOSE:   The playback card below the view: file heading and state,
 *             the optional information lines with the metadata expander,
 *             the position slider and time, the transport buttons and the
 *             volume / order / fullscreen group, which wraps to its own
 *             row when the panel is too narrow (1.x Transport_SizeChanged).
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#pragma once

#include "metadatagrid.h"
#include "panel.h"

namespace wvista {

class ControlsPanel : public Panel {
public:
  // images / videos: the media kinds the product shows. Controls that only
  // serve the other kind are hidden and left out of the layout.
  HWND Create(HWND parent, bool images = true, bool videos = true);
  // The panel's natural height for a given width, in DIPs.
  float DesiredHeight(float width) const;
  MetadataGrid grid;
  std::function<void()> onLayoutChanged;   // the desired height changed

  Widget* info = nullptr;
  Widget* position = nullptr;
  Widget* previous = nullptr;
  Widget* back = nullptr;
  Widget* stop = nullptr;
  Widget* play = nullptr;
  Widget* forward = nullptr;
  Widget* next = nullptr;
  // The image sizing modes; the current one is shown pressed (active).
  Widget* autoSize = nullptr;
  Widget* actualSize = nullptr;
  Widget* fit = nullptr;
  Widget* subtitles = nullptr;
  Widget* tracks = nullptr;
  Widget* mute = nullptr;
  Widget* volume = nullptr;
  Widget* mode = nullptr;
  Widget* fullscreen = nullptr;
  Widget* expander = nullptr;

  void SetFileHeading(const std::wstring& name, const std::wstring& path);
  void SetPlaybackState(const std::wstring& state);
  void SetInfo(const std::wstring& format, const std::wstring& color, const std::wstring& audio);
  void SetCurrentPath(const std::wstring& path);
  void SetInfoExpanded(bool expanded);
  void SetMetadataExpanded(bool expanded);
  void SetMetadataStatus(const std::wstring& text);
  void SetTime(const std::wstring& text);
  void SetSubtitlesOn(bool on);
  // The image scale shown beside the sizing buttons, such as "37 %"; empty hides it.
  void SetZoomText(const std::wstring& text);
  void ThemeChanged() override;
  // Repaint and re-read the hovered tooltip after widget fields were changed directly.
  void Refresh();

protected:
  void OnPaint(Canvas& canvas) override;
  void OnLayout() override;

private:
  // Lays every widget out for width; returns the height used.
  float Arrange(float width, bool apply) const;
  void Relayout();
  std::wstring fileHeading = L"No file open";
  std::wstring playbackState = L"Stopped";
  std::wstring infoFormat, infoColor, infoAudio, currentPath;
  std::wstring metadataStatus = L"Open a file to read its metadata.";
  std::wstring time = L"0:00 / 0:00";
  bool infoExpanded = false;
  bool imageControls = true;
  bool videoControls = true;
  std::wstring zoomText;
  Widget* headingRegion = nullptr;
  Widget* zoomRegion = nullptr;
  Widget* infoRegions[4]{};
  // Positions computed by Arrange for OnPaint.
  mutable RectF headingRect, stateRect, lineRects[4], statusRect, timeRect, percentRect, gridRect, zoomRect;
  mutable bool gridVisible = false;
};

} // namespace wvista
