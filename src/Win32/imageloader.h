/************************************************************************
 *
 *  WVista - Image Decoding
 *
 *  FILE:      imageloader.h
 *
 *  PURPOSE:   Decodes one image file to display-ready 8-bit BGRA (straight
 *             alpha, SDR sRGB) at a size bounded by the viewport. Standard
 *             JPEG, PNG, BMP, GIF and TIFF use Windows Imaging Component;
 *             everything else (HEIC, AVIF, JPEG XL, WebP, EXR, Radiance
 *             HDR, HDR PNG, deep TIFF) goes to ImageMagick, which is loaded
 *             on first use only. A small cache keeps the last three views
 *             so stepping back and forth does not decode again.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#pragma once

#include "metadata.h"
#include "util.h"

#include <atomic>
#include <cstdint>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace wvista {

struct ImageFrame {
  int pixelWidth = 0;            // decoded bitmap size
  int pixelHeight = 0;
  std::vector<uint8_t> bgra;     // premultiplied alpha (Direct2D's format), pixelWidth * 4 stride
  int width = 0;                 // upright original image size
  int height = 0;
  unsigned depth = 8;            // bits per channel as stored
  std::wstring format;           // Magick.NET's MagickFormat name: "Jpeg", "Heic", ...
  std::wstring colorDescription;
  bool toneMapped = false;
  int64_t fileSize = 0;
};

// The decoder used for the file's content, independent of its extension.
std::wstring DetectFormat(const uint8_t* data, size_t length, const std::wstring& path);
// A PNG WIC renders faithfully: 8-bit or less, no HDR (cICP/cLLI/mDCV) or eXIf chunk.
bool IsStandardPng(const uint8_t* data, size_t length, unsigned& depth);
// Reads a whole file, sharing read and delete so Explorer can still remove it.
std::vector<uint8_t> ReadFileBytes(const std::wstring& path);
// Converts straight-alpha BGRA in place.
void Premultiply(std::vector<uint8_t>& bgra);
// The frame resampled with Fant (1.x's HighQuality scaling) to exactly width x height
// device pixels; null if WIC fails. Only pixelWidth, pixelHeight and bgra are set.
std::shared_ptr<const ImageFrame> ScaleForDisplay(const ImageFrame& frame, int width, int height);

class ImageLoader {
public:
  // Blocking; call on a worker thread. width/height are the viewport bound in
  // pixels; actualSize decodes at 100 %. Throws AppError or Cancelled.
  std::shared_ptr<const ImageFrame> Load(const std::wstring& path, int width, int height, bool actualSize, const CancelToken& token);
  // Returns the cached frame without waiting, or null.
  std::shared_ptr<const ImageFrame> TryCached(const std::wstring& path, int width, int height, bool actualSize);
  void Clear();
  int DecodeCount() const { return decodeCount.load(); }
private:
  struct Cached {
    std::wstring key;
    std::shared_ptr<const ImageFrame> frame;
    size_t bytes;
  };
  std::shared_ptr<const ImageFrame> FindCached(const std::wstring& key);
  std::shared_ptr<ImageFrame> Decode(const std::wstring& path, int width, int height, bool actualSize, const CancelToken& token);
  std::list<Cached> cache;
  size_t cachedBytes = 0;
  std::mutex cacheLock;
  std::mutex gate;               // one decode at a time, as 1.x's SemaphoreSlim(1)
  std::atomic<int> decodeCount{ 0 };
};

// Implemented in magick.cpp; loads ImageMagick on first call.
namespace Magick {
std::shared_ptr<ImageFrame> Decode(const std::vector<uint8_t>& data, const std::wstring& format, int width, int height,
  bool actualSize, const CancelToken& token);
// The metadata panel rows for an image, in 1.x order.
std::vector<MediaDetail> ReadMetadata(const std::wstring& path, const CancelToken& token);
bool IsLoaded();
// Loads the DLL set now; the tests use it before writing fixtures through MagickCore. Throws AppError.
void Load();
// Where the DLL set lives; defaults to <exe folder>\imagemagick. Call before the first decode.
// embedded is for a plugin: the environment variables and the DLL search path of the
// program it is loaded in stay as they were.
void SetDirectory(const std::wstring& directory, bool embedded = false);
// Whether the bundled set has modules\coders\IM_MOD_RL_<coder>_.dll; never loads ImageMagick.
bool HasCoder(const std::wstring& coder);
}

} // namespace wvista
