/************************************************************************
 *
 *  WVista - SDR Colour Conversion
 *
 *  FILE:      sdrcolor.cpp
 *
 *  PURPOSE:   PQ / HLG decoding, gamut conversion and the luminance tone
 *             curve. Ported unchanged from 1.x so both versions render HDR
 *             images identically.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#include "sdrcolor.h"
#include "util.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace wvista {

/*****************************************************************************
 * ImageColor::Parse
 *
 * Takes the first two integers of the CICP text; anything with fewer is a
 * damaged attribute and fails the decode rather than guessing.
 *
 *****************************************************************************/
ImageColor ImageColor::Parse(std::string_view cicp)
{
  if (Trim(Widen(cicp)).empty()) return {};
  std::vector<int> values;
  for (size_t i = 0; i < cicp.size();) {
    if (cicp[i] >= '0' && cicp[i] <= '9') {
      long long value = 0;
      while (i < cicp.size() && cicp[i] >= '0' && cicp[i] <= '9') {
        value = std::min<long long>(value * 10 + (cicp[i] - '0'), 1'000'000'000);
        ++i;
      }
      values.push_back(static_cast<int>(value));
    } else {
      ++i;
    }
  }
  if (values.size() < 2) throw AppError(L"Invalid image color metadata: " + Widen(cicp), AppError::Kind::InvalidData);
  return { values[0], values[1] };
}

// ===================== Transfer functions =======================

double SdrColor::DecodePq(double value)
{
  constexpr double m1 = 2610.0 / 16384, m2 = 2523.0 / 32;
  constexpr double c1 = 3424.0 / 4096, c2 = 2413.0 / 128, c3 = 2392.0 / 128;
  const double p = std::pow(std::clamp(value, 0.0, 1.0), 1 / m2);
  return 10000 * std::pow(std::max(p - c1, 0.0) / (c2 - c3 * p), 1 / m1);
}

double SdrColor::DecodeHlg(double value)
{
  return value <= 0.5 ? value * value / 3 : (std::exp((value - 0.55991073) / 0.17883277) + 0.28466892) / 12;
}

double SdrColor::LinearToSrgb(double value)
{
  return value <= 0.0031308 ? 12.92 * value : 1.055 * std::pow(value, 1 / 2.4) - 0.055;
}

static double SrgbToLinear(double value)
{
  return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
}

namespace {

// PQ normalised so 203 cd/m2 (BT.2408 reference white) maps to 1.0.
struct Tables {
  std::array<double, 4097> pq{};
  std::array<double, 4097> hlg{};
  Tables()
  {
    for (int i = 0; i <= 4096; ++i) {
      pq[static_cast<size_t>(i)] = SdrColor::DecodePq(i / 4096.0) / 203;
      hlg[static_cast<size_t>(i)] = SdrColor::DecodeHlg(i / 4096.0);
    }
  }
};

const Tables& Lut()
{
  static const Tables tables;
  return tables;
}

double Lookup(const std::array<double, 4097>& table, double value)
{
  const double index = std::clamp(value, 0.0, 1.0) * 4096;
  const int lower = std::min(static_cast<int>(index), 4095);
  return table[static_cast<size_t>(lower)] + (table[static_cast<size_t>(lower) + 1] - table[static_cast<size_t>(lower)]) * (index - lower);
}

double Compress(double channel, double luminance)
{
  if (channel > 1 && channel > luminance) return (1 - luminance) / (channel - luminance);
  if (channel < 0 && channel < luminance) return luminance / (luminance - channel);
  return 1;
}

} // namespace

/*****************************************************************************
 * SdrColor::Convert
 *
 * Linearise, apply the HLG OOTF, convert primaries to BT.709, compress
 * luminance with an extended Reinhard curve whose white point is the
 * content peak, then pull out-of-gamut channels towards the luminance so
 * hue survives instead of clipping per channel.
 *
 *****************************************************************************/
Rgb SdrColor::Convert(double r, double g, double b, const ImageColor& color)
{
  auto decode = [&](double value) {
    switch (color.transfer) {
    case 16: return Lookup(Lut().pq, value);
    case 18: return Lookup(Lut().hlg, value);
    case 8: return value;
    case 1: case 6: case 14: case 15: return value < 0.081 ? value / 4.5 : std::pow((value + 0.099) / 1.099, 1 / 0.45);
    case 2: case 13: return SrgbToLinear(value);
    default: throw AppError(L"Image transfer characteristic " + std::to_wstring(color.transfer) + L" is not supported.",
      AppError::Kind::NotSupported);
    }
  };
  r = decode(r);
  g = decode(g);
  b = decode(b);
  if (color.transfer == 18) {
    const double luminance = color.primaries == 9 ? 0.2627 * r + 0.6780 * g + 0.0593 * b : 0.2126 * r + 0.7152 * g + 0.0722 * b;
    const double factor = std::pow(std::max(luminance, 0.0), 0.2) * color.peakNits / 203;
    r *= factor;
    g *= factor;
    b *= factor;
  }
  switch (color.primaries) {
  case 1: case 2:
    break;
  case 9: {
    const double r2 = 1.660491 * r - 0.587641 * g - 0.072850 * b;
    const double g2 = -0.124550 * r + 1.132900 * g - 0.008349 * b;
    const double b2 = -0.018151 * r - 0.100579 * g + 1.118730 * b;
    r = r2; g = g2; b = b2;
    break;
  }
  case 12: {
    const double r2 = 1.224745 * r - 0.224904 * g;
    const double g2 = -0.042058 * r + 1.042081 * g;
    const double b2 = -0.019642 * r - 0.078655 * g + 1.098537 * b;
    r = r2; g = g2; b = b2;
    break;
  }
  default:
    throw AppError(L"Image color primaries " + std::to_wstring(color.primaries) + L" need an ICC profile.", AppError::Kind::NotSupported);
  }
  const double y = std::max(0.0, 0.2126 * r + 0.7152 * g + 0.0722 * b);
  double mapped = y;
  if (color.IsHdr()) {
    const double white = std::max(1.0, color.peakNits / 203);
    mapped = std::clamp(y * (1 + y / (white * white)) / (1 + y), 0.0, 1.0);
    const double scale = y > 1e-12 ? mapped / y : 0;
    r *= scale;
    g *= scale;
    b *= scale;
  }
  mapped = std::clamp(mapped, 0.0, 1.0);
  const double chroma = std::min(1.0, std::min(Compress(r, mapped), std::min(Compress(g, mapped), Compress(b, mapped))));
  return { LinearToSrgb(std::clamp(mapped + (r - mapped) * chroma, 0.0, 1.0)),
    LinearToSrgb(std::clamp(mapped + (g - mapped) * chroma, 0.0, 1.0)),
    LinearToSrgb(std::clamp(mapped + (b - mapped) * chroma, 0.0, 1.0)) };
}

} // namespace wvista
