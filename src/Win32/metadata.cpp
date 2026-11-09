/************************************************************************
 *
 *  WVista - Image Metadata Parsing
 *
 *  FILE:      metadata.cpp
 *
 *  PURPOSE:   EXIF, IPTC, ICC and XMP readers. See metadata.h. All input
 *             is untrusted file content: every offset is bounds-checked
 *             and IFD loops are limited so damaged files cannot hang the
 *             metadata worker.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#include "metadata.h"
#include "util.h"

#include <objbase.h>
#include <shlwapi.h>
#include <xmllite.h>

#include <algorithm>
#include <cmath>
#include <map>

namespace wvista {

// ===================== Tag names =======================

namespace {

struct TagName {
  uint16_t tag;
  const wchar_t* name;
};

// Magick.NET's ExifTagValue names. GPS tags share low numbers with no IFD0
// tag, so one table serves every IFD.
constexpr TagName ExifTags[] = {
  {0x0000, L"GPSVersionID"}, {0x0001, L"GPSLatitudeRef"}, {0x0002, L"GPSLatitude"}, {0x0003, L"GPSLongitudeRef"},
  {0x0004, L"GPSLongitude"}, {0x0005, L"GPSAltitudeRef"}, {0x0006, L"GPSAltitude"}, {0x0007, L"GPSTimestamp"},
  {0x0008, L"GPSSatellites"}, {0x0009, L"GPSStatus"}, {0x000A, L"GPSMeasureMode"}, {0x000B, L"GPSDOP"},
  {0x000C, L"GPSSpeedRef"}, {0x000D, L"GPSSpeed"}, {0x000E, L"GPSTrackRef"}, {0x000F, L"GPSTrack"},
  {0x0010, L"GPSImgDirectionRef"}, {0x0011, L"GPSImgDirection"}, {0x0012, L"GPSMapDatum"}, {0x0013, L"GPSDestLatitudeRef"},
  {0x0014, L"GPSDestLatitude"}, {0x0015, L"GPSDestLongitudeRef"}, {0x0016, L"GPSDestLongitude"}, {0x0017, L"GPSDestBearingRef"},
  {0x0018, L"GPSDestBearing"}, {0x0019, L"GPSDestDistanceRef"}, {0x001A, L"GPSDestDistance"}, {0x001B, L"GPSProcessingMethod"},
  {0x001C, L"GPSAreaInformation"}, {0x001D, L"GPSDateStamp"}, {0x001E, L"GPSDifferential"}, {0x00FE, L"SubfileType"},
  {0x00FF, L"OldSubfileType"}, {0x0100, L"ImageWidth"}, {0x0101, L"ImageLength"}, {0x0102, L"BitsPerSample"},
  {0x0103, L"Compression"}, {0x0106, L"PhotometricInterpretation"}, {0x0107, L"Thresholding"}, {0x0108, L"CellWidth"},
  {0x0109, L"CellLength"}, {0x010A, L"FillOrder"}, {0x010D, L"DocumentName"}, {0x010E, L"ImageDescription"},
  {0x010F, L"Make"}, {0x0110, L"Model"}, {0x0111, L"StripOffsets"}, {0x0112, L"Orientation"},
  {0x0115, L"SamplesPerPixel"}, {0x0116, L"RowsPerStrip"}, {0x0117, L"StripByteCounts"}, {0x0118, L"MinSampleValue"},
  {0x0119, L"MaxSampleValue"}, {0x011A, L"XResolution"}, {0x011B, L"YResolution"}, {0x011C, L"PlanarConfiguration"},
  {0x011D, L"PageName"}, {0x011E, L"XPosition"}, {0x011F, L"YPosition"}, {0x0120, L"FreeOffsets"},
  {0x0121, L"FreeByteCounts"}, {0x0122, L"GrayResponseUnit"}, {0x0123, L"GrayResponseCurve"}, {0x0124, L"T4Options"},
  {0x0125, L"T6Options"}, {0x0128, L"ResolutionUnit"}, {0x0129, L"PageNumber"}, {0x012C, L"ColorResponseUnit"},
  {0x012D, L"TransferFunction"}, {0x0131, L"Software"}, {0x0132, L"DateTime"}, {0x013B, L"Artist"},
  {0x013C, L"HostComputer"}, {0x013D, L"Predictor"}, {0x013E, L"WhitePoint"}, {0x013F, L"PrimaryChromaticities"},
  {0x0140, L"ColorMap"}, {0x0141, L"HalftoneHints"}, {0x0142, L"TileWidth"}, {0x0143, L"TileLength"},
  {0x0144, L"TileOffsets"}, {0x0145, L"TileByteCounts"}, {0x0146, L"BadFaxLines"}, {0x0147, L"CleanFaxData"},
  {0x0148, L"ConsecutiveBadFaxLines"}, {0x014C, L"InkSet"}, {0x014D, L"InkNames"}, {0x014E, L"NumberOfInks"},
  {0x0150, L"DotRange"}, {0x0151, L"TargetPrinter"}, {0x0152, L"ExtraSamples"}, {0x0153, L"SampleFormat"},
  {0x0154, L"SMinSampleValue"}, {0x0155, L"SMaxSampleValue"}, {0x0156, L"TransferRange"}, {0x0157, L"ClipPath"},
  {0x0158, L"XClipPathUnits"}, {0x0159, L"YClipPathUnits"}, {0x015A, L"Indexed"}, {0x015B, L"JPEGTables"},
  {0x015F, L"OPIProxy"}, {0x0191, L"ProfileType"}, {0x0192, L"FaxProfile"}, {0x0193, L"CodingMethods"},
  {0x0194, L"VersionYear"}, {0x0195, L"ModeNumber"}, {0x01B1, L"Decode"}, {0x01B2, L"DefaultImageColor"},
  {0x01B3, L"T82ptions"}, {0x0200, L"JPEGProc"}, {0x0201, L"JPEGInterchangeFormat"}, {0x0202, L"JPEGInterchangeFormatLength"},
  {0x0203, L"JPEGRestartInterval"}, {0x0205, L"JPEGLosslessPredictors"}, {0x0206, L"JPEGPointTransforms"}, {0x0207, L"JPEGQTables"},
  {0x0208, L"JPEGDCTables"}, {0x0209, L"JPEGACTables"}, {0x0211, L"YCbCrCoefficients"}, {0x0212, L"YCbCrSubsampling"},
  {0x0213, L"YCbCrPositioning"}, {0x0214, L"ReferenceBlackWhite"}, {0x022F, L"StripRowCounts"}, {0x02BC, L"XMP"},
  {0x4746, L"Rating"}, {0x4749, L"RatingPercent"}, {0x800D, L"ImageID"}, {0x828D, L"CFARepeatPatternDim"},
  {0x828E, L"CFAPattern2"}, {0x828F, L"BatteryLevel"}, {0x8298, L"Copyright"}, {0x829A, L"ExposureTime"},
  {0x829D, L"FNumber"}, {0x82A5, L"MDFileTag"}, {0x82A6, L"MDScalePixel"}, {0x82A8, L"MDLabName"},
  {0x82A9, L"MDSampleInfo"}, {0x82AA, L"MDPrepDate"}, {0x82AB, L"MDPrepTime"}, {0x82AC, L"MDFileUnits"},
  {0x830E, L"PixelScale"}, {0x847E, L"IntergraphPacketData"}, {0x847F, L"IntergraphRegisters"}, {0x8480, L"IntergraphMatrix"},
  {0x8482, L"ModelTiePoint"}, {0x8546, L"SEMInfo"}, {0x85D8, L"ModelTransform"}, {0x8769, L"SubIFDOffset"},
  {0x87AC, L"ImageLayer"}, {0x8822, L"ExposureProgram"}, {0x8824, L"SpectralSensitivity"}, {0x8825, L"GPSIFDOffset"},
  {0x8827, L"ISOSpeedRatings"}, {0x8828, L"OECF"}, {0x8829, L"Interlace"}, {0x882A, L"TimeZoneOffset"},
  {0x882B, L"SelfTimerMode"}, {0x8830, L"SensitivityType"}, {0x8831, L"StandardOutputSensitivity"}, {0x8832, L"RecommendedExposureIndex"},
  {0x8833, L"ISOSpeed"}, {0x8834, L"ISOSpeedLatitudeyyy"}, {0x8835, L"ISOSpeedLatitudezzz"}, {0x885C, L"FaxRecvParams"},
  {0x885D, L"FaxSubaddress"}, {0x885E, L"FaxRecvTime"}, {0x9000, L"ExifVersion"}, {0x9003, L"DateTimeOriginal"},
  {0x9004, L"DateTimeDigitized"}, {0x9010, L"OffsetTime"}, {0x9011, L"OffsetTimeOriginal"}, {0x9012, L"OffsetTimeDigitized"},
  {0x9101, L"ComponentsConfiguration"}, {0x9102, L"CompressedBitsPerPixel"}, {0x9201, L"ShutterSpeedValue"}, {0x9202, L"ApertureValue"},
  {0x9203, L"BrightnessValue"}, {0x9204, L"ExposureBiasValue"}, {0x9205, L"MaxApertureValue"}, {0x9206, L"SubjectDistance"},
  {0x9207, L"MeteringMode"}, {0x9208, L"LightSource"}, {0x9209, L"Flash"}, {0x920A, L"FocalLength"},
  {0x920B, L"FlashEnergy2"}, {0x920C, L"SpatialFrequencyResponse2"}, {0x920D, L"Noise"}, {0x920E, L"FocalPlaneXResolution2"},
  {0x920F, L"FocalPlaneYResolution2"}, {0x9210, L"FocalPlaneResolutionUnit2"}, {0x9211, L"ImageNumber"}, {0x9212, L"SecurityClassification"},
  {0x9213, L"ImageHistory"}, {0x9214, L"SubjectArea"}, {0x9215, L"ExposureIndex2"}, {0x9216, L"TIFFEPStandardID"},
  {0x9217, L"SensingMethod2"}, {0x927C, L"MakerNote"}, {0x9286, L"UserComment"}, {0x9290, L"SubsecTime"},
  {0x9291, L"SubsecTimeOriginal"}, {0x9292, L"SubsecTimeDigitized"}, {0x935C, L"ImageSourceData"}, {0x9400, L"AmbientTemperature"},
  {0x9401, L"Humidity"}, {0x9402, L"Pressure"}, {0x9403, L"WaterDepth"}, {0x9404, L"Acceleration"},
  {0x9405, L"CameraElevationAngle"}, {0x9C9B, L"XPTitle"}, {0x9C9C, L"XPComment"}, {0x9C9D, L"XPAuthor"},
  {0x9C9E, L"XPKeywords"}, {0x9C9F, L"XPSubject"}, {0xA000, L"FlashpixVersion"}, {0xA001, L"ColorSpace"},
  {0xA002, L"PixelXDimension"}, {0xA003, L"PixelYDimension"}, {0xA004, L"RelatedSoundFile"}, {0xA20B, L"FlashEnergy"},
  {0xA20C, L"SpatialFrequencyResponse"}, {0xA20E, L"FocalPlaneXResolution"}, {0xA20F, L"FocalPlaneYResolution"}, {0xA210, L"FocalPlaneResolutionUnit"},
  {0xA214, L"SubjectLocation"}, {0xA215, L"ExposureIndex"}, {0xA217, L"SensingMethod"}, {0xA300, L"FileSource"},
  {0xA301, L"SceneType"}, {0xA302, L"CFAPattern"}, {0xA401, L"CustomRendered"}, {0xA402, L"ExposureMode"},
  {0xA403, L"WhiteBalance"}, {0xA404, L"DigitalZoomRatio"}, {0xA405, L"FocalLengthIn35mmFilm"}, {0xA406, L"SceneCaptureType"},
  {0xA407, L"GainControl"}, {0xA408, L"Contrast"}, {0xA409, L"Saturation"}, {0xA40A, L"Sharpness"},
  {0xA40B, L"DeviceSettingDescription"}, {0xA40C, L"SubjectDistanceRange"}, {0xA420, L"ImageUniqueID"}, {0xA430, L"OwnerName"},
  {0xA431, L"SerialNumber"}, {0xA432, L"LensInfo"}, {0xA433, L"LensMake"}, {0xA434, L"LensModel"},
  {0xA435, L"LensSerialNumber"}, {0xA480, L"GDALMetadata"}, {0xA481, L"GDALNoData"},
};

constexpr TagName IptcTags[] = {
  {0, L"RecordVersion"}, {3, L"ObjectType"}, {4, L"ObjectAttribute"}, {5, L"Title"}, {7, L"EditStatus"},
  {8, L"EditorialUpdate"}, {10, L"Priority"}, {12, L"SubjectReference"}, {15, L"Category"}, {20, L"SupplementalCategories"},
  {22, L"FixtureIdentifier"}, {25, L"Keyword"}, {26, L"LocationCode"}, {27, L"LocationName"}, {30, L"ReleaseDate"},
  {35, L"ReleaseTime"}, {37, L"ExpirationDate"}, {38, L"ExpirationTime"}, {40, L"SpecialInstructions"}, {42, L"ActionAdvised"},
  {45, L"ReferenceService"}, {47, L"ReferenceDate"}, {50, L"ReferenceNumber"}, {55, L"CreatedDate"}, {60, L"CreatedTime"},
  {62, L"DigitalCreationDate"}, {63, L"DigitalCreationTime"}, {65, L"OriginatingProgram"}, {70, L"ProgramVersion"},
  {75, L"ObjectCycle"}, {80, L"Byline"}, {85, L"BylineTitle"}, {90, L"City"}, {92, L"SubLocation"}, {95, L"ProvinceState"},
  {100, L"CountryCode"}, {101, L"Country"}, {103, L"OriginalTransmissionReference"}, {105, L"Headline"}, {110, L"Credit"},
  {115, L"Source"}, {116, L"CopyrightNotice"}, {118, L"Contact"}, {120, L"Caption"}, {121, L"LocalCaption"},
  {122, L"CaptionWriter"}, {130, L"ImageType"}, {131, L"ImageOrientation"},
};

// Unknown tags print as their number, which is what .NET's Enum.ToString does.
template <size_t N>
std::wstring Lookup(const TagName (&table)[N], unsigned tag)
{
  for (const auto& entry : table) {
    if (entry.tag == tag) return entry.name;
  }
  if (tag >= 200 && tag <= 219 && &table[0] == &IptcTags[0]) return L"CustomField" + std::to_wstring(tag - 199);
  return std::to_wstring(tag);
}

// ===================== EXIF =======================

class TiffReader {
public:
  TiffReader(const uint8_t* bytes, size_t size) : data(bytes), length(size) {}
  bool little = true;
  bool Has(size_t offset, size_t count) const { return offset <= length && count <= length - offset; }
  uint16_t U16(size_t offset) const
  {
    return little ? static_cast<uint16_t>(data[offset] | data[offset + 1] << 8)
                  : static_cast<uint16_t>(data[offset] << 8 | data[offset + 1]);
  }
  uint32_t U32(size_t offset) const
  {
    return little ? static_cast<uint32_t>(data[offset] | data[offset + 1] << 8 | data[offset + 2] << 16 | static_cast<uint32_t>(data[offset + 3]) << 24)
                  : static_cast<uint32_t>(static_cast<uint32_t>(data[offset]) << 24 | data[offset + 1] << 16 | data[offset + 2] << 8 | data[offset + 3]);
  }
  uint64_t U64(size_t offset) const
  {
    const uint64_t a = U32(offset), b = U32(offset + 4);
    return little ? (b << 32 | a) : (a << 32 | b);
  }
  const uint8_t* data;
  size_t length;
};

std::wstring FormatFloat(double value)
{
  if (std::isnan(value)) return L"NaN";
  if (std::isinf(value)) return value > 0 ? L"\x221E" : L"-\x221E";
  return FormatDouble(value);
}

std::wstring FormatRational(long long numerator, long long denominator)
{
  if (denominator == 0) return numerator == 0 ? L"Indeterminate" : numerator > 0 ? L"PositiveInfinity" : L"NegativeInfinity";
  if (denominator == 1) return std::to_wstring(numerator);
  return std::to_wstring(numerator) + L"/" + std::to_wstring(denominator);
}

size_t TypeSize(uint16_t type)
{
  switch (type) {
  case 1: case 2: case 6: case 7: return 1;
  case 3: case 8: return 2;
  case 4: case 9: case 11: case 13: return 4;
  case 5: case 10: case 12: return 8;
  default: return 0;
  }
}

/*****************************************************************************
 * FormatValue
 *
 * Mirrors the GetValue() types Magick.NET returns and how 1.x printed them:
 * byte arrays as hex, other arrays comma separated, rationals as "n/d".
 *
 *****************************************************************************/
std::wstring FormatValue(const TiffReader& r, uint16_t type, uint32_t count, size_t at)
{
  if (type == 2) {
    std::string text(reinterpret_cast<const char*>(r.data + at), count);
    const auto nul = text.find('\0');
    if (nul != std::string::npos) text.resize(nul);
    return Widen(text);
  }
  if ((type == 1 || type == 7) && count != 1) return Metadata::HexString(r.data + at, count);
  const size_t size = TypeSize(type);
  std::wstring result;
  for (uint32_t i = 0; i < count; ++i) {
    const size_t p = at + i * size;
    std::wstring item;
    switch (type) {
    case 1: case 7: item = std::to_wstring(r.data[p]); break;
    case 6: item = std::to_wstring(static_cast<int8_t>(r.data[p])); break;
    case 3: item = std::to_wstring(r.U16(p)); break;
    case 8: item = std::to_wstring(static_cast<int16_t>(r.U16(p))); break;
    case 4: case 13: item = std::to_wstring(r.U32(p)); break;
    case 9: item = std::to_wstring(static_cast<int32_t>(r.U32(p))); break;
    case 5: item = FormatRational(r.U32(p), r.U32(p + 4)); break;
    case 10: item = FormatRational(static_cast<int32_t>(r.U32(p)), static_cast<int32_t>(r.U32(p + 4))); break;
    case 11: { const uint32_t bits = r.U32(p); float f; memcpy(&f, &bits, 4); item = FormatFloat(f); break; }
    case 12: { const uint64_t bits = r.U64(p); double d; memcpy(&d, &bits, 8); item = FormatFloat(d); break; }
    default: break;
    }
    if (i > 0) result += L", ";
    result += item;
  }
  return result;
}

void ReadIfd(const TiffReader& r, size_t offset, std::vector<MediaDetail>& out, size_t& exifIfd, size_t& gpsIfd)
{
  if (!r.Has(offset, 2)) return;
  const uint16_t entries = r.U16(offset);
  for (uint16_t i = 0; i < entries; ++i) {
    const size_t entry = offset + 2 + static_cast<size_t>(i) * 12;
    if (!r.Has(entry, 12)) return;
    const uint16_t tag = r.U16(entry);
    const uint16_t type = r.U16(entry + 2);
    const uint32_t count = r.U32(entry + 4);
    const size_t size = TypeSize(type);
    if (size == 0 || count == 0) continue;
    const uint64_t bytes = static_cast<uint64_t>(size) * count;
    const size_t at = bytes <= 4 ? entry + 8 : r.U32(entry + 8);
    if (bytes > r.length || !r.Has(at, static_cast<size_t>(bytes))) continue;
    if (tag == 0x8769) { exifIfd = r.U32(at); continue; }
    if (tag == 0x8825) { gpsIfd = r.U32(at); continue; }
    out.push_back({ L"EXIF / " + Lookup(ExifTags, tag), FormatValue(r, type, count, at) });
  }
}

} // namespace

std::wstring Metadata::HexString(const uint8_t* data, size_t length)
{
  static constexpr wchar_t digits[] = L"0123456789ABCDEF";
  std::wstring hex;
  hex.reserve(length * 2);
  for (size_t i = 0; i < length; ++i) {
    hex += digits[data[i] >> 4];
    hex += digits[data[i] & 15];
  }
  return hex;
}

/*****************************************************************************
 * Metadata::ReadExif
 *
 * Reads IFD0 and the Exif and GPS sub-IFDs it points to. The pointer tags
 * themselves and the thumbnail IFD1 are not listed, as in Magick.NET.
 *
 *****************************************************************************/
std::vector<MediaDetail> Metadata::ReadExif(const uint8_t* data, size_t length)
{
  std::vector<MediaDetail> out;
  if (length >= 6 && memcmp(data, "Exif\0\0", 6) == 0) {
    data += 6;
    length -= 6;
  }
  TiffReader r(data, length);
  if (length < 8) return out;
  if (data[0] == 'I' && data[1] == 'I') r.little = true;
  else if (data[0] == 'M' && data[1] == 'M') r.little = false;
  else return out;
  if (r.U16(2) != 42) return out;
  size_t exifIfd = 0, gpsIfd = 0, unused1 = 0, unused2 = 0;
  ReadIfd(r, r.U32(4), out, exifIfd, gpsIfd);
  if (exifIfd) ReadIfd(r, exifIfd, out, unused1, unused2);
  if (gpsIfd) ReadIfd(r, gpsIfd, out, unused1, unused2);
  return out;
}

// ===================== IPTC =======================

std::vector<MediaDetail> Metadata::ReadIptc(const uint8_t* data, size_t length)
{
  std::vector<MediaDetail> out;
  size_t i = 0;
  while (i + 4 < length) {
    if (data[i++] != 0x1C) continue;
    ++i;   // record number; Magick.NET keys tags by dataset only
    const unsigned tag = data[i++];
    size_t count = static_cast<size_t>(data[i] << 8 | data[i + 1]);
    i += 2;
    if (count > length - i) count = length - i;
    out.push_back({ L"IPTC / " + Lookup(IptcTags, tag), Widen(std::string_view(reinterpret_cast<const char*>(data + i), count)) });
    i += count;
  }
  return out;
}

// ===================== ICC =======================

/*****************************************************************************
 * Metadata::IccDescription
 *
 * Finds the 'desc' tag in the tag table and decodes it. Returns an empty
 * string when the profile has none; the UI then says "Embedded profile".
 *
 *****************************************************************************/
std::wstring Metadata::IccDescription(const uint8_t* data, size_t length)
{
  TiffReader r(data, length);
  r.little = false;
  if (length < 132) return {};
  const uint32_t tags = r.U32(128);
  for (uint32_t i = 0; i < tags && i < 1024; ++i) {
    const size_t entry = 132 + static_cast<size_t>(i) * 12;
    if (!r.Has(entry, 12)) break;
    if (memcmp(data + entry, "desc", 4) != 0) continue;
    const size_t offset = r.U32(entry + 4);
    const size_t size = r.U32(entry + 8);
    if (!r.Has(offset, size) || size < 12) return {};
    if (memcmp(data + offset, "desc", 4) == 0) {
      const size_t count = r.U32(offset + 8);
      if (!r.Has(offset + 12, count)) return {};
      std::string text(reinterpret_cast<const char*>(data + offset + 12), count);
      const auto nul = text.find('\0');
      if (nul != std::string::npos) text.resize(nul);
      return Widen(text);
    }
    if (memcmp(data + offset, "mluc", 4) == 0 && size >= 28) {
      const size_t records = r.U32(offset + 8);
      if (records == 0) return {};
      // First record: language, country, length, offset (relative to the tag)
      const size_t textLength = r.U32(offset + 20);
      const size_t textOffset = offset + r.U32(offset + 24);
      if (!r.Has(textOffset, textLength)) return {};
      std::wstring text;
      for (size_t c = 0; c + 1 < textLength; c += 2) text += static_cast<wchar_t>(r.U16(textOffset + c));
      const auto nul = text.find(L'\0');
      if (nul != std::wstring::npos) text.resize(nul);
      return text;
    }
    return {};
  }
  return {};
}

// ===================== XMP =======================

namespace {

struct ComRelease {
  void operator()(IUnknown* p) const noexcept { if (p) p->Release(); }
};
template <typename T> using ComPtr = std::unique_ptr<T, ComRelease>;

[[noreturn]] void XmlFailed(HRESULT hr)
{
  wchar_t code[16];
  swprintf_s(code, L"0x%08X", static_cast<unsigned>(hr));
  throw AppError(std::wstring(L"The XMP packet is not valid XML (") + code + L").", AppError::Kind::InvalidData);
}

} // namespace

/*****************************************************************************
 * Metadata::ReadXmp
 *
 * Walks the packet with XmlLite (DTDs prohibited, no external resolution)
 * and emits rows in document order: an element's attributes, then its text
 * when it has no child elements. Paths are local names joined with "/", as
 * the 1.x LINQ to XML code built them.
 *
 *****************************************************************************/
std::vector<MediaDetail> Metadata::ReadXmp(const uint8_t* data, size_t length)
{
  std::vector<MediaDetail> out;
  IStream* rawStream = SHCreateMemStream(data, static_cast<UINT>(length));
  if (!rawStream) throw AppError(L"Out of memory reading XMP.");
  ComPtr<IStream> stream(rawStream);
  IXmlReader* rawReader = nullptr;
  HRESULT hr = CreateXmlReader(__uuidof(IXmlReader), reinterpret_cast<void**>(&rawReader), nullptr);
  if (FAILED(hr)) XmlFailed(hr);
  ComPtr<IXmlReader> reader(rawReader);
  reader->SetProperty(XmlReaderProperty_DtdProcessing, DtdProcessing_Prohibit);
  reader->SetProperty(XmlReaderProperty_XmlResolver, 0);
  hr = reader->SetInput(stream.get());
  if (FAILED(hr)) XmlFailed(hr);

  struct Element {
    std::wstring path;
    bool hasElements = false;
    std::wstring text;
  };
  std::vector<Element> stack;
  auto finish = [&](Element& element) {
    if (!element.hasElements && !Trim(element.text).empty()) out.push_back({ L"XMP / " + element.path, element.text });
  };
  XmlNodeType node{};
  for (;;) {
    hr = reader->Read(&node);
    if (hr == S_FALSE) break;
    if (FAILED(hr)) XmlFailed(hr);
    if (node == XmlNodeType_Element) {
      const wchar_t* local = nullptr;
      reader->GetLocalName(&local, nullptr);
      if (!stack.empty()) stack.back().hasElements = true;
      Element element;
      element.path = stack.empty() ? std::wstring(local) : stack.back().path + L"/" + local;
      const BOOL empty = reader->IsEmptyElement();
      for (HRESULT more = reader->MoveToFirstAttribute(); more == S_OK; more = reader->MoveToNextAttribute()) {
        const wchar_t* prefix = nullptr;
        const wchar_t* name = nullptr;
        const wchar_t* value = nullptr;
        reader->GetPrefix(&prefix, nullptr);
        reader->GetLocalName(&name, nullptr);
        reader->GetValue(&value, nullptr);
        const bool declaration = (prefix && wcscmp(prefix, L"xmlns") == 0) || (!(prefix && *prefix) && wcscmp(name, L"xmlns") == 0);
        if (!declaration) out.push_back({ L"XMP / " + element.path + L"/@" + name, value });
      }
      reader->MoveToElement();
      if (empty) finish(element);
      else stack.push_back(std::move(element));
    } else if (node == XmlNodeType_EndElement) {
      if (stack.empty()) continue;
      Element element = std::move(stack.back());
      stack.pop_back();
      finish(element);
      // XElement.Value includes descendant text; only leaves print it, but
      // keep the text so a parent's emptiness test matches LINQ to XML.
      if (!stack.empty()) stack.back().text += element.text;
    } else if (node == XmlNodeType_Text || node == XmlNodeType_CDATA || node == XmlNodeType_Whitespace) {
      if (stack.empty()) continue;
      const wchar_t* value = nullptr;
      reader->GetValue(&value, nullptr);
      stack.back().text += value;
    }
  }
  return out;
}

} // namespace wvista
