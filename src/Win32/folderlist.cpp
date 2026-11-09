/************************************************************************
 *
 *  WVista - Folder panel
 *
 *  FILE:      folderlist.cpp
 *
 *  PURPOSE:   The folder entry list. Rows are painted, not a ListView,
 *             so selection, hover and the accent glyph colour match 1.x
 *             exactly; scrolling is item-based like WPF's virtualizing
 *             ListBox (three rows per wheel notch).
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#include "folderpanel.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

namespace wvista {

namespace {
constexpr float ListPadding = 2;   // the ListBoxItem top margin before the first row
}

float FolderList::RowHeight() const
{
  // ListBoxItem: one text line + padding 6 top/bottom + margin 2 top/bottom.
  return Gfx::LineHeight(TextStyle{}) + 12 + 4;
}

int FolderList::RowAt(float y) const
{
  const float position = y + offset - ListPadding + 2;
  if (position < 0) return -1;
  const int row = static_cast<int>(position / RowHeight());
  return row < static_cast<int>(items.size()) ? row : -1;
}

void FolderList::SetEntries(std::vector<FolderEntry> entries)
{
  items = std::move(entries);
  selected = -1;
  hotRow = -1;
  offset = 0;
  UpdateScroll();
  Invalidate();
}

const FolderEntry* FolderList::SelectedEntry() const
{
  return selected >= 0 && selected < static_cast<int>(items.size()) ? &items[static_cast<size_t>(selected)] : nullptr;
}

void FolderList::Select(int index)
{
  selected = index >= 0 && index < static_cast<int>(items.size()) ? index : -1;
  if (selected >= 0) ScrollIntoView(selected);
  Invalidate();
}

void FolderList::UserSelect(int index)
{
  const int clamped = items.empty() ? -1 : std::clamp(index, 0, static_cast<int>(items.size()) - 1);
  if (clamped < 0) return;
  ScrollIntoView(clamped);
  if (clamped == selected) return;
  selected = clamped;
  Invalidate();
  if (onSelectionChanged) onSelectionChanged();
}

void FolderList::ThemeChanged()
{
  Theme::StyleScrollbars(hwnd);
  Panel::ThemeChanged();
}

void FolderList::OnLayout()
{
  UpdateScroll();
}

void FolderList::UpdateScroll()
{
  if (!hwnd) return;
  const float content = ListPadding * 2 + RowHeight() * static_cast<float>(items.size());
  const float maximum = std::max(0.0f, content - height);
  offset = std::clamp(offset, 0.0f, maximum);
  const float s = Scale();
  SCROLLINFO info{ sizeof(info), SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL };
  info.nMin = 0;
  info.nMax = static_cast<int>(std::ceil(content * s)) - 1;
  info.nPage = static_cast<UINT>(std::max(0.0f, height * s));
  info.nPos = static_cast<int>(offset * s);
  const bool needed = content > height + 0.5f;
  ShowScrollBar(hwnd, SB_VERT, needed);
  if (needed) SetScrollInfo(hwnd, SB_VERT, &info, TRUE);
}

void FolderList::ScrollTo(float value)
{
  const float content = ListPadding * 2 + RowHeight() * static_cast<float>(items.size());
  const float clamped = std::clamp(value, 0.0f, std::max(0.0f, content - height));
  if (clamped == offset) return;
  offset = clamped;
  UpdateScroll();
  Invalidate();
}

void FolderList::ScrollIntoView(int index)
{
  const float top = ListPadding + RowHeight() * static_cast<float>(index);
  const float bottom = top + RowHeight();
  if (top < offset) ScrollTo(top - ListPadding);
  else if (bottom > offset + height) ScrollTo(bottom - height + ListPadding);
}

void FolderList::OnPaint(Canvas& c)
{
  const Palette& p = Theme::Current();
  c.Clear(p.surface);
  const float row = RowHeight();
  TextStyle glyph;
  glyph.font = TextFont::Icon;
  glyph.ellipsis = false;
  TextStyle name;
  const int first = std::max(0, static_cast<int>((offset - ListPadding) / row));
  for (int i = first; i < static_cast<int>(items.size()); i++) {
    const float top = ListPadding + row * static_cast<float>(i) - offset;
    if (top > height) break;
    const RectF item = c.Snap(RectF{ 3, top + 2, width - 3, top + row - 2 });
    if (i == selected) c.FillRound(item, 3, p.selection);
    else if (i == hotRow) c.FillRound(item, 3, p.controlHover);
    const FolderEntry& entry = items[static_cast<size_t>(i)];
    const RectF content = item.Inset(9, 6, 9, 6);
    const std::wstring icon(1, entry.Glyph());
    const float iconWidth = Gfx::Measure(icon, glyph).width;
    c.Text(icon, { content.left, content.top, content.left + iconWidth, content.bottom }, glyph, p.accentText);
    c.Text(entry.name, { content.left + iconWidth + 9, content.top, content.right, content.bottom }, name, p.text);
  }
}

bool FolderList::OnMessage(UINT message, WPARAM wParam, LPARAM lParam, LRESULT& result)
{
  switch (message) {
  case WM_MOUSEMOVE: {
    const int row = RowAt(ToDip(GET_Y_LPARAM(lParam)));
    if (row != hotRow) {
      hotRow = row;
      Invalidate();
    }
    // The tooltip region follows the hovered row; Panel's handler shows the path.
    if (!rowTip) rowTip = &Add(WidgetType::Region);
    rowTip->visible = row >= 0;
    if (row >= 0) {
      const float top = ListPadding + RowHeight() * static_cast<float>(row) - offset;
      rowTip->rect = { 3, top + 2, width - 3, top + RowHeight() - 2 };
      if (rowTip->tooltip != items[static_cast<size_t>(row)].path) {
        rowTip->tooltip = items[static_cast<size_t>(row)].path;
        RefreshTooltip();
      }
    }
    return false;
  }
  case WM_MOUSELEAVE:
    hotRow = -1;
    Invalidate();
    return false;
  case WM_LBUTTONDOWN: {
    SetFocus(hwnd);
    const int row = RowAt(ToDip(GET_Y_LPARAM(lParam)));
    if (row >= 0) UserSelect(row);
    result = 0;
    return true;
  }
  case WM_LBUTTONDBLCLK: {
    const int row = RowAt(ToDip(GET_Y_LPARAM(lParam)));
    if (row >= 0 && row == selected && onActivate) onActivate();
    result = 0;
    return true;
  }
  case WM_RBUTTONDOWN:
    SetFocus(hwnd);
    result = 0;
    return true;
  case WM_CONTEXTMENU: {
    POINT point{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
    if (point.x == -1 && point.y == -1) {
      point = { 10, 10 };
      ClientToScreen(hwnd, &point);
    }
    if (onContextMenu) onContextMenu(point);
    result = 0;
    return true;
  }
  case WM_MOUSEWHEEL: {
    const int notches = GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA;
    ScrollTo(offset - static_cast<float>(notches) * 3 * RowHeight());
    result = 0;
    return true;
  }
  case WM_VSCROLL: {
    SCROLLINFO info{ sizeof(info), SIF_ALL };
    GetScrollInfo(hwnd, SB_VERT, &info);
    const float row = RowHeight();
    float target = offset;
    switch (LOWORD(wParam)) {
    case SB_LINEUP: target -= row; break;
    case SB_LINEDOWN: target += row; break;
    case SB_PAGEUP: target -= height; break;
    case SB_PAGEDOWN: target += height; break;
    case SB_TOP: target = 0; break;
    case SB_BOTTOM: target = 1e9f; break;
    case SB_THUMBTRACK:
    case SB_THUMBPOSITION: target = ToDip(info.nTrackPos); break;
    default: break;
    }
    ScrollTo(target);
    result = 0;
    return true;
  }
  case WM_GETDLGCODE:
    result = DLGC_WANTARROWS;
    return true;
  case WM_KEYDOWN: {
    const int page = std::max(1, static_cast<int>(height / RowHeight()) - 1);
    switch (wParam) {
    case VK_UP: UserSelect(selected < 0 ? 0 : selected - 1); break;
    case VK_DOWN: UserSelect(selected + 1); break;
    case VK_HOME: UserSelect(0); break;
    case VK_END: UserSelect(static_cast<int>(items.size()) - 1); break;
    case VK_PRIOR: UserSelect(std::max(0, selected - page)); break;
    case VK_NEXT: UserSelect(selected + page); break;
    default: return false;
    }
    result = 0;
    return true;
  }
  case WM_SETFOCUS:
  case WM_KILLFOCUS:
    Invalidate();
    return false;
  }
  return false;
}

} // namespace wvista
