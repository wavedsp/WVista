/************************************************************************
 *
 *  WVista - Folder panel
 *
 *  FILE:      folderpanel.cpp
 *
 *  PURPOSE:   Header, kind switch and folder tabs around the FolderList
 *             child, with MainWindow.xaml's margins: header padding 9,5,
 *             heading margin 3,3,3,6, the switch's GridLine track with
 *             padding 2 and radius 8, and a 1 DIP PanelBorder frame.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#include "folderpanel.h"

namespace wvista {

namespace {
constexpr float TitleRow = 36;    // IconButton min height 30 + margin 3 + 3
constexpr float SwitchHeight = 30;
constexpr float TabStrip = 33;    // 1 DIP border + tab min height 32
}

HWND FolderPanel::Create(HWND parent, bool withSwitch)
{
  Panel::Create(parent);
  kindSwitch = withSwitch;
  openButton = &Add(WidgetType::Icon);
  openButton->glyph = 0xE8B7;
  openButton->tooltip = L"Open folder";
  openButton->onClick = [this] { if (onOpenFolder) onOpenFolder(); };
  headingRegion = &Add(WidgetType::Region);
  images = &Add(WidgetType::Kind);
  images->text = L"Images";
  images->onClick = [this] { if (onKind) onKind(MediaKind::Image); };
  videos = &Add(WidgetType::Kind);
  videos->text = L"Videos";
  videos->onClick = [this] { if (onKind) onKind(MediaKind::Video); };
  images->visible = kindSwitch;
  videos->visible = kindSwitch;
  for (int i = 0; i < FolderTabCount; i++) {
    Widget* tab = &Add(WidgetType::Tab);
    tab->onClick = [this, i] { if (onTab) onTab(i); };
    tabs[static_cast<size_t>(i)] = tab;
  }
  list.Create(hwnd, WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_VSCROLL | WS_TABSTOP);
  list.ThemeChanged();
  return hwnd;
}

void FolderPanel::SetHeading(const std::wstring& text, const std::wstring& path)
{
  heading = text;
  headingRegion->tooltip = path;
  Invalidate();
}

void FolderPanel::SetKind(MediaKind kind)
{
  images->active = kind == MediaKind::Image;
  videos->active = kind == MediaKind::Video;
  Invalidate();
}

void FolderPanel::SetTab(int index, const std::wstring& name, const std::wstring& path, bool active)
{
  Widget* tab = tabs[static_cast<size_t>(index)];
  tab->text = name;
  tab->tooltip = path;
  tab->active = active;
  Invalidate();
}

void FolderPanel::ThemeChanged()
{
  list.ThemeChanged();
  Panel::ThemeChanged();
}

/*****************************************************************************
 * FolderPanel::HeaderHeight
 *
 * Without the switch the heading keeps its top margin of 3 below as well,
 * so the header closes evenly under it instead of leaving the switch's gap.
 *
 *****************************************************************************/
float FolderPanel::HeaderHeight() const
{
  const float line = Gfx::LineHeight(TextStyle{ TextFont::Ui, 13, true });
  const float below = kindSwitch ? 6 + SwitchHeight : 3;
  return 1 + 5 + TitleRow + 3 + line + below + 5 + 1;
}

void FolderPanel::OnLayout()
{
  const float s = Scale();
  const float header = HeaderHeight();
  openButton->rect = { width - 1 - 9 - 3 - Metrics::IconButtonWidth, 1 + 5 + 3, width - 1 - 9 - 3, 1 + 5 + 3 + Metrics::ButtonHeight };
  const float headingTop = 1 + 5 + TitleRow + 3;
  const float line = Gfx::LineHeight(TextStyle{ TextFont::Ui, 13, true });
  headingRegion->rect = { 1 + 9 + 3, headingTop, width - 1 - 9 - 3, headingTop + line };
  const float switchTop = headingTop + line + 6;
  const RectF track{ 1 + 9, switchTop, width - 1 - 9, switchTop + SwitchHeight };
  const float half = (track.Width() - 4) / 2;
  images->rect = { track.left + 2, track.top + 2, track.left + 2 + half, track.bottom - 2 };
  videos->rect = { track.left + 2 + half, track.top + 2, track.right - 2, track.bottom - 2 };
  const float tabTop = height - 1 - TabStrip + 1;
  const float tabWidth = (width - 2) / FolderTabCount;
  for (int i = 0; i < FolderTabCount; i++) {
    tabs[static_cast<size_t>(i)]->rect = { 1 + tabWidth * static_cast<float>(i), tabTop, 1 + tabWidth * static_cast<float>(i + 1), height - 1 };
  }
  const int listTop = static_cast<int>(std::round(header * s));
  const int listBottom = static_cast<int>(std::round((height - 1 - TabStrip) * s));
  const int border = static_cast<int>(std::max(1.0f, std::round(s)));
  list.Place(border, listTop, static_cast<int>(std::round(width * s)) - 2 * border, listBottom - listTop);
}

void FolderPanel::OnPaint(Canvas& c)
{
  const Palette& p = Theme::Current();
  c.Clear(p.surface);
  const float header = HeaderHeight();
  c.Fill(c.Snap(RectF{ 0, 0, width, header }), p.headerBackground);
  c.Border({ 0, 0, width, header }, 0, 0, 0, 1, p.panelBorder);
  c.Fill(c.Snap(RectF{ 0, height - TabStrip - 1, width, height }), p.headerBackground);
  c.Border({ 0, height - TabStrip - 1, width, height }, 0, 1, 0, 0, p.panelBorder);
  c.Border({ 0, 0, width, height }, 1, 1, 1, 1, p.panelBorder);
  TextStyle title{ TextFont::Ui, 16, true };
  c.Text(L"Folders", { 1 + 9, 1 + 5, openButton->rect.left, 1 + 5 + TitleRow }, title, p.text);
  TextStyle headingStyle{ TextFont::Ui, 13, true };
  c.Text(heading, headingRegion->rect, headingStyle, p.text);
  if (kindSwitch) {
    const RectF track{ 1 + 9, images->rect.top - 2, width - 1 - 9, images->rect.bottom + 2 };
    c.FillRound(c.Snap(track), 8, p.gridLine);
  }
  DrawWidgets(c);
}

} // namespace wvista
