/************************************************************************
 *
 *  WVista - Current Product
 *
 *  FILE:      currentproduct.cpp
 *
 *  PURPOSE:   The only source compiled per executable: CMake builds it
 *             with WVISTA_PRODUCT set to the product that executable is.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#include "product.h"

#include "productnames.h"

#ifndef WVISTA_PRODUCT
#error WVISTA_PRODUCT must be defined by the build (0 WVista, 1 WinIPV, 2 WinVMP).
#endif

namespace wvista {

const Product& Product::Current()
{
  return For(static_cast<ProductId>(WVISTA_PRODUCT));
}

} // namespace wvista
