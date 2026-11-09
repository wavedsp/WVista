/************************************************************************
 *
 *  WVista - Format Capability Detection
 *
 *  FILE:      formatprobe.cpp
 *
 *  PURPOSE:   The candidate tables and the probes behind them. Images:
 *             the WIC decoders' declared extensions (component
 *             enumerator, registry only, no codec DLL is loaded) and the
 *             coder modules present in the bundled ImageMagick folder
 *             (file checks, ImageMagick stays unloaded). Videos: the
 *             libavformat demuxers of the bundled libmpv/FFmpeg, read
 *             through a private libmpv load that is released again. The
 *             whole probe takes well under a second; any failure keeps
 *             the static lists.
 *
 *  Update:    2026.11 First-run format capability detection
 *
 ************************************************************************/

#include "formatprobe.h"

#include "imageloader.h"
#include "mpvplayer.h"
#include "version.h"

#include <objbase.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>

namespace wvista {

using Microsoft::WRL::ComPtr;

namespace {

/*****************************************************************************
 * Candidates
 *
 * Each image candidate must survive the whole image path: DetectFormat
 * (imageloader.cpp) has to route it to a decoder that takes it, and
 * Magick::ReadMetadata then pings it with the same format name.
 *   .jfif  JPEG content, sniffed as Jpeg: WIC, ImageMagick's jpeg coder.
 *   .psd   sniffed as Psd ("8BPS"): ImageMagick's psd coder reads the merged
 *          composite as scene 0; CMYK and ICC go through the normal path.
 * Left out on purpose: camera raw (.dng .cr2 .nef .nrw .arw .orf .pef .srw
 * are TIFF containers that the loader would sniff as TIFF and show their
 * embedded preview IFD; .cr3 .rw2 .raf have no decoder and no libraw coder
 * is bundled), .jxr/.wdp (WIC decodes 8-bit JPEG XR, but scRGB/HDR JXR is
 * above 32 bpp, falls back to ImageMagick and has no coder there), and
 * .ico .tga .dds (WIC is not used for them and get-dependencies.ps1 does
 * not bundle the icon, tga or dds coders).
 *
 * Video candidates only need their demuxer: libmpv plays, seeks and reads
 * metadata through the same calls for every container.
 *
 *****************************************************************************/
struct ImageCandidate {
  const wchar_t* extension;
  const wchar_t* wicExtension;   // accepted when a WIC decoder declares it
  const wchar_t* coder;          // or when this ImageMagick coder module is bundled
};

const ImageCandidate ImageTable[] = {
  { L".jfif", L".jfif", L"jpeg" },
  { L".psd", nullptr, L"psd" },
};

struct VideoCandidate {
  const wchar_t* extension;
  std::vector<const char*> demuxers;   // any one of them
};

const VideoCandidate VideoTable[] = {
  { L".flv", { "flv" } },
  { L".f4v", { "mov", "flv" } },
  { L".ogv", { "ogg" } },
  { L".3gp", { "mov" } },
  { L".3g2", { "mov" } },
  { L".asf", { "asf" } },
  { L".vob", { "mpeg" } },
  { L".mxf", { "mxf" } },
};

std::vector<std::wstring> Baseline(MediaKind kind)
{
  return FormatProbe::Normalize(kind == MediaKind::Image ? MediaFiles::ImageExtensions : MediaFiles::VideoExtensions);
}

bool Contains(const std::vector<std::wstring>& list, const std::wstring& value)
{
  return std::any_of(list.begin(), list.end(), [&](const std::wstring& item) { return EqualsIgnoreCase(item, value); });
}

void Log(const std::wstring& text)
{
  OutputDebugStringW((L"WVista format probe: " + text + L"\n").c_str());
}

} // namespace

const std::vector<std::wstring>& FormatProbe::ImageCandidates()
{
  static const std::vector<std::wstring> list = [] {
    std::vector<std::wstring> extensions;
    for (const auto& candidate : ImageTable) extensions.push_back(candidate.extension);
    return extensions;
  }();
  return list;
}

const std::vector<std::wstring>& FormatProbe::VideoCandidates()
{
  static const std::vector<std::wstring> list = [] {
    std::vector<std::wstring> extensions;
    for (const auto& candidate : VideoTable) extensions.push_back(candidate.extension);
    return extensions;
  }();
  return list;
}

std::vector<std::wstring> FormatProbe::Normalize(std::vector<std::wstring> extensions)
{
  std::vector<std::wstring> result;
  for (const std::wstring& item : extensions) {
    std::wstring extension = ToLowerInvariant(Trim(item));
    if (extension.empty() || extension == L".") continue;
    if (extension[0] != L'.') extension.insert(extension.begin(), L'.');
    result.push_back(std::move(extension));
  }
  std::sort(result.begin(), result.end());
  result.erase(std::unique(result.begin(), result.end()), result.end());
  return result;
}

std::vector<std::wstring> FormatProbe::Merge(const std::vector<std::wstring>& baseline, const std::vector<std::wstring>& candidates,
  const std::vector<std::wstring>& found)
{
  std::vector<std::wstring> merged = baseline;
  for (const std::wstring& extension : Normalize(found)) {
    if (Contains(candidates, extension)) merged.push_back(extension);
  }
  return Normalize(std::move(merged));
}

std::vector<std::wstring> FormatProbe::DetectImages(const std::vector<std::wstring>& wicExtensions,
  const std::function<bool(const std::wstring& coder)>& hasCoder)
{
  const std::vector<std::wstring> wic = Normalize(wicExtensions);
  std::vector<std::wstring> found;
  for (const auto& candidate : ImageTable) {
    const bool byWic = candidate.wicExtension && Contains(wic, candidate.wicExtension);
    const bool byMagick = candidate.coder && hasCoder && hasCoder(candidate.coder);
    if (byWic || byMagick) found.push_back(candidate.extension);
  }
  return Merge(Baseline(MediaKind::Image), ImageCandidates(), found);
}

std::vector<std::wstring> FormatProbe::DetectVideos(const std::optional<std::vector<std::string>>& demuxers)
{
  std::vector<std::wstring> found;
  if (demuxers) {
    for (const auto& candidate : VideoTable) {
      const bool present = std::any_of(candidate.demuxers.begin(), candidate.demuxers.end(), [&](const char* name) {
        return std::find(demuxers->begin(), demuxers->end(), name) != demuxers->end();
      });
      if (present) found.push_back(candidate.extension);
    }
  }
  return Merge(Baseline(MediaKind::Video), VideoCandidates(), found);
}

/*****************************************************************************
 * FormatProbe::WicExtensions
 *
 * Reads each decoder's registered extension list ("" or ".jpg,.jpeg,...").
 * The enumerator only reads codec registrations, so no third-party codec
 * is loaded. Initialises COM for the call if the thread has not.
 *
 *****************************************************************************/
std::vector<std::wstring> FormatProbe::WicExtensions()
{
  std::vector<std::wstring> extensions;
  const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  {
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IEnumUnknown> decoders;
    const bool ready = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) &&
      SUCCEEDED(factory->CreateComponentEnumerator(WICDecoder, WICComponentEnumerateDefault, &decoders));
    if (!ready) Log(L"WIC decoders could not be enumerated.");
    ComPtr<IUnknown> item;
    ULONG fetched = 0;
    while (ready && decoders->Next(1, item.ReleaseAndGetAddressOf(), &fetched) == S_OK && fetched == 1) {
      ComPtr<IWICBitmapCodecInfo> info;
      if (FAILED(item.As(&info))) continue;
      UINT length = 0;
      if (FAILED(info->GetFileExtensions(0, nullptr, &length)) || length == 0) continue;
      std::wstring text(length, L'\0');
      if (FAILED(info->GetFileExtensions(length, text.data(), &length))) continue;
      text.resize(wcsnlen(text.c_str(), text.size()));
      for (size_t start = 0; start <= text.size();) {
        const size_t comma = std::min(text.find(L',', start), text.size());
        if (comma > start) extensions.push_back(text.substr(start, comma - start));
        start = comma + 1;
      }
    }
  }
  if (SUCCEEDED(com)) CoUninitialize();
  return extensions;
}

bool FormatProbe::NeedsProbe(const std::optional<FormatCapabilities>& saved, const std::wstring& appVersion)
{
  if (!saved) return true;
  return saved->probeVersion != Version || saved->appVersion != appVersion || saved->imageExtensions.empty() ||
    saved->videoExtensions.empty();
}

FormatCapabilities FormatProbe::Probe(bool images, bool videos)
{
  FormatCapabilities capabilities;
  capabilities.probeVersion = Version;
  capabilities.appVersion = WVISTA_VERSION_WSTRING;
  capabilities.imageExtensions = Baseline(MediaKind::Image);
  capabilities.videoExtensions = Baseline(MediaKind::Video);
  try {
    if (images) capabilities.imageExtensions = DetectImages(WicExtensions(), Magick::HasCoder);
  } catch (...) {
    Log(L"image detection failed; using the built-in list.");
  }
  try {
    if (videos) {
      const auto demuxers = MpvPlayer::DemuxerNames();
      if (!demuxers) Log(L"libmpv did not report its demuxers; using the built-in list.");
      capabilities.videoExtensions = DetectVideos(demuxers);
    }
  } catch (...) {
    Log(L"video detection failed; using the built-in list.");
  }
  return capabilities;
}

void FormatProbe::Apply(const FormatCapabilities& capabilities)
{
  MediaFiles::SetSupported(Merge(Baseline(MediaKind::Image), ImageCandidates(), capabilities.imageExtensions),
    Merge(Baseline(MediaKind::Video), VideoCandidates(), capabilities.videoExtensions));
}

bool FormatProbe::Prepare(SettingsStore& store, ViewerSettings& settings, const Product& product, bool force)
{
  const bool probe = force || NeedsProbe(settings.formatCapabilities, WVISTA_VERSION_WSTRING);
  if (probe) {
    settings.formatCapabilities = Probe(product.images, product.videos);
    try {
      store.SaveFormatCapabilities(*settings.formatCapabilities);
    } catch (const AppError& failure) {
      // The window saves settings (with these lists) again when it closes.
      Log(L"the result could not be saved now: " + failure.Message());
    }
  }
  Apply(*settings.formatCapabilities);
  return probe;
}

} // namespace wvista
