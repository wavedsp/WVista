/************************************************************************
 *
 *  WVista - Product Descriptors
 *
 *  FILE:      product.h
 *
 *  PURPOSE:   One code base builds three applications: WVista (images and
 *             videos), WinIPV (images only) and WinVMP (videos only).
 *             Everything that tells them apart - names, executable,
 *             settings folder, AppUserModelID, ProgIDs and the media kinds
 *             they accept - lives in a Product descriptor. Each executable
 *             links one definition of Product::Current() (currentproduct.cpp,
 *             compiled with its WVISTA_PRODUCT); the tests use Product::For.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#pragma once

#include "models.h"

#include <optional>
#include <string>
#include <vector>

namespace wvista {

enum class ProductId { WVista, WinIPV, WinVMP };

struct Product {
  ProductId id;
  const wchar_t* name;              // window titles, dialogs, Open with
  const wchar_t* description;       // About dialog subtitle
  const wchar_t* executable;        // file name in the install folder
  const wchar_t* settingsFolder;    // below %USERPROFILE%
  const wchar_t* appUserModelId;    // taskbar identity; shortcuts carry the same ID
  const wchar_t* progIdPrefix;      // ProgIDs are <prefix>.Image and <prefix>.Video
  const wchar_t* otherKindMessage;  // why a file of the unsupported kind is refused
  bool images;
  bool videos;

  static const Product& For(ProductId id);
  // The product this executable was built as.
  static const Product& Current();

  bool Supports(MediaKind kind) const;
  // Only WVista shows the Images / Videos switch.
  bool BothKinds() const { return images && videos; }
  MediaKind DefaultKind() const { return images ? MediaKind::Image : MediaKind::Video; }
  // kind when this product shows it, otherwise its default kind.
  MediaKind Accept(MediaKind kind) const;
  // The extensions the Open dialog offers: the detected lists for this product's kinds.
  // Open-with registration uses the static MediaFiles baseline instead.
  std::vector<std::wstring> Extensions() const;
  std::wstring ProgId(MediaKind kind) const;
  std::wstring SettingsDirectory(const std::wstring& profile) const;
  // "photo.jpg - WinIPV", or the product name without a file.
  std::wstring Title(const std::optional<std::wstring>& file) const;
  // Empty when path may be opened; otherwise the message to show. Folders and
  // unknown extensions are left to the normal checks.
  std::wstring Refusal(const std::wstring& path) const;
  // Settings written by another product (or edited by hand) may name the other kind.
  void Normalize(ViewerSettings& settings) const;
};

} // namespace wvista
