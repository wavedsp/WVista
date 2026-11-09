/************************************************************************
 *
 *  WVista - SDR Colour Conversion
 *
 *  FILE:      sdrcolor.h
 *
 *  PURPOSE:   Converts HDR and wide-gamut pixels to SDR sRGB for display.
 *             The viewer always outputs SDR sRGB, so PQ, HLG and linear
 *             HDR images are tone mapped here, and BT.2020 / Display P3
 *             primaries without an ICC profile are converted by matrix.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#pragma once

#include <string_view>

namespace wvista {

// ITU-T H.273 code points: primaries 1 = BT.709, 9 = BT.2020, 12 = P3-D65;
// transfer 8 = linear, 13 = sRGB, 16 = PQ, 18 = HLG.
struct ImageColor {
  int primaries = 1;
  int transfer = 13;
  double peakNits = 1000;
  bool IsHdr() const { return transfer == 16 || transfer == 18 || transfer == 8; }
  // "9/16/9/1" style CICP text; empty text means sRGB.
  static ImageColor Parse(std::string_view cicp);
};

struct Rgb {
  double r, g, b;
};

namespace SdrColor {
double DecodePq(double value);    // returns cd/m2 (0..10000)
double DecodeHlg(double value);   // scene-linear 0..1
double LinearToSrgb(double value);
// Inputs and outputs are normalised 0..1; outputs are sRGB-encoded.
Rgb Convert(double r, double g, double b, const ImageColor& color);
}

} // namespace wvista
