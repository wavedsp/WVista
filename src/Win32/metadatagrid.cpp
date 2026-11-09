/************************************************************************
 *
 *  WVista - Metadata grid
 *
 *  FILE:      metadatagrid.cpp
 *
 *  PURPOSE:   Painting, scrolling, selection and clipboard copy for the
 *             metadata table.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#include "metadatagrid.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

namespace wvista {

namespace {
constexpr float HeaderHeight = 28;   // header text + the window's Padding 5
constexpr float RowHeight = 36;
constexpr float FieldWidth = 190;
constexpr float MaxHeight = 180;
constexpr UINT CopyCommand = 1;
}

HWND MetadataGrid::Create(HWND parent)
{
  Panel::Create(parent, WS_CHILD | WS_CLIPSIBLINGS | WS_VSCROLL | WS_TABSTOP);
  Theme::StyleScrollbars(hwnd);
  return hwnd;
}

void MetadataGrid::ThemeChanged()
{
  Theme::StyleScrollbars(hwnd);
  Panel::ThemeChanged();
}

void MetadataGrid::SetRows(std::vector<MediaDetail> details)
{
  rows = std::move(details);
  selected = -1;
  hotRow = -1;
  offset = 0;
  UpdateScroll();
  Invalidate();
}

float MetadataGrid::DesiredHeight() const
{
  return std::min(MaxHeight, 2 + HeaderHeight + RowHeight * static_cast<float>(rows.size()));
}

int MetadataGrid::RowAt(float y) const
{
  if (y < 1 + HeaderHeight) return -1;
  const int row = static_cast<int>((y - 1 - HeaderHeight + offset) / RowHeight);
  return row < static_cast<int>(rows.size()) ? row : -1;
}

void MetadataGrid::OnLayout()
{
  UpdateScroll();
}

void MetadataGrid::UpdateScroll()
{
  if (!hwnd) return;
  const float view = std::max(0.0f, height - 2 - HeaderHeight);
  const float content = RowHeight * static_cast<float>(rows.size());
  offset = std::clamp(offset, 0.0f, std::max(0.0f, content - view));
  const bool needed = content > view + 0.5f;
  ShowScrollBar(hwnd, SB_VERT, needed);
  if (!needed) return;
  const float s = Scale();
  SCROLLINFO info{ sizeof(info), SIF_RANGE | SIF_PAGE | SIF_POS };
  info.nMax = static_cast<int>(std::ceil(content * s)) - 1;
  info.nPage = static_cast<UINT>(view * s);
  info.nPos = static_cast<int>(offset * s);
  SetScrollInfo(hwnd, SB_VERT, &info, TRUE);
}

void MetadataGrid::ScrollTo(float value)
{
  offset = value;
  UpdateScroll();
  Invalidate();
}

/*****************************************************************************
 * MetadataGrid::Copy
 *
 * Tab-separated with the header row, which is what WPF's DataGrid puts on
 * the clipboard for ClipboardCopyMode=IncludeHeader.
 *
 *****************************************************************************/
void MetadataGrid::Copy() const
{
  if (selected < 0) return;
  const MediaDetail& row = rows[static_cast<size_t>(selected)];
  const std::wstring text = L"Field\tValue\r\n" + row.name + L"\t" + row.value + L"\r\n";
  const BOOL opened = OpenClipboard(hwnd);
  if (!opened) return;
  EmptyClipboard();
  const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
  HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
  void* data = memory ? GlobalLock(memory) : nullptr;
  if (data) {
    memcpy(data, text.c_str(), bytes);
    GlobalUnlock(memory);
    const HANDLE stored = SetClipboardData(CF_UNICODETEXT, memory);
    if (!stored) GlobalFree(memory);
  }
  else if (memory) {
    GlobalFree(memory);
  }
  CloseClipboard();
}

void MetadataGrid::OnPaint(Canvas& c)
{
  const Palette& p = Theme::Current();
  c.Clear(p.surface);
  const RectF header{ 1, 1, width - 1, 1 + HeaderHeight };
  c.Fill(c.Snap(header), p.headerBackground);
  TextStyle style;
  c.Text(L"Field", { header.left + 5, header.top, header.left + FieldWidth - 5, header.bottom }, style, p.text);
  c.Text(L"Value", { header.left + FieldWidth + 5, header.top, header.right - 5, header.bottom }, style, p.text);
  c.Fill(c.Snap(RectF{ header.left + FieldWidth, header.top + 4, header.left + FieldWidth + 1 / c.Scale(), header.bottom - 4 }), p.panelBorder);
  c.PushClip({ 1, header.bottom, width - 1, height - 1 });
  TextStyle value;
  value.wrap = true;
  value.centerVertically = false;
  const int first = std::max(0, static_cast<int>(offset / RowHeight));
  for (int i = first; i < static_cast<int>(rows.size()); i++) {
    const float top = header.bottom + RowHeight * static_cast<float>(i) - offset;
    if (top > height) break;
    const RectF row{ 1, top, width - 1, top + RowHeight };
    if (i == selected) c.Fill(c.Snap(row), p.selection);
    else if (i == hotRow) c.Fill(c.Snap(row), p.controlHover);
    const MediaDetail& detail = rows[static_cast<size_t>(i)];
    c.Text(detail.name, { row.left + 8, row.top, row.left + FieldWidth - 8, row.bottom }, style, p.text);
    // The value cell's TextBox: Padding 4 inside the cell's 8,0, wrapping.
    c.Text(detail.value, { row.left + FieldWidth + 12, row.top + 4, row.right - 12, row.bottom - 1 }, value, p.text);
    c.Fill(c.Snap(RectF{ row.left, row.bottom - 1 / c.Scale(), row.right, row.bottom }), p.gridLine);
  }
  c.PopClip();
  c.Border({ 0, 0, width, height }, 1, 1, 1, 1, p.panelBorder);
}

bool MetadataGrid::OnMessage(UINT message, WPARAM wParam, LPARAM lParam, LRESULT& result)
{
  switch (message) {
  case WM_MOUSEMOVE: {
    const int row = RowAt(ToDip(GET_Y_LPARAM(lParam)));
    if (row != hotRow) {
      hotRow = row;
      Invalidate();
    }
    if (!tip) tip = &Add(WidgetType::Region);
    tip->visible = row >= 0;
    if (row >= 0) {
      const float top = 1 + HeaderHeight + RowHeight * static_cast<float>(row) - offset;
      tip->rect = { 1 + FieldWidth, top, width - 1, top + RowHeight };
      if (tip->tooltip != rows[static_cast<size_t>(row)].value) {
        tip->tooltip = rows[static_cast<size_t>(row)].value;
        RefreshTooltip();
      }
    }
    return false;
  }
  case WM_MOUSELEAVE:
    hotRow = -1;
    Invalidate();
    return false;
  case WM_LBUTTONDOWN:
  case WM_RBUTTONDOWN: {
    SetFocus(hwnd);
    const int row = RowAt(ToDip(GET_Y_LPARAM(lParam)));
    if (row >= 0) selected = row;
    Invalidate();
    result = 0;
    return true;
  }
  case WM_CONTEXTMENU: {
    if (selected < 0) return false;
    POINT point{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
    if (point.x == -1 && point.y == -1) {
      point = { 10, 10 };
      ClientToScreen(hwnd, &point);
    }
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, CopyCommand, L"&Copy\tCtrl+C");
    const UINT command = Theme::TrackMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, point.x, point.y, hwnd);
    DestroyMenu(menu);
    if (command == CopyCommand) Copy();
    result = 0;
    return true;
  }
  case WM_MOUSEWHEEL: {
    const int notches = GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA;
    ScrollTo(offset - static_cast<float>(notches) * 48);
    result = 0;
    return true;
  }
  case WM_VSCROLL: {
    SCROLLINFO info{ sizeof(info), SIF_ALL };
    GetScrollInfo(hwnd, SB_VERT, &info);
    float target = offset;
    switch (LOWORD(wParam)) {
    case SB_LINEUP: target -= RowHeight; break;
    case SB_LINEDOWN: target += RowHeight; break;
    case SB_PAGEUP: target -= height - HeaderHeight; break;
    case SB_PAGEDOWN: target += height - HeaderHeight; break;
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
    const bool control = GetKeyState(VK_CONTROL) < 0;
    if (control && (wParam == 'C' || wParam == VK_INSERT)) {
      Copy();
      result = 0;
      return true;
    }
    if (rows.empty()) return false;
    int target = selected;
    if (wParam == VK_UP) target = std::max(0, selected - 1);
    else if (wParam == VK_DOWN) target = std::min(static_cast<int>(rows.size()) - 1, selected + 1);
    else return false;
    selected = target;
    const float top = RowHeight * static_cast<float>(target);
    const float view = height - 2 - HeaderHeight;
    if (top < offset) ScrollTo(top);
    else if (top + RowHeight > offset + view) ScrollTo(top + RowHeight - view);
    Invalidate();
    result = 0;
    return true;
  }
  }
  return false;
}

} // namespace wvista
