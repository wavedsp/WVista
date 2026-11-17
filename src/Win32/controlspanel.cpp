/************************************************************************
 *
 *  WVista - Controls panel
 *
 *  FILE:      controlspanel.cpp
 *
 *  PURPOSE:   Layout and painting of the playback card. All sizes come
 *             from MainWindow.xaml / App.xaml: Padding 10,6 inside a 1 DIP
 *             border, 30x30 compact transport buttons with margin 1, text
 *             buttons with margin 3 and padding 7,3, the 145 DIP Consolas
 *             time display, a 120 DIP volume slider, 38 DIP percentage
 *             and the 125 DIP order combo with margin 6,0.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#include "controlspanel.h"
#include "models.h"

#include <algorithm>
#include <cmath>

namespace wvista {

namespace {

constexpr float Border = 1;
constexpr float PadX = 10;
constexpr float PadY = 6;
constexpr float HeaderRow = 36;       // IconButton 30 + margin 3 + 3
constexpr float SliderRow = 24;       // Slider MinHeight
constexpr float ExpanderHeader = 42;
constexpr float ExpanderPadding = 12;
constexpr float OptionsWidth = 32 + 120 + 38 + 125 + 12 + 32;
// The image scale beside the sizing buttons; fits "3200 %".
constexpr float ZoomWidth = 54;
// WinIPV's "image / count" text, in place of the volume group; fits "99999 / 99999".
constexpr float CounterWidth = 120;

float TextButtonWidth(const std::wstring& text, float padding)
{
  return Gfx::Measure(text, TextStyle{}).width + 2 * padding + 2;
}

} // namespace

HWND ControlsPanel::Create(HWND parent, bool images, bool videos)
{
  Panel::Create(parent);
  imageControls = images;
  videoControls = videos;
  headingRegion = &Add(WidgetType::Region);
  for (Widget*& region : infoRegions) region = &Add(WidgetType::Region);
  info = &Add(WidgetType::Icon);
  info->glyph = 0xE70E;
  info->tooltip = L"Show file information (I)";
  expander = &Add(WidgetType::Expander);
  expander->text = L"EXIF / media metadata";
  position = &Add(WidgetType::Slider);
  position->enabled = false;
  auto transport = [this](wchar_t glyph, const wchar_t* tip) {
    Widget* widget = &Add(WidgetType::Transport);
    widget->glyph = glyph;
    widget->tooltip = tip;
    return widget;
  };
  previous = transport(0xE892, L"Previous file");
  back = transport(0xEB9E, L"Back five seconds");
  stop = transport(0xE71A, L"Stop");
  play = transport(0xE768, L"Play / pause video or image slideshow");
  forward = transport(0xEB9D, L"Forward five seconds");
  next = transport(0xE893, L"Next file");
  auto button = [this](const wchar_t* text, const wchar_t* tip) {
    Widget* widget = &Add(WidgetType::Button);
    widget->text = text;
    widget->tooltip = tip;
    return widget;
  };
  autoSize = button(L"Auto", L"Images only: 1:1 while the image fits the view, otherwise fit it (Ctrl+Enter)");
  actualSize = button(L"1:1", L"Images only: one image pixel per screen pixel (1)");
  fit = button(L"Fit", L"Images only: fit the entire image in the view, enlarging a small one (0)");
  zoomRegion = &Add(WidgetType::Region);
  zoomRegion->tooltip = L"Image scale. Ctrl+wheel or Ctrl+Plus / Minus zooms; drag the image or press W, A, S, D to move it";
  subtitles = button(L"CC", L"No subtitles available");
  subtitles->enabled = false;
  subtitles->tone = Tone::Muted;
  tracks = transport(0xE70D, L"Select subtitle track");
  tracks->enabled = false;
  mute = transport(0xE767, L"Mute / restore volume");
  volume = &Add(WidgetType::Slider);
  volume->maximum = MaxVolume;
  volume->snapToInteger = true;
  volume->tooltip = L"Volume";
  mode = &Add(WidgetType::Combo);
  mode->tooltip = L"Folder playback order";
  fullscreen = transport(0xE740, L"Fullscreen (F11); Esc returns to the main window");
  for (Widget* widget : { position, back, forward, subtitles, tracks, mute, volume }) widget->visible = videos;
  for (Widget* widget : { autoSize, actualSize, fit, zoomRegion }) widget->visible = images;
  if (!images || !videos) play->tooltip = images ? L"Play / pause image slideshow" : L"Play / pause video";
  grid.Create(hwnd);
  return hwnd;
}

void ControlsPanel::ThemeChanged()
{
  grid.ThemeChanged();
  Panel::ThemeChanged();
}

void ControlsPanel::Refresh()
{
  RefreshTooltip();
  Invalidate();
}

void ControlsPanel::Relayout()
{
  OnLayout();
  Invalidate();
  if (onLayoutChanged) onLayoutChanged();
}

void ControlsPanel::SetFileHeading(const std::wstring& name, const std::wstring& path)
{
  fileHeading = name;
  headingRegion->tooltip = path;
  Invalidate();
}

void ControlsPanel::SetPlaybackState(const std::wstring& state)
{
  if (state == playbackState) return;
  playbackState = state;
  OnLayout();
  Invalidate();
}

void ControlsPanel::SetInfo(const std::wstring& format, const std::wstring& color, const std::wstring& audio)
{
  if (format == infoFormat && color == infoColor && audio == infoAudio) return;
  infoFormat = format;
  infoColor = color;
  infoAudio = audio;
  infoRegions[0]->tooltip = format;
  infoRegions[1]->tooltip = color;
  infoRegions[2]->tooltip = audio;
  Invalidate();
}

void ControlsPanel::SetCurrentPath(const std::wstring& path)
{
  currentPath = path;
  infoRegions[3]->tooltip = path;
  Invalidate();
}

void ControlsPanel::SetInfoExpanded(bool expanded)
{
  infoExpanded = expanded;
  info->glyph = expanded ? 0xE70D : 0xE70E;
  info->tooltip = expanded ? L"Hide file information (I)" : L"Show file information (I)";
  RefreshTooltip();
  Relayout();
}

void ControlsPanel::SetMetadataExpanded(bool expanded)
{
  expander->active = expanded;
  Relayout();
}

void ControlsPanel::SetMetadataStatus(const std::wstring& text)
{
  if (text == metadataStatus) return;
  metadataStatus = text;
  Relayout();
}

void ControlsPanel::SetTime(const std::wstring& text)
{
  if (text == time) return;
  time = text;
  Invalidate();
}

void ControlsPanel::SetZoomText(const std::wstring& text)
{
  if (text == zoomText) return;
  zoomText = text;
  Invalidate();
}

void ControlsPanel::SetSubtitlesOn(bool on)
{
  subtitles->tone = on ? Tone::Accent : Tone::Muted;
  Invalidate();
}

float ControlsPanel::DesiredHeight(float w) const
{
  return Arrange(w, false);
}

void ControlsPanel::OnLayout()
{
  Arrange(width, true);
  const float s = Scale();
  if (gridVisible) {
    grid.Place(static_cast<int>(std::round(gridRect.left * s)), static_cast<int>(std::round(gridRect.top * s)),
      static_cast<int>(std::round(gridRect.Width() * s)), static_cast<int>(std::round(gridRect.Height() * s)));
  }
  ShowWindow(grid.Handle(), gridVisible ? SW_SHOWNA : SW_HIDE);
}

/*****************************************************************************
 * ControlsPanel::Arrange
 *
 * One pass that both measures and (when apply) positions, so the height
 * the main window reserves always matches what is drawn.
 *
 *****************************************************************************/
float ControlsPanel::Arrange(float w, bool apply) const
{
  const float left = Border + PadX;
  const float right = std::max(left, w - Border - PadX);
  float y = Border + PadY;
  const TextStyle ui;
  const float line = Gfx::LineHeight(ui);

  // Header row: heading, state, info toggle.
  if (apply) {
    info->rect = { right - 3 - Metrics::IconButtonWidth, y + 3, right - 3, y + 3 + Metrics::ButtonHeight };
    const float stateWidth = Gfx::Measure(playbackState, ui).width;
    stateRect = { info->rect.left - 3 - 10 - stateWidth, y, info->rect.left - 3 - 10, y + HeaderRow };
    headingRect = { left, y, std::max(left, stateRect.left - 10), y + HeaderRow };
    headingRegion->rect = headingRect;
    headingRegion->rect.right = std::min(headingRect.right, left + Gfx::Measure(fileHeading, TextStyle{ TextFont::Ui, 13, true }).width);
  }
  y += HeaderRow;

  bool showGrid = false;
  if (infoExpanded) {
    y += 3;
    for (int i = 0; i < 4; i++) {
      if (apply) {
        lineRects[i] = { left + 3, y, right - 3, y + line };
        infoRegions[i]->rect = lineRects[i];
        infoRegions[i]->visible = true;
      }
      y += line + (i < 3 ? 4 : 0);
    }
    y += 7;
    if (apply) {
      expander->rect = { left + 3, y, right - 3, y + ExpanderHeader };
      expander->visible = true;
    }
    y += ExpanderHeader;
    if (expander->active) {
      const float inner = right - 3 - (left + 3) - 2 * ExpanderPadding - 2;
      TextStyle wrap;
      wrap.wrap = true;
      wrap.ellipsis = false;
      const float statusHeight = Gfx::Measure(metadataStatus, wrap, std::max(1.0f, inner - 8)).height;
      float content = 1 + ExpanderPadding + 4 + statusHeight + 4;
      if (apply) statusRect = { left + 3 + 1 + ExpanderPadding + 4, y + 1 + ExpanderPadding + 4, right - 3 - 1 - ExpanderPadding - 4,
        y + 1 + ExpanderPadding + 4 + statusHeight };
      showGrid = !grid.Empty();
      if (showGrid) {
        const float gridHeight = grid.DesiredHeight();
        if (apply) gridRect = { left + 3 + 1 + ExpanderPadding, y + content, right - 3 - 1 - ExpanderPadding, y + content + gridHeight };
        content += gridHeight;
      }
      content += ExpanderPadding + 1;
      y += content;
    }
    y += 9;
  }
  else if (apply) {
    for (Widget* region : infoRegions) region->visible = false;
    expander->visible = false;
  }
  if (apply) gridVisible = showGrid;

  // Position slider and time. Without videos there is nothing to seek, and
  // the "image / count" text moves into the options group instead.
  if (apply && videoControls) {
    timeRect = { right - 145, y, right, y + SliderRow };
    position->rect = { left, y, std::max(left, timeRect.left - 10), y + SliderRow };
  }
  if (videoControls) y += SliderRow;

  // Transport row, and the playback options either beside it or below.
  float textButtons = 0;
  if (imageControls) textButtons += TextButtonWidth(L"Auto", 7) + TextButtonWidth(L"1:1", 7) + TextButtonWidth(L"Fit", 7) + 3 * 6 + ZoomWidth;
  if (videoControls) textButtons += TextButtonWidth(L"CC", 6) + 6;
  // previous, stop, play, next; videos add back, forward and the track menu.
  const float transportWidth = (videoControls ? 7 : 4) * 32 + textButtons;
  const float optionsWidth = videoControls ? OptionsWidth : CounterWidth + 137 + 32;
  const bool wrapped = right - left < transportWidth + optionsWidth + 8;
  const float rowHeight = 36;
  if (apply) {
    float x = left;
    auto compact = [&](Widget* widget, float top, float rowSpan) {
      widget->rect = { x + 1, top + 1, x + 31, top + rowSpan - 1 };
      x += 32;
    };
    auto text = [&](Widget* widget, float padding, float top, float rowSpan) {
      const float width = TextButtonWidth(widget->text, padding);
      widget->rect = { x + 3, top + 3, x + 3 + width, top + rowSpan - 3 };
      x += width + 6;
    };
    for (Widget* widget : { previous, back, stop, play, forward, next }) {
      if (widget->visible) compact(widget, y, rowHeight);
    }
    if (imageControls) {
      text(autoSize, 7, y, rowHeight);
      text(actualSize, 7, y, rowHeight);
      text(fit, 7, y, rowHeight);
      zoomRect = { x, y, x + ZoomWidth, y + rowHeight };
      zoomRegion->rect = zoomRect;
      x += ZoomWidth;
    }
    if (videoControls) {
      text(subtitles, 6, y, rowHeight);
      compact(tracks, y, rowHeight);
    }
    const float optionsTop = wrapped ? y + rowHeight : y;
    const float optionsHeight = wrapped ? 32 : rowHeight;
    x = right - optionsWidth;
    if (videoControls) {
      compact(mute, optionsTop, optionsHeight);
      volume->rect = { x, optionsTop, x + 120, optionsTop + optionsHeight };
      x += 120;
      percentRect = { x, optionsTop, x + 38, optionsTop + optionsHeight };
      x += 38;
    }
    else {
      timeRect = { x, optionsTop, x + CounterWidth, optionsTop + optionsHeight };
      x += CounterWidth;
    }
    mode->rect = { x + 6, optionsTop, x + 6 + 125, optionsTop + optionsHeight };
    x += 137;
    compact(fullscreen, optionsTop, optionsHeight);
  }
  y += rowHeight + (wrapped ? 32 : 0);
  return y + PadY + Border;
}

void ControlsPanel::OnPaint(Canvas& c)
{
  const Palette& p = Theme::Current();
  c.Clear(p.headerBackground);
  c.Border({ 0, 0, width, height }, 1, 1, 1, 1, p.panelBorder);
  TextStyle ui;
  TextStyle semibold{ TextFont::Ui, 13, true };
  c.Text(fileHeading, headingRect, semibold, p.text);
  c.Text(playbackState, stateRect, ui, p.muted);
  if (infoExpanded) {
    const std::wstring* lines[4] = { &infoFormat, &infoColor, &infoAudio, &currentPath };
    for (int i = 0; i < 4; i++) c.Text(*lines[i], lineRects[i], ui, p.text);
    if (expander->active) {
      const RectF card{ expander->rect.left, expander->rect.bottom - 4, expander->rect.right,
        (gridVisible ? gridRect.bottom : statusRect.bottom + 4) + ExpanderPadding + 1 };
      c.FillRound(c.Snap(card), 4, p.surface, 0.6f);
      c.StrokeRound(c.Snap(card), 4, p.panelBorder, 1, 0.8f);
      TextStyle wrap;
      wrap.wrap = true;
      wrap.ellipsis = false;
      wrap.centerVertically = false;
      c.Text(metadataStatus, statusRect, wrap, p.muted);
    }
  }
  TextStyle mono{ TextFont::Mono, 13 };
  mono.align = DWRITE_TEXT_ALIGNMENT_TRAILING;
  c.Text(time, timeRect, mono, p.text);
  if (imageControls) {
    TextStyle scale;
    scale.align = DWRITE_TEXT_ALIGNMENT_CENTER;
    c.Text(zoomText, zoomRect, scale, p.muted);
  }
  if (videoControls) {
    TextStyle percent;
    percent.align = DWRITE_TEXT_ALIGNMENT_TRAILING;
    c.Text(std::to_wstring(static_cast<int>(std::lround(volume->value))) + L"%", percentRect, percent, p.text);
  }
  DrawWidgets(c);
}

} // namespace wvista
