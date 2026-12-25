/************************************************************************
 *
 *  WVista - ImageMagick Decoding
 *
 *  FILE:      magick.cpp
 *
 *  PURPOSE:   HEIC, AVIF, JPEG XL, WebP, OpenEXR, Radiance HDR and every
 *             image WIC must not take are decoded by ImageMagick 7
 *             (Q16-HDRI, MagickCore C API). The DLL set lives in the
 *             imagemagick folder next to wvista.exe and is delay-loaded:
 *             nothing of it is mapped until the first such image or the
 *             first metadata read, so startup costs the same as a WIC-only
 *             viewer. The decode steps, limits and texts follow the 1.x
 *             Magick.NET code one for one.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#include "imageloader.h"
#include "sdrcolor.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <optional>

#pragma warning(push)
#pragma warning(disable : 4100 4244 4267 4018 4201 4127 4245 4505)
#include <MagickCore/MagickCore.h>
#pragma warning(pop)

namespace wvista {

namespace {

std::once_flag loadOnce;
std::atomic<bool> loaded{ false };
std::wstring loadError;
std::wstring installDirectory;
bool embeddedInstall = false;
std::vector<uint8_t> srgbProfile;

void SetCrtEnvironment(HMODULE crt, const wchar_t* name, const std::wstring& value)
{
  using PutEnv = int(__cdecl*)(const wchar_t*, const wchar_t*);
  auto put = reinterpret_cast<PutEnv>(GetProcAddress(crt, "_wputenv_s"));
  if (put) put(name, value.c_str());
}

std::optional<std::wstring> EnvironmentValue(const wchar_t* name)
{
  const DWORD size = GetEnvironmentVariableW(name, nullptr, 0);
  if (size == 0) return std::nullopt;
  std::wstring value(size, L'\0');
  value.resize(GetEnvironmentVariableW(name, value.data(), size));
  return value;
}

// Maps every CORE_RL_* DLL, so the coder modules find them already loaded
// instead of through SetDllDirectory.
void PreloadDelegates(const std::wstring& directory)
{
  WIN32_FIND_DATAW found{};
  const HANDLE search = FindFirstFileW(CombinePath(directory, L"CORE_RL_*.dll").c_str(), &found);
  if (search == INVALID_HANDLE_VALUE) return;
  do {
    LoadLibraryExW(CombinePath(directory, found.cFileName).c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
  } while (FindNextFileW(search, &found));
  FindClose(search);
}

// Reads what ImageMagick otherwise looks up through MAGICK_* on first use:
// every coder module, the messages and the colour names. GetMagickInfo("*")
// loads no module here, so each is asked for by name.
void PreloadModules(const std::wstring& coders)
{
  constexpr std::wstring_view Prefix = L"IM_MOD_RL_", Suffix = L"_.dll";
  ExceptionInfo* exception = AcquireExceptionInfo();
  WIN32_FIND_DATAW found{};
  const HANDLE search = FindFirstFileW(CombinePath(coders, L"IM_MOD_RL_*_.dll").c_str(), &found);
  if (search != INVALID_HANDLE_VALUE) {
    do {
      const std::wstring file = found.cFileName;
      const std::wstring coder = file.substr(Prefix.size(), file.size() - Prefix.size() - Suffix.size());
      GetMagickInfo(Narrow(ToUpperInvariant(coder)).c_str(), exception);
    } while (FindNextFileW(search, &found));
    FindClose(search);
  }
  GetLocaleInfo_("*", exception);
  GetColorInfo("*", exception);
  DestroyExceptionInfo(exception);
}

/*****************************************************************************
 * LoadMagick
 *
 * ImageMagick finds its coder modules and XML configuration through
 * MAGICK_* environment variables (there is no registry entry for a private
 * copy). MagickCore reads them from the Win32 block; a delegate may use the
 * shared UCRT's getenv, whose copy of the environment may already exist, so
 * the variables go into both. SetDllDirectory lets the coder modules in
 * modules\coders find the CORE_RL_* delegate DLLs one level up.
 *
 * An embedded load must leave no trace in the host, whose child processes
 * inherit the environment: the delegates and the modules are loaded up front
 * and the variables, which later lookups would need, are restored.
 *
 *****************************************************************************/
void LoadMagick()
{
  const std::wstring directory = installDirectory.empty() ? CombinePath(ExecutableDirectory(), L"imagemagick") : installDirectory;
  const std::wstring core = CombinePath(directory, L"CORE_RL_MagickCore_.dll");
  const std::wstring coders = CombinePath(directory, L"modules\\coders");
  const std::pair<const wchar_t*, std::wstring> variables[] = {
    { L"MAGICK_HOME", directory }, { L"MAGICK_CODER_MODULE_PATH", coders }, { L"MAGICK_CONFIGURE_PATH", directory } };
  std::vector<std::optional<std::wstring>> before;
  for (const auto& [name, value] : variables) {
    before.push_back(EnvironmentValue(name));
    SetEnvironmentVariableW(name, value.c_str());
  }
  if (embeddedInstall) PreloadDelegates(directory);
  else SetDllDirectoryW(directory.c_str());
  HMODULE module = LoadLibraryExW(core.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
  const DWORD error = GetLastError();
  HMODULE crt = module && !embeddedInstall ? GetModuleHandleW(L"ucrtbase.dll") : nullptr;
  if (crt) {
    for (const auto& [name, value] : variables) SetCrtEnvironment(crt, name, value);
  }
  if (module) {
    MagickCoreGenesis(Narrow(core).c_str(), MagickFalse);
    if (embeddedInstall) PreloadModules(coders);
  }
  if (embeddedInstall) {
    for (size_t i = 0; i < before.size(); i++) SetEnvironmentVariableW(variables[i].first, before[i] ? before[i]->c_str() : nullptr);
  }
  if (!module) {
    loadError = L"The bundled ImageMagick decoder could not be loaded: " + SystemMessage(error);
    return;
  }
  SetMagickResourceLimit(MemoryResource, 512ull * 1024 * 1024);
  SetMagickResourceLimit(DiskResource, 0);
  SetMagickResourceLimit(WidthResource, 32768);
  SetMagickResourceLimit(HeightResource, 32768);
  SetMagickResourceLimit(ThreadResource, 2);
  // The IEC 61966-2.1 sRGB profile Windows ships is the one Magick.NET's
  // ColorProfiles.SRGB carries, so conversions match 1.x; ImageMagick's own
  // sRGB.icc is the v4 perceptual-preference profile, which clips saturated
  // darks (an sRGB-tagged 0x20 red channel became 0).
  wchar_t windows[MAX_PATH] = {};
  GetWindowsDirectoryW(windows, MAX_PATH);
  for (const std::wstring& candidate : { CombinePath(windows, L"System32\\spool\\drivers\\color\\sRGB Color Space Profile.icm"),
         CombinePath(directory, L"sRGB.icc") }) {
    try {
      srgbProfile = ReadFileBytes(candidate);
    } catch (const AppError&) {
      srgbProfile.clear();
    }
    if (!srgbProfile.empty()) break;
  }
  loaded = true;
}

void EnsureLoaded()
{
  std::call_once(loadOnce, LoadMagick);
  if (!loaded) throw AppError(loadError, AppError::Kind::NotSupported);
}

// ===================== RAII =======================

struct ExceptionDeleter {
  void operator()(ExceptionInfo* p) const noexcept { DestroyExceptionInfo(p); }
};
struct InfoDeleter {
  void operator()(ImageInfo* p) const noexcept { DestroyImageInfo(p); }
};
struct ImageDeleter {
  void operator()(Image* p) const noexcept { DestroyImageList(p); }
};
using ExceptionPtr = std::unique_ptr<ExceptionInfo, ExceptionDeleter>;
using InfoPtr = std::unique_ptr<ImageInfo, InfoDeleter>;
using ImagePtr = std::unique_ptr<Image, ImageDeleter>;

// Errors and worse fail the operation, as Magick.NET threw for them;
// warnings (a truncated EXIF block, an unknown chunk) are ignored.
void ThrowOnError(ExceptionInfo* exception)
{
  if (exception->severity < ErrorException) return;
  std::string text = exception->reason ? exception->reason : "ImageMagick error";
  if (exception->description && *exception->description) text += std::string(" `") + exception->description + "'";
  throw AppError(Widen(text), AppError::Kind::InvalidData);
}

ImagePtr Checked(Image* image, ExceptionInfo* exception)
{
  ImagePtr owned(image);
  ThrowOnError(exception);
  if (!owned) throw AppError(L"The image decoder returned no image.", AppError::Kind::InvalidData);
  return owned;
}

InfoPtr ReadInfo(const std::wstring& format)
{
  InfoPtr info(CloneImageInfo(nullptr));
  const std::string magick = Narrow(ToUpperInvariant(format));
  strncpy_s(info->magick, magick.c_str(), _TRUNCATE);
  const std::string filename = magick + ":";
  strncpy_s(info->filename, filename.c_str(), _TRUNCATE);
  info->number_scenes = 1;
  info->scene = 0;
  return info;
}

// The Magick.NET MagickFormat name for the coder that read the image.
std::wstring FormatName(const Image* image)
{
  static const std::pair<const char*, const wchar_t*> names[] = { { "JPEG", L"Jpeg" }, { "PNG", L"Png" }, { "PNG8", L"Png8" },
    { "PNG24", L"Png24" }, { "PNG32", L"Png32" }, { "PNG48", L"Png48" }, { "PNG64", L"Png64" }, { "GIF", L"Gif" },
    { "GIF87", L"Gif87" }, { "BMP", L"Bmp" }, { "BMP2", L"Bmp2" }, { "BMP3", L"Bmp3" }, { "TIFF", L"Tiff" },
    { "TIFF64", L"Tiff64" }, { "WEBP", L"WebP" }, { "AVIF", L"Avif" }, { "HEIC", L"Heic" }, { "HEIF", L"Heif" },
    { "JXL", L"Jxl" }, { "EXR", L"Exr" }, { "HDR", L"Hdr" }, { "PSD", L"Psd" } };
  for (const auto& [magick, name] : names) {
    if (_stricmp(image->magick, magick) == 0) return name;
  }
  std::wstring fallback = ToLowerInvariant(Widen(image->magick));
  if (!fallback.empty()) fallback[0] = ToUpperInvariant(fallback.substr(0, 1))[0];
  return fallback;
}

std::vector<uint8_t> ProfileBytes(const Image* image, const char* name)
{
  const StringInfo* profile = GetImageProfile(image, name);
  if (!profile) return {};
  const unsigned char* datum = GetStringInfoDatum(profile);
  return std::vector<uint8_t>(datum, datum + GetStringInfoLength(profile));
}

std::vector<uint8_t> ColorProfileBytes(const Image* image)
{
  std::vector<uint8_t> icc = ProfileBytes(image, "icc");
  if (icc.empty()) icc = ProfileBytes(image, "icm");
  return icc;
}

uint8_t ToByte(double value)
{
  return static_cast<uint8_t>(std::lround(std::clamp(value, 0.0, 1.0) * 255));
}

void ThrowIfFormatUnsupported(const ImageColor& color)
{
  if (color.primaries != 1 && color.primaries != 2 && color.primaries != 9 && color.primaries != 12)
    throw AppError(L"Image color primaries " + std::to_wstring(color.primaries) + L" need an ICC profile.", AppError::Kind::NotSupported);
}

} // namespace

bool Magick::IsLoaded()
{
  return loaded.load();
}

void Magick::SetDirectory(const std::wstring& directory, bool embedded)
{
  installDirectory = directory;
  embeddedInstall = embedded;
}

bool Magick::HasCoder(const std::wstring& coder)
{
  const std::wstring directory = installDirectory.empty() ? CombinePath(ExecutableDirectory(), L"imagemagick") : installDirectory;
  return FileExists(CombinePath(directory, L"modules\\coders\\IM_MOD_RL_" + coder + L"_.dll"));
}

void Magick::Load()
{
  EnsureLoaded();
}

/*****************************************************************************
 * Magick::Decode
 *
 * Ping for the size limits, read the first frame (JPEGs at a reduced DCT
 * size when that is enough), orient, shrink to the view, convert colour.
 * SDR sRGB/BT.709 content is exported as 8-bit BGRA directly; everything
 * else goes through float RGBA and the 1.x SDR tone mapper.
 *
 *****************************************************************************/
std::shared_ptr<ImageFrame> Magick::Decode(const std::vector<uint8_t>& data, const std::wstring& format, int width, int height,
  bool actualSize, const CancelToken& token)
{
  EnsureLoaded();
  ExceptionPtr exception(AcquireExceptionInfo());
  InfoPtr info = ReadInfo(format);
  ImagePtr pinged = Checked(PingBlob(info.get(), data.data(), data.size(), exception.get()), exception.get());
  int originalWidth = static_cast<int>(pinged->columns);
  int originalHeight = static_cast<int>(pinged->rows);
  const unsigned depth = static_cast<unsigned>(pinged->depth);
  pinged.reset();
  const int64_t pixels = static_cast<int64_t>(originalWidth) * originalHeight;
  if (pixels > 100'000'000) throw AppError(L"Images above 100 megapixels are not supported in this first release.", AppError::Kind::InvalidData);
  if (actualSize && pixels > 24'000'000) throw AppError(L"1:1 display is limited to 24 megapixels. Use Fit for this image.", AppError::Kind::InvalidData);
  if (!actualSize && (originalWidth > width || originalHeight > height)) {
    const std::string size = std::to_string(width) + "x" + std::to_string(height);
    SetImageOption(info.get(), "jpeg:size", size.c_str());
  }
  ThrowIfCancelled(token);
  ImagePtr image = Checked(BlobToImage(info.get(), data.data(), data.size(), exception.get()), exception.get());
  ThrowIfCancelled(token);
  const OrientationType orientation = image->orientation;
  if (orientation == LeftTopOrientation || orientation == RightTopOrientation || orientation == RightBottomOrientation ||
    orientation == LeftBottomOrientation)
    std::swap(originalWidth, originalHeight);
  image = Checked(AutoOrientImage(image.get(), orientation, exception.get()), exception.get());

  const char* cicpText = GetImageProperty(image.get(), "heic:cicp", exception.get());
  ImageColor color = ImageColor::Parse(cicpText ? cicpText : "");
  const std::vector<uint8_t> cicp = ProfileBytes(image.get(), "cicp");
  if (cicp.size() >= 2) color = ImageColor{ cicp[0], cicp[1] };
  if (format == L"Exr" || format == L"Hdr") color = ImageColor{ 1, 8 };
  if (!actualSize) {
    const double scale = std::min(static_cast<double>(width) / image->columns, static_cast<double>(height) / image->rows);
    if (scale < 1) {
      const size_t columns = std::max<size_t>(1, static_cast<size_t>(std::floor(image->columns * scale + 0.5)));
      const size_t rows = std::max<size_t>(1, static_cast<size_t>(std::floor(image->rows * scale + 0.5)));
      image = Checked(ResizeImage(image.get(), columns, rows, UndefinedFilter, exception.get()), exception.get());
    }
  }
  std::wstring description;
  const std::vector<uint8_t> icc = color.IsHdr() ? std::vector<uint8_t>() : ColorProfileBytes(image.get());
  if (!icc.empty() && !srgbProfile.empty()) {
    const std::wstring name = Trim(Metadata::IccDescription(icc.data(), icc.size()));
    description = (name.empty() ? L"Embedded profile" : name) + L" -> sRGB (ICC)";
    ProfileImage(image.get(), "icc", srgbProfile.data(), srgbProfile.size(), exception.get());
    ThrowOnError(exception.get());
    color = ImageColor{ 1, 13 };
  } else if (color.IsHdr()) {
    description = std::wstring(color.transfer == 16 ? L"PQ" : color.transfer == 18 ? L"HLG" : L"Linear HDR") + L" -> sRGB / 100-nit SDR";
  } else {
    description = L"SDR -> sRGB | primaries " + std::to_wstring(color.primaries) + L", transfer " + std::to_wstring(color.transfer);
  }
  ThrowIfCancelled(token);
  if (image->colorspace == CMYKColorspace || image->colorspace == GRAYColorspace) {
    TransformImageColorspace(image.get(), sRGBColorspace, exception.get());
    ThrowOnError(exception.get());
  }
  SetImageType(image.get(), TrueColorAlphaType, exception.get());
  ThrowOnError(exception.get());

  auto frame = std::make_shared<ImageFrame>();
  frame->pixelWidth = static_cast<int>(image->columns);
  frame->pixelHeight = static_cast<int>(image->rows);
  const size_t count = image->columns * image->rows;
  frame->bgra.resize(count * 4);
  const bool plainSdr = !color.IsHdr() && (color.primaries == 1 || color.primaries == 2) && (color.transfer == 2 || color.transfer == 13);
  if (plainSdr) {
    ExportImagePixels(image.get(), 0, 0, image->columns, image->rows, "BGRA", CharPixel, frame->bgra.data(), exception.get());
    ThrowOnError(exception.get());
  } else {
    ThrowIfFormatUnsupported(color);
    std::vector<float> values(count * 4);
    ExportImagePixels(image.get(), 0, 0, image->columns, image->rows, "RGBA", FloatPixel, values.data(), exception.get());
    ThrowOnError(exception.get());
    for (size_t i = 0, p = 0; i < values.size(); i += 4, p += 4) {
      if ((p & 0xFFFF) == 0) ThrowIfCancelled(token);
      const Rgb rgb = SdrColor::Convert(values[i], values[i + 1], values[i + 2], color);
      frame->bgra[p] = ToByte(rgb.b);
      frame->bgra[p + 1] = ToByte(rgb.g);
      frame->bgra[p + 2] = ToByte(rgb.r);
      frame->bgra[p + 3] = ToByte(values[i + 3]);
    }
  }
  ThrowIfCancelled(token);
  Premultiply(frame->bgra);
  frame->width = originalWidth;
  frame->height = originalHeight;
  frame->depth = depth;
  frame->format = FormatName(image.get());
  frame->colorDescription = description;
  frame->toneMapped = color.IsHdr();
  frame->fileSize = static_cast<int64_t>(data.size());
  return frame;
}

/*****************************************************************************
 * Magick::ReadMetadata
 *
 * The rows Magick.NET's ping produced in 1.x: basic image facts, EXIF, IPTC,
 * coder properties, ICC description, XMP, then every profile's size.
 *
 *****************************************************************************/
std::vector<MediaDetail> Magick::ReadMetadata(const std::wstring& path, const CancelToken& token)
{
  EnsureLoaded();
  const std::vector<uint8_t> data = ReadFileBytes(path);
  const std::wstring format = DetectFormat(data.data(), data.size(), path);
  ExceptionPtr exception(AcquireExceptionInfo());
  InfoPtr info = ReadInfo(format);
  ImagePtr image = Checked(PingBlob(info.get(), data.data(), data.size(), exception.get()), exception.get());
  ThrowIfCancelled(token);
  const char* orientation = CommandOptionToMnemonic(MagickOrientationOptions, image->orientation);
  const char* colorspace = CommandOptionToMnemonic(MagickColorspaceOptions, image->colorspace);
  std::vector<MediaDetail> details = {
    { L"Image / Format", FormatName(image.get()) },
    { L"Image / Stored dimensions", std::to_wstring(image->columns) + L" x " + std::to_wstring(image->rows) },
    { L"Image / Bit depth", std::to_wstring(image->depth) },
    { L"Image / Orientation", Widen(orientation ? orientation : "Undefined") },
    { L"Image / Color space", Widen(colorspace ? colorspace : "Undefined") },
  };
  const std::vector<uint8_t> exif = ProfileBytes(image.get(), "exif");
  for (auto& row : Metadata::ReadExif(exif.data(), exif.size())) details.push_back(std::move(row));
  ThrowIfCancelled(token);
  const std::vector<uint8_t> iptc = ProfileBytes(image.get(), "iptc");
  for (auto& row : Metadata::ReadIptc(iptc.data(), iptc.size())) details.push_back(std::move(row));
  std::vector<std::wstring> names;
  ResetImagePropertyIterator(image.get());
  for (const char* name = GetNextImageProperty(image.get()); name; name = GetNextImageProperty(image.get())) names.push_back(Widen(name));
  std::stable_sort(names.begin(), names.end(), [](const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(), static_cast<int>(a.size()), b.c_str(), static_cast<int>(b.size()), TRUE) == CSTR_LESS_THAN;
  });
  for (const std::wstring& name : names) {
    const char* value = GetImageProperty(image.get(), Narrow(name).c_str(), exception.get());
    details.push_back({ L"Image / " + name, Widen(value ? value : "") });
  }
  const std::vector<uint8_t> icc = ColorProfileBytes(image.get());
  if (!icc.empty()) details.push_back({ L"ICC / Description", Metadata::IccDescription(icc.data(), icc.size()) });
  const std::vector<uint8_t> xmp = ProfileBytes(image.get(), "xmp");
  if (!xmp.empty()) {
    for (auto& row : Metadata::ReadXmp(xmp.data(), xmp.size())) details.push_back(std::move(row));
  }
  ThrowIfCancelled(token);
  ResetImageProfileIterator(image.get());
  for (const char* name = GetNextImageProfile(image.get()); name; name = GetNextImageProfile(image.get())) {
    const StringInfo* profile = GetImageProfile(image.get(), name);
    const size_t length = profile ? GetStringInfoLength(profile) : 0;
    details.push_back({ L"Profile / " + Widen(name), FormatThousands(length) + L" bytes" });
  }
  return details;
}

} // namespace wvista
