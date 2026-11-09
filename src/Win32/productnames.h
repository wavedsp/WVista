/************************************************************************
 *
 *  WVista - Product Names
 *
 *  FILE:      productnames.h
 *
 *  PURPOSE:   The strings that both the resource compiler (VERSIONINFO in
 *             app.rc) and the C++ product descriptors (product.cpp) need.
 *             rc.exe only understands the preprocessor, so these stay
 *             plain macros; WVISTA_PRODUCT selects one set for app.rc.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#pragma once

// The values of WVISTA_PRODUCT, one per executable (see CMakeLists.txt).
#define WVISTA_PRODUCT_WVISTA 0
#define WVISTA_PRODUCT_WINIPV 1
#define WVISTA_PRODUCT_WINVMP 2

#define WVISTA_NAME_0 "WVista"
#define WVISTA_DESCRIPTION_0 "WaveDSP image and video viewer"
#define WVISTA_EXECUTABLE_0 "wvista"

#define WVISTA_NAME_1 "WinIPV"
#define WVISTA_DESCRIPTION_1 "Image and Photo Viewer for Windows"
#define WVISTA_EXECUTABLE_1 "winipv"

#define WVISTA_NAME_2 "WinVMP"
#define WVISTA_DESCRIPTION_2 "Movie and Video Player for Windows"
#define WVISTA_EXECUTABLE_2 "winvmp"
