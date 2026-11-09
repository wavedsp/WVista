/************************************************************************
 *
 *  WVista - Shared Helpers
 *
 *  FILE:      util.cpp
 *
 *  PURPOSE:   String, path and error helpers. See util.h.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#include "util.h"

#include <algorithm>
#include <charconv>

namespace wvista {

// ===================== Strings =======================

/*****************************************************************************
 * Widen
 *
 * UTF-8 to UTF-16. Invalid sequences become U+FFFD instead of failing, since
 * the input is file content (settings, metadata) that may be damaged.
 *
 *****************************************************************************/
std::wstring Widen(std::string_view utf8)
{
  if (utf8.empty()) return {};
  const int length = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
  std::wstring result(static_cast<size_t>(length), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), result.data(), length);
  return result;
}

/*****************************************************************************
 * Narrow
 *
 * UTF-16 to UTF-8, the encoding of settings.json and of every libmpv string.
 *
 *****************************************************************************/
std::string Narrow(std::wstring_view text)
{
  if (text.empty()) return {};
  const int length = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
  std::string result(static_cast<size_t>(length), '\0');
  WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), length, nullptr, nullptr);
  return result;
}

/*****************************************************************************
 * EqualsIgnoreCase
 *
 * .NET's OrdinalIgnoreCase: simple upper-casing per UTF-16 unit, no locale.
 *
 *****************************************************************************/
bool EqualsIgnoreCase(std::wstring_view a, std::wstring_view b)
{
  if (a.size() != b.size()) return false;
  if (a.empty()) return true;
  return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}

bool EndsWithIgnoreCase(std::wstring_view text, std::wstring_view suffix)
{
  return text.size() >= suffix.size() && EqualsIgnoreCase(text.substr(text.size() - suffix.size()), suffix);
}

static std::wstring MapCase(std::wstring_view text, DWORD flags)
{
  if (text.empty()) return {};
  std::wstring result(text.size(), L'\0');
  LCMapStringEx(LOCALE_NAME_INVARIANT, flags, text.data(), static_cast<int>(text.size()),
    result.data(), static_cast<int>(result.size()), nullptr, nullptr, 0);
  return result;
}

std::wstring ToUpperInvariant(std::wstring_view text) { return MapCase(text, LCMAP_UPPERCASE); }
std::wstring ToLowerInvariant(std::wstring_view text) { return MapCase(text, LCMAP_LOWERCASE); }

std::wstring FormatThousands(uint64_t value)
{
  std::wstring digits = std::to_wstring(value);
  std::wstring result;
  for (size_t i = 0; i < digits.size(); ++i) {
    if (i > 0 && (digits.size() - i) % 3 == 0) result += L',';
    result += digits[i];
  }
  return result;
}

/*****************************************************************************
 * FormatDouble
 *
 * Shortest text that reads back as the same double, with .NET's upper-case
 * exponent, so settings.json numbers match what System.Text.Json wrote.
 *
 *****************************************************************************/
std::wstring FormatDouble(double value)
{
  char buffer[64];
  const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
  std::string text(buffer, result.ptr);
  std::replace(text.begin(), text.end(), 'e', 'E');
  return Widen(text);
}

std::wstring Trim(std::wstring_view text)
{
  const auto first = text.find_first_not_of(L" \t\r\n");
  if (first == std::wstring_view::npos) return {};
  const auto last = text.find_last_not_of(L" \t\r\n");
  return std::wstring(text.substr(first, last - first + 1));
}

// ===================== Paths =======================

/*****************************************************************************
 * FullPath
 *
 * Path.GetFullPath: resolves relative parts against the current directory.
 * Throws for an empty or malformed path, as .NET did.
 *
 *****************************************************************************/
std::wstring FullPath(std::wstring_view path)
{
  if (path.empty()) throw AppError(L"The path is empty.", AppError::Kind::Argument);
  const std::wstring input(path);
  const DWORD length = GetFullPathNameW(input.c_str(), 0, nullptr, nullptr);
  if (length == 0) throw AppError(L"The path is not valid: " + input, AppError::Kind::Argument);
  std::wstring result(length, L'\0');
  const DWORD written = GetFullPathNameW(input.c_str(), length, result.data(), nullptr);
  result.resize(written);
  return result;
}

std::wstring FileName(std::wstring_view path)
{
  const auto slash = path.find_last_of(L"\\/:");
  return std::wstring(slash == std::wstring_view::npos ? path : path.substr(slash + 1));
}

/*****************************************************************************
 * DirectoryName
 *
 * Path.GetDirectoryName for full paths: "C:\a\b.png" -> "C:\a",
 * "C:\a" -> "C:\", "C:\" -> "" (no parent).
 *
 *****************************************************************************/
std::wstring DirectoryName(std::wstring_view path)
{
  const auto slash = path.find_last_of(L"\\/");
  if (slash == std::wstring_view::npos) return {};
  if (slash + 1 == path.size() && (slash == 2 && path.size() == 3 && path[1] == L':')) return {};
  if (slash == 2 && path[1] == L':') return std::wstring(path.substr(0, 3));
  // UNC share root "\\server\share" has no parent
  if (path.size() > 2 && path[0] == L'\\' && path[1] == L'\\') {
    const auto server = path.find_first_of(L"\\/", 2);
    if (server == std::wstring_view::npos || server >= slash) return {};
  }
  return std::wstring(path.substr(0, slash));
}

std::wstring Extension(std::wstring_view path)
{
  const std::wstring name = FileName(path);
  const auto dot = name.find_last_of(L'.');
  return dot == std::wstring::npos ? std::wstring() : name.substr(dot);
}

std::wstring CombinePath(std::wstring_view directory, std::wstring_view name)
{
  std::wstring result(directory);
  if (!result.empty() && result.back() != L'\\' && result.back() != L'/') result += L'\\';
  result += name;
  return result;
}

std::wstring TrimEndingSeparator(std::wstring_view path)
{
  std::wstring result(path);
  while (result.size() > 3 && (result.back() == L'\\' || result.back() == L'/')) result.pop_back();
  return result;
}

bool DirectoryExists(const std::wstring& path)
{
  const DWORD attributes = GetFileAttributesW(path.c_str());
  return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool FileExists(const std::wstring& path)
{
  const DWORD attributes = GetFileAttributesW(path.c_str());
  return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

std::wstring ExecutableDirectory()
{
  std::wstring path(MAX_PATH, L'\0');
  for (;;) {
    const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (length < path.size()) {
      path.resize(length);
      break;
    }
    path.resize(path.size() * 2);
  }
  return DirectoryName(path);
}

// ===================== Win32 =======================

std::wstring SystemMessage(DWORD error)
{
  wchar_t* buffer = nullptr;
  const DWORD length = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
    nullptr, error, 0, reinterpret_cast<wchar_t*>(&buffer), 0, nullptr);
  std::wstring text = length ? Trim(std::wstring_view(buffer, length)) : L"Error " + std::to_wstring(error) + L".";
  LocalFree(buffer);
  return text;
}

void ThrowFileError(DWORD error, const std::wstring& path)
{
  switch (error) {
  case ERROR_FILE_NOT_FOUND:
    throw AppError(L"Could not find file '" + path + L"'.", AppError::Kind::NotFound);
  case ERROR_PATH_NOT_FOUND:
  case ERROR_INVALID_NAME:
  case ERROR_BAD_NETPATH:
  case ERROR_DIRECTORY:
    throw AppError(L"Could not find a part of the path '" + path + L"'.", AppError::Kind::NotFound);
  case ERROR_ACCESS_DENIED:
    throw AppError(L"Access to the path '" + path + L"' is denied.");
  case ERROR_SHARING_VIOLATION:
  case ERROR_LOCK_VIOLATION:
    throw AppError(L"The process cannot access the file '" + path + L"' because it is being used by another process.");
  default:
    throw AppError(SystemMessage(error) + L" : '" + path + L"'");
  }
}

} // namespace wvista
