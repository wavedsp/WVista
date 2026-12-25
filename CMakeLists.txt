cmake_minimum_required(VERSION 3.24)
# The version is set only in src/Win32/version.h.
file(STRINGS src/Win32/version.h WVISTA_VERSION_LINES REGEX "^#define WVISTA_VERSION_(MAJOR|MINOR|PATCH) +[0-9]+")
string(REGEX REPLACE ".*MAJOR +([0-9]+).*MINOR +([0-9]+).*PATCH +([0-9]+).*" "\\1.\\2.\\3" WVISTA_VERSION "${WVISTA_VERSION_LINES}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS src/Win32/version.h)
project(WVista VERSION ${WVISTA_VERSION} LANGUAGES CXX RC)

if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "WVista requires 64-bit Windows (x64 or ARM64).")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(WVISTA_NATIVE "${CMAKE_CURRENT_SOURCE_DIR}/native" CACHE PATH "libmpv and ImageMagick from get-dependencies.ps1")
set(WVISTA_MAGICK "${WVISTA_NATIVE}/imagemagick")
if(NOT EXISTS "${WVISTA_MAGICK}/include/MagickCore/MagickCore.h" OR NOT EXISTS "${WVISTA_NATIVE}/include/mpv/client.h")
  message(FATAL_ERROR "Native dependencies are missing. Run get-dependencies.ps1 first.")
endif()

# Platform-free logic and the decoders, shared by the application and the tests.
add_library(wvista_core STATIC
  src/Win32/util.cpp
  src/Win32/json.cpp
  src/Win32/models.cpp
  src/Win32/sdrcolor.cpp
  src/Win32/metadata.cpp
  src/Win32/imageloader.cpp
  src/Win32/magick.cpp
  src/Win32/mpvplayer.cpp
  src/Win32/product.cpp
  src/Win32/formatprobe.cpp
)
target_include_directories(wvista_core PUBLIC src/Win32)
target_include_directories(wvista_core SYSTEM PRIVATE "${WVISTA_MAGICK}/include" "${WVISTA_NATIVE}/include")
target_compile_definitions(wvista_core PUBLIC UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
# The static CRT hides _DLL, so ImageMagick's headers must be told they import from DLLs.
target_compile_definitions(wvista_core PRIVATE _MAGICKDLL_)
target_link_libraries(wvista_core PUBLIC "${WVISTA_MAGICK}/lib/CORE_RL_MagickCore_.lib" delayimp
  windowscodecs ole32 oleaut32 propsys shlwapi xmllite bcrypt)

# The user interface, compiled once and linked into the three products.
add_library(wvista_ui STATIC
  src/Win32/async.cpp
  src/Win32/mainmedia.cpp
  src/Win32/theme.cpp
  src/Win32/graphics.cpp
  src/Win32/panel.cpp
  src/Win32/folderlist.cpp
  src/Win32/folderpanel.cpp
  src/Win32/viewpanel.cpp
  src/Win32/controlspanel.cpp
  src/Win32/metadatagrid.cpp
  src/Win32/menubar.cpp
  src/Win32/mainwindow.cpp
  src/Win32/about.cpp
  src/Win32/helpwindow.cpp
  src/Win32/associations.cpp
)
target_link_libraries(wvista_ui PUBLIC wvista_core comctl32 comdlg32 shell32 dwmapi uxtheme d2d1 dwrite wtsapi32)

# One executable per product. Only currentproduct.cpp, main.cpp and the
# resources see WVISTA_PRODUCT; the manifest is configured per product from
# the names in productnames.h, so they are written down only once.
file(READ src/Win32/productnames.h WVISTA_PRODUCT_HEADER)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS src/Win32/productnames.h)
set(WVISTA_EXECUTABLES)
foreach(index RANGE 2)
  string(REGEX MATCH "#define WVISTA_EXECUTABLE_${index} \"([^\"]+)\"" match "${WVISTA_PRODUCT_HEADER}")
  set(target "${CMAKE_MATCH_1}")
  string(REGEX MATCH "#define WVISTA_NAME_${index} \"([^\"]+)\"" match "${WVISTA_PRODUCT_HEADER}")
  set(WVISTA_PRODUCT_NAME "${CMAKE_MATCH_1}")
  string(REGEX MATCH "#define WVISTA_DESCRIPTION_${index} \"([^\"]+)\"" match "${WVISTA_PRODUCT_HEADER}")
  set(WVISTA_PRODUCT_DESCRIPTION "${CMAKE_MATCH_1}")
  if(NOT target OR NOT WVISTA_PRODUCT_NAME OR NOT WVISTA_PRODUCT_DESCRIPTION)
    message(FATAL_ERROR "productnames.h does not define product ${index}.")
  endif()
  set(resources "${CMAKE_CURRENT_BINARY_DIR}/resources/${target}")
  configure_file(src/Win32/app.manifest.in "${resources}/product.manifest" @ONLY)
  add_executable(${target} WIN32 src/Win32/main.cpp src/Win32/currentproduct.cpp src/Win32/app.rc)
  target_compile_definitions(${target} PRIVATE WVISTA_PRODUCT=${index})
  target_include_directories(${target} PRIVATE "${resources}")
  target_link_libraries(${target} PRIVATE wvista_ui)
  # The manifest is embedded by app.rc; keep the linker from adding a second one.
  target_link_options(${target} PRIVATE /MANIFEST:NO /DELAYLOAD:CORE_RL_MagickCore_.dll)
  list(APPEND WVISTA_EXECUTABLES ${target})
endforeach()

# WVista.wlx64, the image viewer as a Total Commander Lister plugin.
# Total Commander is x64 only, so an ARM64 build leaves it out.
if(CMAKE_CXX_COMPILER_ARCHITECTURE_ID MATCHES "^ARM")
  set(WVISTA_LISTER_DEFAULT OFF)
else()
  set(WVISTA_LISTER_DEFAULT ON)
endif()
option(WVISTA_LISTER "Build the Total Commander Lister plugin (WVista.wlx64)" ${WVISTA_LISTER_DEFAULT})
if(WVISTA_LISTER)
  add_library(wvista_lister SHARED src/Win32/lister.cpp src/Win32/lister.rc src/Win32/lister.def)
  target_link_libraries(wvista_lister PRIVATE wvista_ui)
  target_link_options(wvista_lister PRIVATE /DELAYLOAD:CORE_RL_MagickCore_.dll)
  set_target_properties(wvista_lister PROPERTIES OUTPUT_NAME WVista SUFFIX ".wlx64" PDB_NAME WVista.wlx64
    ARCHIVE_OUTPUT_NAME wvista_lister)

  # WVista_wlx.zip: Total Commander offers to install a plugin from an archive with
  # pluginst.inf at its root. `file=` names the 32-bit file; 64-bit Total Commander
  # appends "64" itself.
  set(WVISTA_PACKAGE "${CMAKE_CURRENT_BINARY_DIR}/lister-package")
  # The build changes into WORKING_DIRECTORY before any command runs.
  file(MAKE_DIRECTORY "${WVISTA_PACKAGE}")
  file(GLOB magick_files CONFIGURE_DEPENDS "${WVISTA_MAGICK}/*.dll" "${WVISTA_MAGICK}/*.xml" "${WVISTA_MAGICK}/*.icc")
  file(GLOB licence_files CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/licenses/*")
  # Not in the plugin: libmpv with FFmpeg and Vulkan, and 1.x's Magick.NET.
  list(FILTER licence_files EXCLUDE REGEX "/(Magick\\.NET|FFmpeg|mpv|Vulkan)[^/]*$")
  add_custom_command(TARGET wvista_lister POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E rm -rf imagemagick licenses
    COMMAND "${CMAKE_COMMAND}" -E make_directory imagemagick licenses
    COMMAND "${CMAKE_COMMAND}" -E copy "$<TARGET_FILE:wvista_lister>" "${CMAKE_CURRENT_SOURCE_DIR}/src/Win32/pluginst.inf" .
    COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE" LICENSE.txt
    COMMAND "${CMAKE_COMMAND}" -E copy ${magick_files} imagemagick
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${WVISTA_MAGICK}/modules" imagemagick/modules
    COMMAND "${CMAKE_COMMAND}" -E copy ${licence_files} "${CMAKE_CURRENT_SOURCE_DIR}/native-dependencies.json" licenses
    COMMAND "${CMAKE_COMMAND}" -E rm -f "$<TARGET_FILE_DIR:wvista_lister>/WVista_wlx.zip"
    COMMAND "${CMAKE_COMMAND}" -E tar cf "$<TARGET_FILE_DIR:wvista_lister>/WVista_wlx.zip" --format=zip
      WVista.wlx64 pluginst.inf LICENSE.txt imagemagick licenses
    WORKING_DIRECTORY "${WVISTA_PACKAGE}"
    VERBATIM
  )
endif()

if(MSVC)
  # The executables depend on this target, so on a clean build their folder does not exist yet;
  # without it the first copy would create a file named after the folder.
  add_custom_target(wvista_runtime ALL
    COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:wvista>"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${WVISTA_NATIVE}/libmpv-2.dll" "$<TARGET_FILE_DIR:wvista>"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${WVISTA_NATIVE}/vulkan-1.dll" "$<TARGET_FILE_DIR:wvista>"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${WVISTA_MAGICK}" "$<TARGET_FILE_DIR:wvista>/imagemagick"
  )
  foreach(target IN LISTS WVISTA_EXECUTABLES)
    add_dependencies(${target} wvista_runtime)
  endforeach()
endif()

include(CTest)
if(BUILD_TESTING)
  add_executable(wvista_tests tests/Native/tests.cpp src/Win32/associations.cpp)
  target_link_libraries(wvista_tests PRIVATE wvista_core shell32 advapi32)
  # Fixtures are written through MagickCore, after Magick::Load has mapped the private DLL set.
  target_include_directories(wvista_tests SYSTEM PRIVATE "${WVISTA_MAGICK}/include")
  target_compile_definitions(wvista_tests PRIVATE _MAGICKDLL_)
  target_link_options(wvista_tests PRIVATE /DELAYLOAD:CORE_RL_MagickCore_.dll)
  target_compile_definitions(wvista_tests PRIVATE
    "WVISTA_NATIVE_DIR=L\"${WVISTA_NATIVE}\""
    "WVISTA_SOURCE_DIR=L\"${CMAKE_CURRENT_SOURCE_DIR}\"")
  add_test(NAME native_unit_tests COMMAND wvista_tests)
endif()

if(MSVC)
  set(WVISTA_TARGETS wvista_core wvista_ui ${WVISTA_EXECUTABLES})
  if(WVISTA_LISTER)
    list(APPEND WVISTA_TARGETS wvista_lister)
  endif()
  if(BUILD_TESTING)
    list(APPEND WVISTA_TARGETS wvista_tests)
  endif()
  foreach(target ${WVISTA_TARGETS})
    target_compile_options(${target} PRIVATE /W4 /WX /permissive- /utf-8 /EHsc /MP)
  endforeach()
  foreach(target ${WVISTA_EXECUTABLES})
    target_link_options(${target} PRIVATE /WX)
  endforeach()
endif()
