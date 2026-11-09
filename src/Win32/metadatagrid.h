/************************************************************************
 *
 *  WVista - Metadata grid
 *
 *  FILE:      metadatagrid.h
 *
 *  PURPOSE:   The read-only Field / Value table of the metadata expander
 *             (1.x's DataGrid: column header, 36 DIP rows, Field column
 *             190 DIPs, horizontal grid lines). Rows can be selected and
 *             copied with their header, as ClipboardCopyMode=IncludeHeader.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#pragma once

#include "metadata.h"
#include "panel.h"

namespace wvista {

class MetadataGrid : public Panel {
public:
  HWND Create(HWND parent);
  void SetRows(std::vector<MediaDetail> details);
  bool Empty() const { return rows.empty(); }
  // Height the grid wants for its rows, capped at MaxHeight=180.
  float DesiredHeight() const;
  void ThemeChanged() override;

protected:
  void OnPaint(Canvas& canvas) override;
  void OnLayout() override;
  bool OnMessage(UINT message, WPARAM wParam, LPARAM lParam, LRESULT& result) override;

private:
  int RowAt(float y) const;
  void UpdateScroll();
  void ScrollTo(float value);
  void Copy() const;
  std::vector<MediaDetail> rows;
  int selected = -1;
  int hotRow = -1;
  float offset = 0;
  Widget* tip = nullptr;
};

} // namespace wvista
