/************************************************************************
 *
 *  WVista - Folder panel
 *
 *  FILE:      folderpanel.h
 *
 *  PURPOSE:   The left sidebar: "Folders" header with the open-folder
 *             button, the current folder name, the Images / Videos
 *             switch (WVista only), the file list and the three folder tabs, laid out
 *             as MainWindow.xaml's FolderPanel border.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#pragma once

#include "models.h"
#include "panel.h"

#include <array>

namespace wvista {

// The ListBox of folder entries; owner-drawn rows with ListBoxItem's
// padding (9,6), margin (3,2) and radius 3.
class FolderList : public Panel {
public:
  // A selection made by the user (click or keyboard), never by Select().
  std::function<void()> onSelectionChanged;
  std::function<void()> onActivate;                  // double-click
  std::function<void(POINT screen)> onContextMenu;
  void SetEntries(std::vector<FolderEntry> entries);
  const std::vector<FolderEntry>& Entries() const { return items; }
  // -1 clears the selection. Scrolls the row into view.
  void Select(int index);
  int Selected() const { return selected; }
  const FolderEntry* SelectedEntry() const;
  void ThemeChanged() override;

protected:
  void OnPaint(Canvas& canvas) override;
  void OnLayout() override;
  bool OnMessage(UINT message, WPARAM wParam, LPARAM lParam, LRESULT& result) override;

private:
  float RowHeight() const;
  int RowAt(float y) const;
  void UpdateScroll();
  void ScrollTo(float offset);
  void ScrollIntoView(int index);
  void UserSelect(int index);
  std::vector<FolderEntry> items;
  int selected = -1;
  int hotRow = -1;
  float offset = 0;         // DIPs scrolled
  Widget* rowTip = nullptr;
};

class FolderPanel : public Panel {
public:
  // WinIPV and WinVMP show one media kind and have no Images / Videos switch.
  HWND Create(HWND parent, bool kindSwitch = true);
  FolderList list;
  std::function<void()> onOpenFolder;
  std::function<void(MediaKind)> onKind;
  std::function<void(int)> onTab;
  void SetHeading(const std::wstring& heading, const std::wstring& path);
  void SetKind(MediaKind kind);
  void SetTab(int index, const std::wstring& name, const std::wstring& path, bool active);
  void ThemeChanged() override;

protected:
  void OnPaint(Canvas& canvas) override;
  void OnLayout() override;

private:
  float HeaderHeight() const;
  std::wstring heading = L"Choose a folder";
  bool kindSwitch = true;
  Widget* openButton = nullptr;
  Widget* headingRegion = nullptr;
  Widget* images = nullptr;
  Widget* videos = nullptr;
  std::array<Widget*, FolderTabCount> tabs{};
};

} // namespace wvista
