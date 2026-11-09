/************************************************************************
 *
 *  WVista - Product Descriptors
 *
 *  FILE:      product.cpp
 *
 *  PURPOSE:   The three descriptors and the rules derived from them. The
 *             executable-specific choice is in currentproduct.cpp so this
 *             file, and everything else, is compiled once.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#include "product.h"

#include "productnames.h"

namespace wvista {

namespace {

// WVista keeps the identity 1.x used: settings in .wvista, Applications\wvista.exe.
const Product Products[] = {
  { ProductId::WVista, L"" WVISTA_NAME_0, L"" WVISTA_DESCRIPTION_0, L"" WVISTA_EXECUTABLE_0 L".exe", L".wvista",
    L"WaveDSP.WVista", L"WaveDSP.WVista", L"", true, true },
  { ProductId::WinIPV, L"" WVISTA_NAME_1, L"" WVISTA_DESCRIPTION_1, L"" WVISTA_EXECUTABLE_1 L".exe", L".winipv",
    L"WaveDSP.WinIPV", L"WaveDSP.WinIPV", L"WinIPV opens images only. Open videos with WinVMP or WVista.", true, false },
  { ProductId::WinVMP, L"" WVISTA_NAME_2, L"" WVISTA_DESCRIPTION_2, L"" WVISTA_EXECUTABLE_2 L".exe", L".winvmp",
    L"WaveDSP.WinVMP", L"WaveDSP.WinVMP", L"WinVMP plays videos only. Open images with WinIPV or WVista.", false, true },
};

} // namespace

const Product& Product::For(ProductId id)
{
  return Products[static_cast<int>(id)];
}

bool Product::Supports(MediaKind kind) const
{
  return kind == MediaKind::Image ? images : videos;
}

MediaKind Product::Accept(MediaKind kind) const
{
  return Supports(kind) ? kind : DefaultKind();
}

std::vector<std::wstring> Product::Extensions() const
{
  std::vector<std::wstring> extensions;
  if (images) extensions = MediaFiles::Supported(MediaKind::Image);
  if (videos) {
    const std::vector<std::wstring> detected = MediaFiles::Supported(MediaKind::Video);
    extensions.insert(extensions.end(), detected.begin(), detected.end());
  }
  return extensions;
}

std::wstring Product::ProgId(MediaKind kind) const
{
  return std::wstring(progIdPrefix) + (kind == MediaKind::Image ? L".Image" : L".Video");
}

std::wstring Product::SettingsDirectory(const std::wstring& profile) const
{
  return CombinePath(profile, settingsFolder);
}

std::wstring Product::Title(const std::optional<std::wstring>& file) const
{
  return file ? FileName(*file) + L" - " + name : std::wstring(name);
}

std::wstring Product::Refusal(const std::wstring& path) const
{
  const std::optional<MediaKind> kind = MediaFiles::GetKind(path);
  const bool refused = kind && !Supports(*kind);
  return refused ? otherKindMessage : L"";
}

void Product::Normalize(ViewerSettings& settings) const
{
  settings.kind = Accept(settings.kind);
  const bool otherKind = settings.lastFile && !Refusal(*settings.lastFile).empty();
  if (otherKind) {
    settings.lastFile.reset();
    settings.lastFolder.reset();
    settings.position = 0;
  }
}

} // namespace wvista
