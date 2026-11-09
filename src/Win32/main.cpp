/************************************************************************
 *
 *  WVista - Entry point
 *
 *  FILE:      main.cpp
 *
 *  PURPOSE:   1.x App.OnStartup: parses "--settings-dir <dir>" and one
 *             optional file or folder, loads settings.json, detects the
 *             supported formats when needed (FormatProbe), applies the
 *             appearance and runs the main window's message loop. Every
 *             instance is independent; there is no single-instance check.
 *             Shared by WVista, WinIPV and WinVMP; Product::Current()
 *             supplies the settings folder, names and taskbar identity.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#include "formatprobe.h"
#include "graphics.h"
#include "mainwindow.h"
#include "product.h"
#include "theme.h"
#include "util.h"

#include <commctrl.h>
#include <objbase.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <thread>

using namespace wvista;

namespace {

struct Arguments {
  std::wstring settingsDirectory;
  std::optional<std::wstring> path;
};

/*****************************************************************************
 * ParseArguments
 *
 * Mirrors App.OnStartup, including its error texts.
 *
 *****************************************************************************/
Arguments ParseArguments()
{
  Arguments arguments;
  wchar_t profile[MAX_PATH]{};
  const DWORD length = GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH);
  arguments.settingsDirectory = Product::Current().SettingsDirectory(length > 0 && length < MAX_PATH ? profile : L".");
  int count = 0;
  wchar_t** values = CommandLineToArgvW(GetCommandLineW(), &count);
  if (!values) return arguments;
  std::wstring error;
  for (int i = 1; i < count && error.empty(); i++) {
    const std::wstring value = values[i];
    if (value == L"--settings-dir") {
      i++;
      if (i == count) error = L"--settings-dir requires a directory.";
      else arguments.settingsDirectory = FullPath(values[i]);
    }
    else if (!arguments.path) arguments.path = FullPath(value);
    else error = L"Open one file or folder per " + std::wstring(Product::Current().name) + L" instance.";
  }
  LocalFree(values);
  if (!error.empty()) throw AppError(error);
  return arguments;
}

void ShowStartupError(const std::wstring& message)
{
  const wchar_t* name = Product::Current().name;
  const std::wstring text = std::wstring(name) + L" could not start.\n\n" + message;
  MessageBoxW(nullptr, text.c_str(), name, MB_OK | MB_ICONERROR);
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
  const Product& product = Product::Current();
  // Before any window exists, so the taskbar groups the windows under the
  // same ID the installer's shortcuts carry; the three products share icons
  // and folder, and must still group and pin separately.
  SetCurrentProcessExplicitAppUserModelID(product.appUserModelId);
  std::thread warm([] { Gfx::WarmUp(); });
  const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
  INITCOMMONCONTROLSEX common{ sizeof(common), ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES | ICC_STANDARD_CLASSES };
  InitCommonControlsEx(&common);
  int exitCode = 0;
  try {
    const Arguments arguments = ParseArguments();
    SettingsStore store(arguments.settingsDirectory, product.name);
    ViewerSettings settings = store.Load();
    FormatProbe::Prepare(store, settings, product);
    product.Normalize(settings);
    Theme::Apply(settings.theme, settings.accent);
    MainWindow window(store, settings, arguments.path);
    window.Create();
    MSG message{};
    while (true) {
      const BOOL got = GetMessageW(&message, nullptr, 0, 0);
      if (got <= 0) break;
      const bool consumed = window.PreTranslate(message);
      if (consumed) continue;
      TranslateMessage(&message);
      DispatchMessageW(&message);
    }
    exitCode = static_cast<int>(message.wParam);
  }
  catch (const AppError& failure) {
    ShowStartupError(failure.Message());
    exitCode = 1;
  }
  catch (const std::exception& failure) {
    ShowStartupError(Widen(failure.what()));
    exitCode = 1;
  }
  warm.join();
  if (SUCCEEDED(com)) CoUninitialize();
  return exitCode;
}
