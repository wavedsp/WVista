/************************************************************************
 *
 *  WVista - About dialog
 *
 *  FILE:      about.h
 *
 *  PURPOSE:   The modal "About WVista" window (1.x AboutDialog.cs).
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#pragma once

#include <windows.h>

namespace wvista {

void ShowAbout(HWND owner);

// The Help Topics window for the current product.
void ShowHelpTopics(HWND owner);

} // namespace wvista
