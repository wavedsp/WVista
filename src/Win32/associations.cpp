/************************************************************************
 *
 *  WVista - File associations
 *
 *  FILE:      associations.cpp
 *
 *  PURPOSE:   The "Open with" registration. 1.x wrote Applications\<exe>
 *             with its open command, icon and SupportedTypes, plus an
 *             OpenWithList entry per extension; those stay. Because three
 *             products now share one folder and icon, each also gets its
 *             own ProgIDs (<prefix>.Image / <prefix>.Video), OpenWithProgids
 *             entries and a Capabilities key listed in RegisteredApplications,
 *             so Open with and Default Apps show every product separately,
 *             each with only the extensions it opens.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#include "associations.h"

#include "models.h"
#include "product.h"
#include "util.h"

#include <shlobj.h>

namespace wvista::Associations {

namespace {

struct Key {
  HKEY handle = nullptr;
  Key() = default;
  Key(const Key&) = delete;
  Key& operator=(const Key&) = delete;
  ~Key() { if (handle) RegCloseKey(handle); }
};

void Check(LSTATUS status, const std::wstring& what)
{
  if (status != ERROR_SUCCESS) throw AppError(L"Could not write " + what + L": " + SystemMessage(static_cast<DWORD>(status)));
}

void CreateKey(HKEY parent, const std::wstring& name, Key& key)
{
  const LSTATUS status = RegCreateKeyExW(parent, name.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &key.handle, nullptr);
  Check(status, name);
}

void SetString(HKEY key, const wchar_t* name, const std::wstring& value)
{
  const DWORD bytes = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
  const LSTATUS status = RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()), bytes);
  Check(status, name && *name ? std::wstring(name) : std::wstring(L"(Default)"));
}

// OpenWithProgids entries carry no data; the value name is the ProgID.
void SetEmpty(HKEY key, const std::wstring& name)
{
  const LSTATUS status = RegSetValueExW(key, name.c_str(), 0, REG_NONE, nullptr, 0);
  Check(status, name);
}

} // namespace

std::wstring CapabilitiesPath(const Product& product)
{
  return std::wstring(L"Software\\WaveDSP\\") + product.name + L"\\Capabilities";
}

/*****************************************************************************
 * Associations::Register
 *
 * Only the product's own kinds are registered, so WinIPV never appears in
 * Open with for a video. Existing UserChoice keys are never touched.
 *
 *****************************************************************************/
void Register(HKEY software, const Product& product, const std::wstring& executable)
{
  const std::wstring open = L"\"" + executable + L"\" \"%1\"";
  const std::wstring iconPath = L"\"" + executable + L"\",0";
  Key classes;
  CreateKey(software, L"Classes", classes);

  Key app;
  CreateKey(classes.handle, std::wstring(L"Applications\\") + product.executable, app);
  SetString(app.handle, L"FriendlyAppName", product.name);
  Key command;
  CreateKey(app.handle, L"shell\\open\\command", command);
  SetString(command.handle, L"", open);
  Key icon;
  CreateKey(app.handle, L"DefaultIcon", icon);
  SetString(icon.handle, L"", iconPath);
  Key types;
  CreateKey(app.handle, L"SupportedTypes", types);

  for (const MediaKind kind : { MediaKind::Image, MediaKind::Video }) {
    if (!product.Supports(kind)) continue;
    Key progId;
    CreateKey(classes.handle, product.ProgId(kind), progId);
    SetString(progId.handle, L"", std::wstring(product.name) + (kind == MediaKind::Image ? L" image" : L" video"));
    Key progIcon;
    CreateKey(progId.handle, L"DefaultIcon", progIcon);
    SetString(progIcon.handle, L"", iconPath);
    Key progCommand;
    CreateKey(progId.handle, L"shell\\open\\command", progCommand);
    SetString(progCommand.handle, L"", open);
  }

  // Under software, not classes: Default Apps reads RegisteredApplications from the hive root.
  const std::wstring capabilitiesPath = CapabilitiesPath(product);
  Key capabilities;
  CreateKey(software, capabilitiesPath.substr(std::wstring(L"Software\\").size()), capabilities);
  SetString(capabilities.handle, L"ApplicationName", product.name);
  SetString(capabilities.handle, L"ApplicationDescription", product.description);
  SetString(capabilities.handle, L"ApplicationIcon", iconPath);
  Key fileAssociations;
  CreateKey(capabilities.handle, L"FileAssociations", fileAssociations);

  for (const MediaKind kind : { MediaKind::Image, MediaKind::Video }) {
    if (!product.Supports(kind)) continue;
    const std::wstring progId = product.ProgId(kind);
    for (const std::wstring& extension : kind == MediaKind::Image ? MediaFiles::ImageExtensions : MediaFiles::VideoExtensions) {
      SetString(types.handle, extension.c_str(), L"");
      Key openWith;
      CreateKey(classes.handle, extension + L"\\OpenWithList\\" + product.executable, openWith);
      Key progIds;
      CreateKey(classes.handle, extension + L"\\OpenWithProgids", progIds);
      SetEmpty(progIds.handle, progId);
      SetString(fileAssociations.handle, extension.c_str(), progId);
    }
  }

  Key registered;
  CreateKey(software, L"RegisteredApplications", registered);
  SetString(registered.handle, product.name, capabilitiesPath);
}

void Register(const Product& product, const std::wstring& executable)
{
  const std::wstring full = FullPath(executable);
  if (!FileExists(full)) throw AppError(std::wstring(product.name) + L" executable was not found.", AppError::Kind::NotFound);
  Key software;
  CreateKey(HKEY_CURRENT_USER, L"Software", software);
  Register(software.handle, product, full);
  SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

} // namespace wvista::Associations