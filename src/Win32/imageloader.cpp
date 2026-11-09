/************************************************************************
 *
 *  WVista - Image Decoding
 *
 *  FILE:      imageloader.cpp
 *
 *  PURPOSE:   Format detection, the WIC fast path and the decode cache.
 *             The rules for which files WIC may take are the 1.x rules:
 *             WIC only gets content it renders exactly (8-bit, SDR); any
 *             WIC failure falls back to ImageMagick instead of failing.
 *             GIF and 8-bit TIFF are new to the WIC path in 2.0 so that
 *             browsing them does not load ImageMagick either.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#include "imageloader.h"

#include <propvarutil.h>
#include <wincodec.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace wvista {

namespace {

struct ComRelease {
  void operator()(IUnknown* p) const noexcept { if (p) p->Release(); }
};
template <typename T> using ComPtr = std::unique_ptr<T, ComRelease>;

// Any failure in the WIC path; the caller retries with ImageMagick.
struct WicFailed {
  HRESULT hr;
};

void Check(HRESULT hr)
{
  if (FAILED(hr)) throw WicFailed{ hr };
}

template <typename T>
ComPtr<T> Take(T* raw)
{
  return ComPtr<T>(raw);
}

IWICImagingFactory* Factory()
{
  // WIC factories are free-threaded; one instance serves every worker.
  static IWICImagingFactory* factory = [] {
    IWICImagingFactory* created = nullptr;
    const HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&created));
    return SUCCEEDED(hr) ? created : nullptr;
  }();
  if (!factory) throw WicFailed{ E_NOINTERFACE };
  return factory;
}

[[noreturn]] void TooLarge()
{
  throw AppError(L"Images above 100 megapixels are not supported in this first release.", AppError::Kind::InvalidData);
}

[[noreturn]] void TooLargeForActualSize()
{
  throw AppError(L"1:1 display is limited to 24 megapixels. Use Fit for this image.", AppError::Kind::InvalidData);
}

bool StartsWith(const uint8_t* data, size_t length, const void* prefix, size_t count)
{
  return length >= count && memcmp(data, prefix, count) == 0;
}

uint32_t BigEndian32(const uint8_t* p)
{
  return static_cast<uint32_t>(p[0]) << 24 | static_cast<uint32_t>(p[1]) << 16 | static_cast<uint32_t>(p[2]) << 8 | p[3];
}

std::wstring FormatFromExtension(const std::wstring& path)
{
  const std::wstring extension = ToLowerInvariant(Extension(path));
  if (extension == L".jpg" || extension == L".jpeg" || extension == L".jpe" || extension == L".jfif") return L"Jpeg";
  if (extension == L".heic" || extension == L".heif") return L"Heic";
  if (extension == L".avif") return L"Avif";
  if (extension == L".png") return L"Png";
  if (extension == L".bmp") return L"Bmp";
  if (extension == L".webp") return L"WebP";
  if (extension == L".gif") return L"Gif";
  if (extension == L".tif" || extension == L".tiff") return L"Tiff";
  if (extension == L".jxl") return L"Jxl";
  if (extension == L".hdr") return L"Hdr";
  if (extension == L".exr") return L"Exr";
  if (extension == L".psd") return L"Psd";
  throw AppError(L"This image file extension is not supported.", AppError::Kind::NotSupported);
}

std::wstring KeyFor(const std::wstring& path, int width, int height, bool actualSize)
{
  const std::wstring full = FullPath(path);
  WIN32_FILE_ATTRIBUTE_DATA data{};
  const BOOL found = GetFileAttributesExW(full.c_str(), GetFileExInfoStandard, &data);
  if (!found) ThrowFileError(GetLastError(), full);
  const uint64_t size = static_cast<uint64_t>(data.nFileSizeHigh) << 32 | data.nFileSizeLow;
  const uint64_t ticks = static_cast<uint64_t>(data.ftLastWriteTime.dwHighDateTime) << 32 | data.ftLastWriteTime.dwLowDateTime;
  return full + L"|" + std::to_wstring(size) + L"|" + std::to_wstring(ticks) + L"|" + std::to_wstring(width) + L"|" +
    std::to_wstring(height) + L"|" + (actualSize ? L"True" : L"False");
}

// ===================== WIC path =======================

uint16_t QueryOrientation(IWICBitmapFrameDecode* frame, const wchar_t* query)
{
  IWICMetadataQueryReader* rawReader = nullptr;
  const HRESULT hr = frame->GetMetadataQueryReader(&rawReader);
  if (FAILED(hr)) return 1;
  auto reader = Take(rawReader);
  PROPVARIANT value;
  PropVariantInit(&value);
  const HRESULT found = reader->GetMetadataByName(query, &value);
  uint16_t orientation = 1;
  if (SUCCEEDED(found) && value.vt == VT_UI2) orientation = value.uiVal;
  PropVariantClear(&value);
  return orientation;
}

// Logical screen size of a GIF, so a first frame that only covers part of it
// (rendered by ImageMagick with its page offset) is left to ImageMagick.
bool GifFrameCoversScreen(IWICBitmapDecoder* decoder, UINT width, UINT height)
{
  IWICMetadataQueryReader* rawReader = nullptr;
  if (FAILED(decoder->GetMetadataQueryReader(&rawReader))) return false;
  auto reader = Take(rawReader);
  PROPVARIANT w, h;
  PropVariantInit(&w);
  PropVariantInit(&h);
  const HRESULT hw = reader->GetMetadataByName(L"/logscrdesc/Width", &w);
  const HRESULT hh = reader->GetMetadataByName(L"/logscrdesc/Height", &h);
  const bool covers = SUCCEEDED(hw) && SUCCEEDED(hh) && w.vt == VT_UI2 && h.vt == VT_UI2 && w.uiVal == width && h.uiVal == height;
  PropVariantClear(&w);
  PropVariantClear(&h);
  return covers;
}

bool IsPlainTiffFormat(const WICPixelFormatGUID& format)
{
  static const GUID allowed[] = { GUID_WICPixelFormatBlackWhite, GUID_WICPixelFormat1bppIndexed, GUID_WICPixelFormat2bppIndexed,
    GUID_WICPixelFormat4bppIndexed, GUID_WICPixelFormat8bppIndexed, GUID_WICPixelFormat8bppGray, GUID_WICPixelFormat24bppBGR,
    GUID_WICPixelFormat24bppRGB, GUID_WICPixelFormat32bppBGR, GUID_WICPixelFormat32bppBGRA, GUID_WICPixelFormat32bppRGBA };
  return std::any_of(std::begin(allowed), std::end(allowed), [&](const GUID& g) { return g == format; });
}

WICBitmapTransformOptions OrientationTransform(uint16_t orientation)
{
  switch (orientation) {
  case 2: return WICBitmapTransformFlipHorizontal;
  case 3: return WICBitmapTransformRotate180;
  case 4: return WICBitmapTransformFlipVertical;
  case 5: return static_cast<WICBitmapTransformOptions>(WICBitmapTransformRotate90 | WICBitmapTransformFlipHorizontal);
  case 6: return WICBitmapTransformRotate90;
  case 7: return static_cast<WICBitmapTransformOptions>(WICBitmapTransformRotate270 | WICBitmapTransformFlipHorizontal);
  case 8: return WICBitmapTransformRotate270;
  default: return WICBitmapTransformRotate0;
  }
}

/*****************************************************************************
 * DecodeWic
 *
 * Decode, downscale, colour-manage to sRGB and apply EXIF orientation with
 * WIC. Returns null when the content is outside what WIC renders exactly
 * (deep colour, HDR PNG, CMYK TIFF, partial GIF frames) so ImageMagick
 * takes it, exactly where 1.x drew the line.
 *
 *****************************************************************************/
std::shared_ptr<ImageFrame> DecodeWic(const std::vector<uint8_t>& bytes, const std::wstring& format, int width, int height,
  bool actualSize, const CancelToken& token)
{
  unsigned depth = 8;
  if (format == L"Png" && !IsStandardPng(bytes.data(), bytes.size(), depth)) return nullptr;
  IWICImagingFactory* factory = Factory();
  IWICStream* rawStream = nullptr;
  Check(factory->CreateStream(&rawStream));
  auto stream = Take(rawStream);
  Check(stream->InitializeFromMemory(const_cast<BYTE*>(bytes.data()), static_cast<DWORD>(bytes.size())));
  IWICBitmapDecoder* rawDecoder = nullptr;
  Check(factory->CreateDecoderFromStream(stream.get(), nullptr, WICDecodeMetadataCacheOnDemand, &rawDecoder));
  auto decoder = Take(rawDecoder);
  IWICBitmapFrameDecode* rawFrame = nullptr;
  Check(decoder->GetFrame(0, &rawFrame));
  auto frame = Take(rawFrame);
  UINT originalWidth = 0, originalHeight = 0;
  Check(frame->GetSize(&originalWidth, &originalHeight));
  const uint64_t pixels = static_cast<uint64_t>(originalWidth) * originalHeight;
  if (pixels > 100'000'000) TooLarge();
  if (actualSize && pixels > 24'000'000) TooLargeForActualSize();
  WICPixelFormatGUID pixelFormat{};
  Check(frame->GetPixelFormat(&pixelFormat));
  IWICComponentInfo* rawInfo = nullptr;
  Check(factory->CreateComponentInfo(pixelFormat, &rawInfo));
  auto info = Take(rawInfo);
  IWICPixelFormatInfo* rawPixelInfo = nullptr;
  Check(info->QueryInterface(IID_PPV_ARGS(&rawPixelInfo)));
  auto pixelInfo = Take(rawPixelInfo);
  UINT bitsPerPixel = 0;
  Check(pixelInfo->GetBitsPerPixel(&bitsPerPixel));
  if (bitsPerPixel > 32) return nullptr;
  if (format == L"Tiff" && !IsPlainTiffFormat(pixelFormat)) return nullptr;
  if (format == L"Gif" && !GifFrameCoversScreen(decoder.get(), originalWidth, originalHeight)) return nullptr;

  const wchar_t* orientationQuery = format == L"Jpeg" ? L"/app1/ifd/{ushort=274}" : format == L"Tiff" ? L"/ifd/{ushort=274}" : nullptr;
  const uint16_t orientation = orientationQuery ? QueryOrientation(frame.get(), orientationQuery) : 1;
  UINT contextCount = 0;
  const HRESULT contextResult = frame->GetColorContexts(0, nullptr, &contextCount);
  ComPtr<IWICColorContext> profile;
  if (SUCCEEDED(contextResult) && contextCount > 0) {
    std::vector<IWICColorContext*> contexts(contextCount, nullptr);
    for (auto& context : contexts) Check(factory->CreateColorContext(&context));
    const HRESULT got = frame->GetColorContexts(contextCount, contexts.data(), &contextCount);
    for (size_t i = 1; i < contexts.size(); ++i) contexts[i]->Release();
    profile.reset(contexts[0]);
    Check(got);
  }
  const bool rotated = orientation >= 5 && orientation <= 8;
  if (rotated) std::swap(width, height);
  const double scale = actualSize ? 1.0 : std::min(1.0, std::min(static_cast<double>(width) / originalWidth, static_cast<double>(height) / originalHeight));
  ThrowIfCancelled(token);

  ComPtr<IWICBitmapSource> source(frame.release());
  if (scale < 1) {
    const UINT targetWidth = std::max(1u, static_cast<UINT>(originalWidth * scale));
    const UINT targetHeight = std::max(1u, static_cast<UINT>(std::lround(static_cast<double>(originalHeight) * targetWidth / originalWidth)));
    IWICBitmapScaler* rawScaler = nullptr;
    Check(factory->CreateBitmapScaler(&rawScaler));
    auto scaler = Take(rawScaler);
    Check(scaler->Initialize(source.get(), targetWidth, targetHeight, WICBitmapInterpolationModeFant));
    source.reset(scaler.release());
  }
  if (profile) {
    IWICColorContext* rawTarget = nullptr;
    Check(factory->CreateColorContext(&rawTarget));
    auto target = Take(rawTarget);
    Check(target->InitializeFromExifColorSpace(1));
    IWICColorTransform* rawTransform = nullptr;
    Check(factory->CreateColorTransformer(&rawTransform));
    auto transform = Take(rawTransform);
    Check(transform->Initialize(source.get(), profile.get(), target.get(), GUID_WICPixelFormat32bppBGRA));
    source.reset(transform.release());
  }
  WICPixelFormatGUID current{};
  Check(source->GetPixelFormat(&current));
  if (current != GUID_WICPixelFormat32bppPBGRA) {
    IWICFormatConverter* rawConverter = nullptr;
    Check(factory->CreateFormatConverter(&rawConverter));
    auto converter = Take(rawConverter);
    Check(converter->Initialize(source.get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom));
    source.reset(converter.release());
  }
  const WICBitmapTransformOptions transformOptions = OrientationTransform(orientation);
  if (transformOptions != WICBitmapTransformRotate0) {
    // The flip-rotator needs random access, so materialise the pixels first
    IWICBitmap* rawBitmap = nullptr;
    Check(factory->CreateBitmapFromSource(source.get(), WICBitmapCacheOnLoad, &rawBitmap));
    source.reset(rawBitmap);
    IWICBitmapFlipRotator* rawRotator = nullptr;
    Check(factory->CreateBitmapFlipRotator(&rawRotator));
    auto rotator = Take(rawRotator);
    Check(rotator->Initialize(source.get(), transformOptions));
    source.reset(rotator.release());
  }
  ThrowIfCancelled(token);
  auto result = std::make_shared<ImageFrame>();
  UINT outWidth = 0, outHeight = 0;
  Check(source->GetSize(&outWidth, &outHeight));
  result->pixelWidth = static_cast<int>(outWidth);
  result->pixelHeight = static_cast<int>(outHeight);
  result->bgra.resize(static_cast<size_t>(outWidth) * outHeight * 4);
  Check(source->CopyPixels(nullptr, outWidth * 4, static_cast<UINT>(result->bgra.size()), result->bgra.data()));
  ThrowIfCancelled(token);
  result->width = static_cast<int>(rotated ? originalHeight : originalWidth);
  result->height = static_cast<int>(rotated ? originalWidth : originalHeight);
  result->depth = depth;
  result->format = format;
  result->colorDescription = profile ? L"Embedded profile -> sRGB (ICC)" : L"SDR -> sRGB";
  result->toneMapped = false;
  result->fileSize = static_cast<int64_t>(bytes.size());
  return result;
}

} // namespace

// ===================== Detection =======================

/*****************************************************************************
 * DetectFormat
 *
 * Signature first, extension second: a PNG saved as .jpg is still a PNG,
 * and the reported format says so.
 *
 *****************************************************************************/
std::wstring DetectFormat(const uint8_t* data, size_t length, const std::wstring& path)
{
  const size_t n = std::min<size_t>(length, 32);
  static const uint8_t png[] = { 137, 80, 78, 71, 13, 10, 26, 10 };
  static const uint8_t jpeg[] = { 255, 216, 255 };
  static const uint8_t jxlCode[] = { 255, 10 };
  static const uint8_t jxlBox[] = { 0, 0, 0, 12, 74, 88, 76, 32, 13, 10, 135, 10 };
  static const uint8_t exr[] = { 118, 47, 49, 1 };
  if (StartsWith(data, n, png, sizeof(png))) return L"Png";
  if (StartsWith(data, n, jpeg, sizeof(jpeg))) return L"Jpeg";
  if (StartsWith(data, n, "GIF87a", 6) || StartsWith(data, n, "GIF89a", 6)) return L"Gif";
  if (StartsWith(data, n, "BM", 2)) return L"Bmp";
  if (StartsWith(data, n, "II*\0", 4) || StartsWith(data, n, "MM\0*", 4)) return L"Tiff";
  if (n >= 12 && memcmp(data, "RIFF", 4) == 0 && memcmp(data + 8, "WEBP", 4) == 0) return L"WebP";
  if (n >= 12 && memcmp(data + 4, "ftyp", 4) == 0) {
    const uint8_t* brand = data + 8;
    if (memcmp(brand, "avif", 4) == 0 || memcmp(brand, "avis", 4) == 0) return L"Avif";
    if (memcmp(brand, "heic", 4) == 0 || memcmp(brand, "heix", 4) == 0 || memcmp(brand, "heif", 4) == 0 || memcmp(brand, "mif1", 4) == 0) return L"Heic";
  }
  if (StartsWith(data, n, jxlCode, sizeof(jxlCode)) || StartsWith(data, n, jxlBox, sizeof(jxlBox))) return L"Jxl";
  if (StartsWith(data, n, exr, sizeof(exr))) return L"Exr";
  if (StartsWith(data, n, "#?RADIANCE", 10) || StartsWith(data, n, "#?RGBE", 6)) return L"Hdr";
  if (StartsWith(data, n, "8BPS", 4)) return L"Psd";
  return FormatFromExtension(path);
}

bool IsStandardPng(const uint8_t* data, size_t length, unsigned& depth)
{
  depth = 8;
  static const uint8_t signature[] = { 137, 80, 78, 71, 13, 10, 26, 10 };
  if (length < 8 || memcmp(data, signature, 8) != 0) return false;
  size_t position = 8;
  while (position + 12 <= length) {
    const uint32_t chunk = BigEndian32(data + position);
    const uint8_t* type = data + position + 4;
    position += 8;
    if (chunk > length - position - 4) return false;
    if (memcmp(type, "cICP", 4) == 0 || memcmp(type, "cLLI", 4) == 0 || memcmp(type, "mDCV", 4) == 0 || memcmp(type, "eXIf", 4) == 0) return false;
    if (memcmp(type, "IEND", 4) == 0) return true;
    if (memcmp(type, "IHDR", 4) == 0) {
      if (chunk != 13) return false;
      depth = data[position + 8];
      if (depth > 8) return false;
    }
    position += static_cast<size_t>(chunk) + 4;
  }
  return false;
}

std::vector<uint8_t> ReadFileBytes(const std::wstring& path)
{
  UniqueHandle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
    FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
  if (file.get() == INVALID_HANDLE_VALUE) {
    const DWORD error = GetLastError();
    file.release();
    ThrowFileError(error, path);
  }
  LARGE_INTEGER size{};
  GetFileSizeEx(file.get(), &size);
  if (size.QuadPart > 0x7FFFFFFF) throw AppError(L"The image file is too large.", AppError::Kind::InvalidData);
  std::vector<uint8_t> data(static_cast<size_t>(size.QuadPart));
  size_t done = 0;
  while (done < data.size()) {
    DWORD read = 0;
    const BOOL ok = ReadFile(file.get(), data.data() + done, static_cast<DWORD>(std::min<size_t>(data.size() - done, 1 << 24)), &read, nullptr);
    if (!ok) ThrowFileError(GetLastError(), path);
    if (read == 0) break;
    done += read;
  }
  data.resize(done);
  return data;
}

void Premultiply(std::vector<uint8_t>& bgra)
{
  for (size_t p = 0; p + 3 < bgra.size(); p += 4) {
    const unsigned alpha = bgra[p + 3];
    if (alpha == 255) continue;
    for (size_t c = 0; c < 3; c++) bgra[p + c] = static_cast<uint8_t>((bgra[p + c] * alpha + 127) / 255);
  }
}

/*****************************************************************************
 * ScaleForDisplay
 *
 * 1.x draws the image with BitmapScalingMode="HighQuality", which is WIC's
 * Fant filter. Doing the same on the CPU once per image and view size keeps
 * that look, and the GPU then only copies pixels: Direct2D's high-quality
 * cubic filter is cheap on a GPU but costs ~400 ms per paint on the WARP
 * software rasterizer (virtual machines, Remote Desktop, no GPU driver).
 *
 *****************************************************************************/
std::shared_ptr<const ImageFrame> ScaleForDisplay(const ImageFrame& frame, int width, int height)
{
  try {
    IWICImagingFactory* factory = Factory();
    IWICBitmap* rawBitmap = nullptr;
    const UINT stride = static_cast<UINT>(frame.pixelWidth) * 4;
    Check(factory->CreateBitmapFromMemory(static_cast<UINT>(frame.pixelWidth), static_cast<UINT>(frame.pixelHeight),
      GUID_WICPixelFormat32bppPBGRA, stride, static_cast<UINT>(frame.bgra.size()), const_cast<BYTE*>(frame.bgra.data()), &rawBitmap));
    auto bitmap = Take(rawBitmap);
    IWICBitmapScaler* rawScaler = nullptr;
    Check(factory->CreateBitmapScaler(&rawScaler));
    auto scaler = Take(rawScaler);
    Check(scaler->Initialize(bitmap.get(), static_cast<UINT>(width), static_cast<UINT>(height), WICBitmapInterpolationModeFant));
    auto scaled = std::make_shared<ImageFrame>();
    scaled->pixelWidth = width;
    scaled->pixelHeight = height;
    scaled->bgra.resize(static_cast<size_t>(width) * height * 4);
    Check(scaler->CopyPixels(nullptr, static_cast<UINT>(width) * 4, static_cast<UINT>(scaled->bgra.size()), scaled->bgra.data()));
    return scaled;
  }
  catch (const WicFailed&) {
    return nullptr;
  }
}

// ===================== Loader =======================

std::shared_ptr<const ImageFrame> ImageLoader::FindCached(const std::wstring& key)
{
  std::lock_guard lock(cacheLock);
  for (auto it = cache.begin(); it != cache.end(); ++it) {
    if (it->key == key) {
      cache.splice(cache.begin(), cache, it);
      return cache.front().frame;
    }
  }
  return nullptr;
}

std::shared_ptr<const ImageFrame> ImageLoader::TryCached(const std::wstring& path, int width, int height, bool actualSize)
{
  try {
    return FindCached(KeyFor(path, width, height, actualSize));
  } catch (const AppError&) {
    return nullptr;
  }
}

/*****************************************************************************
 * ImageLoader::Load
 *
 * The cache is checked before and after taking the decode gate: a view that
 * is cached never waits behind a long background decode, and a request for
 * the image currently being prefetched reuses that decode when it finishes.
 *
 *****************************************************************************/
std::shared_ptr<const ImageFrame> ImageLoader::Load(const std::wstring& path, int width, int height, bool actualSize, const CancelToken& token)
{
  const std::wstring key = KeyFor(path, width, height, actualSize);
  ThrowIfCancelled(token);
  if (auto cached = FindCached(key)) return cached;
  std::unique_lock decoding(gate, std::defer_lock);
  while (!decoding.try_lock()) {
    ThrowIfCancelled(token);
    Sleep(5);
  }
  if (auto ready = FindCached(key)) return ready;
  std::shared_ptr<const ImageFrame> frame = Decode(path, width, height, actualSize, token);
  ThrowIfCancelled(token);
  const size_t bytes = frame->bgra.size();
  constexpr size_t budget = 64u * 1024 * 1024;
  std::lock_guard lock(cacheLock);
  if (bytes <= budget) {
    cache.push_front({ key, frame, bytes });
    cachedBytes += bytes;
    while (cache.size() > 3 || cachedBytes > budget) {
      cachedBytes -= cache.back().bytes;
      cache.pop_back();
    }
  }
  return frame;
}

std::shared_ptr<ImageFrame> ImageLoader::Decode(const std::wstring& path, int width, int height, bool actualSize, const CancelToken& token)
{
  width = std::clamp(width, 128, 4096);
  height = std::clamp(height, 128, 4096);
  const std::vector<uint8_t> bytes = ReadFileBytes(path);
  const std::wstring format = DetectFormat(bytes.data(), bytes.size(), path);
  const bool wicFormat = format == L"Jpeg" || format == L"Png" || format == L"Bmp" || format == L"Gif" || format == L"Tiff";
  if (wicFormat) {
    try {
      auto frame = DecodeWic(bytes, format, width, height, actualSize, token);
      if (frame) {
        ++decodeCount;
        return frame;
      }
    } catch (const WicFailed& failed) {
      wchar_t code[16];
      swprintf_s(code, L"0x%08X", static_cast<unsigned>(failed.hr));
      OutputDebugStringW((L"WVista is using its bundled decoder for " + path + L": WIC " + code + L"\n").c_str());
    }
  }
  auto frame = Magick::Decode(bytes, format, width, height, actualSize, token);
  ++decodeCount;
  return frame;
}

void ImageLoader::Clear()
{
  std::lock_guard lock(cacheLock);
  cache.clear();
  cachedBytes = 0;
}

} // namespace wvista
