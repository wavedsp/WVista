/************************************************************************
 *
 *  WVista - Format Capability Detection
 *
 *  FILE:      formatprobe.h
 *
 *  PURPOSE:   On first run (and after an upgrade) detect which image and
 *             video extensions this machine's decoders actually open, save
 *             them in settings.json as "FormatCapabilities", and make them
 *             the gate for folder listings, the Open dialog, drag and drop
 *             and the command line. Only a curated candidate list is ever
 *             added to the static MediaFiles lists, which stay the
 *             always-accepted baseline and the Open-with registration.
 *
 *  Update:    2026.11 First-run format capability detection
 *
 ************************************************************************/

#pragma once

#include "models.h"
#include "product.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace wvista::FormatProbe {

// Bump when the candidates or the detection rules change, so saved lists are probed again.
constexpr int Version = 1;

// Extensions that may be added to the baseline when their decoder is present.
const std::vector<std::wstring>& ImageCandidates();
const std::vector<std::wstring>& VideoCandidates();

// Lowercase, leading dot, no blanks or duplicates, sorted.
std::vector<std::wstring> Normalize(std::vector<std::wstring> extensions);
// The baseline plus those of found that are candidates, normalised. Anything
// else in found (an OS extension, a hand-edited entry) is ignored.
std::vector<std::wstring> Merge(const std::vector<std::wstring>& baseline, const std::vector<std::wstring>& candidates,
  const std::vector<std::wstring>& found);

// Image candidates WIC or a bundled ImageMagick coder decodes on the app's loader path.
std::vector<std::wstring> DetectImages(const std::vector<std::wstring>& wicExtensions,
  const std::function<bool(const std::wstring& coder)>& hasCoder);
// Video candidates whose libavformat demuxer is in the bundled FFmpeg; the baseline without a list.
std::vector<std::wstring> DetectVideos(const std::optional<std::vector<std::string>>& demuxers);
// Every extension the installed WIC decoders declare; empty when WIC is unavailable.
std::vector<std::wstring> WicExtensions();

// True when saved is missing or from another probe version or application version.
bool NeedsProbe(const std::optional<FormatCapabilities>& saved, const std::wstring& appVersion);
// Probes the kinds asked for; the other kind gets its baseline. Never throws.
FormatCapabilities Probe(bool images, bool videos);
// Makes saved (restricted to baseline and candidates) the MediaFiles gate.
void Apply(const FormatCapabilities& capabilities);
// Startup and "Detect Supported Formats": probe when needed (or forced), save
// the result into settings.json, then Apply. True when a probe ran.
bool Prepare(SettingsStore& store, ViewerSettings& settings, const Product& product, bool force = false);

} // namespace wvista::FormatProbe
