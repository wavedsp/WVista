/************************************************************************
 *
 *  WVista - File associations
 *
 *  FILE:      associations.h
 *
 *  PURPOSE:   Registers a product in Explorer's "Open with" list for every
 *             extension it opens under HKCU\Software\Classes, as 1.x's
 *             FileAssociations.cs did, and in Default Apps through its
 *             Capabilities, without touching the user's default apps.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#pragma once

#include <windows.h>

#include <string>

namespace wvista {
struct Product;
}

namespace wvista::Associations {

// Writes under HKCU\Software and notifies the shell. Throws AppError.
void Register(const Product& product, const std::wstring& executable);
// Writes Classes\..., WaveDSP\<name>\Capabilities and RegisteredApplications
// below software (HKCU\Software, or a scratch key in the tests).
void Register(HKEY software, const Product& product, const std::wstring& executable);
// "Software\WaveDSP\<name>\Capabilities", the RegisteredApplications value.
std::wstring CapabilitiesPath(const Product& product);

} // namespace wvista::Associations
