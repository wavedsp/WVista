/************************************************************************
 *
 *  WVista - Version Information
 *
 *  FILE:      version.h
 *
 *  PURPOSE:   The one place the release number lives: change the three
 *             numbers below. The About dialog, VERSIONINFO, CMake's
 *             project(VERSION), the manifest and the installer all read
 *             it from here.
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#pragma once

#define WVISTA_VERSION_MAJOR 2
#define WVISTA_VERSION_MINOR 1
#define WVISTA_VERSION_PATCH 0

#define WVISTA_VERSION_TEXT_(major, minor, patch) #major "." #minor "." #patch
#define WVISTA_VERSION_TEXT(major, minor, patch) WVISTA_VERSION_TEXT_(major, minor, patch)
#define WVISTA_VERSION_STRING WVISTA_VERSION_TEXT(WVISTA_VERSION_MAJOR, WVISTA_VERSION_MINOR, WVISTA_VERSION_PATCH)
#define WVISTA_VERSION_WSTRING L"" WVISTA_VERSION_STRING
