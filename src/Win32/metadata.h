/************************************************************************
 *
 *  WVista - Image Metadata Parsing
 *
 *  FILE:      metadata.h
 *
 *  PURPOSE:   Byte-level readers for the metadata blocks ImageMagick hands
 *             back as raw profiles: EXIF (TIFF IFDs), IPTC-IIM and the ICC
 *             description tag. 1.x got these from Magick.NET, so the tag
 *             names and value formatting follow Magick.NET's ExifTag /
 *             IptcTag names exactly; the metadata panel shows the same
 *             rows as before.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace wvista {

struct MediaDetail {
  std::wstring name;
  std::wstring value;
};

namespace Metadata {
// "EXIF / <Tag>" rows in file order: IFD0, then the Exif and GPS IFDs.
std::vector<MediaDetail> ReadExif(const uint8_t* data, size_t length);
std::vector<MediaDetail> ReadIptc(const uint8_t* data, size_t length);
// The ICC 'desc' tag (v2 textDescriptionType or v4 multiLocalizedUnicodeType).
std::wstring IccDescription(const uint8_t* data, size_t length);
// "XMP / path/@attr" and "XMP / path" leaf rows; throws AppError on bad XML.
std::vector<MediaDetail> ReadXmp(const uint8_t* data, size_t length);
std::wstring HexString(const uint8_t* data, size_t length);
}

} // namespace wvista
