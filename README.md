# WVista

A folder-focused image viewer and video player for Windows.
The application's own source is MIT-licensed. Native media components have
separate licenses.

## Run

Run `bin\wvista.exe` on x64 Windows 10/11 (`bin-arm64\wvista.exe` on Windows on ARM). Keep the entire `bin` directory
together; it is an application directory, not a single-file EXE.
WVista 2.x is a native C++/Win32 application: it needs no .NET runtime, and it
opens its window and first image in well under 100 ms. No VLC, FFmpeg
executable, codec pack or separately installed Visual C++ runtime is required.
Internet access is not used during viewing.

Launching without an argument returns to the active folder tab of the last media
kind and its remembered file. Restored videos
are paused at their saved position; opening a video argument starts autoplay.
Images and videos remember separate main-window sizes, positions and maximized
states. New profiles start maximized; image arguments no longer force fullscreen.
F11 enters fullscreen and Escape returns to the remembered main-window layout.
Multiple independent instances remain supported, and saving one media kind
does not overwrite the other kind's placement saved by another window.

The left browser includes `..` and subfolders, uses Explorer-style natural
ordering, and filters by images or videos according to the opened file. Double
click a folder, or select it and press Enter, to navigate. The Images / Videos
switch selects between two sets of three folder tabs, shown below the file list.
Image tabs start in the Pictures folder and video tabs in the Videos folder (or
the user profile folder when it does not exist); a tab whose folder disappears
falls back to that default. Browsing, opening a file and drag and drop change
the active tab's folder, and each tab keeps its own folder while another one is
active. A folder is the playback queue.

WVista remembers the selected file of the last 200 folders (tab folders are
never evicted), and the playback position of videos. Entering a folder or
switching tabs selects its remembered file; if that file was deleted, the file
now sorted in its place; otherwise the first file. Videos open paused, so
entering a folder never starts sound by itself. A folder without media selects
its first subfolder, never `..`. Going up with `..` keeps the current file on
screen and selects the folder that was left. Opening a specific picture or
refreshing an existing selection keeps that picture rather than decoding the
first file before it.

Main-window playback controls are always visible. The top-right caret folds
the file information. F11 toggles fullscreen. Click a video to pause/resume it;
double-click toggles fullscreen and leaves the pause state unchanged. In
fullscreen, clicking a video to pause it shows the control overlay and clicking
to resume hides it; click an image in fullscreen to show/hide the control
overlay. Drag/drop one file or folder to open it.
Click or drag the position bar to seek; release returns focus to Play without
a rectangular slider focus outline. Right-click a video to pause/resume.

Volume shows its percentage beside a wider slider and goes up to 125%; above
100% libmpv amplifies the audio digitally to lift quietly mastered clips (loud
sources may clip). Dragging snaps to whole
percentages; hover over the slider and use the mouse wheel for 1% adjustments,
or focus it and use arrow keys (1%) / Page Up and Page Down (5%).
Volume, playback mode and fullscreen stay right-aligned; on narrow windows
they move together to a second, right-aligned toolbar row.

Video subtitles are rendered by libmpv, including SRT text and styled ASS.
Put a matching subtitle beside the video (`movie.mp4` with `movie.srt` or
`movie.ass`) for automatic loading. Use **Playback > Load subtitles...** to
select an SRT/ASS with another name, or **Playback > Show subtitles** to hide
and restore subtitles. Loading a subtitle explicitly enables its display.
The toolbar's **CC** button also turns available subtitles on/off. Its adjacent
arrow lists embedded and loaded external subtitle tracks, showing their title
or filename and language when provided. Selecting a track displays it.
Both buttons are disabled when no subtitle track is available; use Load
subtitles to add one. The dropdown is also available in fullscreen controls.
Embedded subtitle tracks also use libmpv's normal selection. Subtitle files
are not added to the folder's media queue; external selection is per video.

**Auto, 1:1 and Fit are image-only sizing buttons** and are disabled for
video. Exactly one is shown pressed, and the choice is remembered. **Auto**, the
default, shows an image 1:1 when it fits the view and fits it when it is
larger. **1:1** maps one image pixel to one physical screen pixel (accounting
for display scaling). **Fit** scales the entire image to the view, enlarging
small images, while retaining its aspect ratio. The zoom percentage is shown
next to the buttons.

Ctrl+wheel (around the pointer), Ctrl+Plus / Ctrl+Minus and the View menu zoom
from a quarter of the fitted size up to 3200%. Zoom steps stop at 100% and at
the fitted size on the way through. While zoomed, no sizing button is pressed;
click one to return to it. When an image is larger than the view, drag it with
the left mouse button, scroll with the wheel (Shift+wheel scrolls
sideways), or use W/A/S/D or Ctrl+arrow keys to move left, right, up and down. Zooming beyond the
loaded preview decodes the image at full size (larger than 24 megapixels:
as large as fits in 24 megapixels). Video always fits the video panel while
retaining its aspect ratio; the fullscreen button enlarges the viewing area, not the
video's native pixel resolution.

Expand file information with its caret, then expand **EXIF / media metadata**
below the existing lines. This section starts collapsed and reads metadata only
on demand. Its scrollable, copyable fields include image EXIF, IPTC, XMP and
decoder attributes, or video container tags, streams, codecs, chapters and
color/audio parameters. Missing tags are not invented.

| Key | Action |
| --- | --- |
| Ctrl+O / Ctrl+Shift+O | Open file / folder |
| Ctrl+N | Another independent window |
| Left / Right | Previous/next image; seek playing video by five seconds; step paused video one frame |
| Ctrl+Left / Ctrl+Right | Previous/next video file (images: move, see below) |
| Space | Play/pause video; start/stop a three-second image slideshow |
| Period / comma | Next / previous video frame |
| F11 / Escape | Fullscreen / return to main window |
| I | Fold/unfold file information |
| Ctrl+Enter (or Ctrl+0) / 0 / 1 | Auto / Fit / actual image pixels |
| Ctrl+wheel, Ctrl+Plus / Ctrl+Minus | Zoom the image in / out |
| Drag, W / A / S / D, Ctrl+arrow keys | Move an image larger than the view |
| F5 | Refresh the folder |
| F1 | Help Topics |

Playback modes: one file, in order, list loop, shuffle, random and repeat one.
Frame stepping pauses video. Backward stepping can be slower because the
decoder must seek to a preceding keyframe.

Use **File > Register Open with associations** to explicitly register supported
extensions for the current user. This never changes Windows' protected
`UserChoice` defaults. Then use Explorer's **Open with > Choose another app** to
choose WVista, optionally as the default.

All user configuration is stored under `%USERPROFILE%\.wvista`, currently in
the atomically saved `settings.json`: appearance, playback options, panel layout
and last-view state, including folder tabs and per-folder file memory (same
fields as XVista's `settings.json`; older settings make the last folder the first tab), plus the detected supported formats. No user configuration files are written beside the app.
Instances have independent media state; the last instance closed wins shared
preferences/last-view settings. `--settings-dir "directory"` isolates settings,
including for automated tests.

## WinIPV and WinVMP

The same source also builds two single-purpose applications, published and
installed beside `wvista.exe` and sharing its DLLs and licenses:

- **WinIPV** (`winipv.exe`), *Image and Photo Viewer for Windows*: WVista in
  image mode only.
- **WinVMP** (`winvmp.exe`), *Movie and Video Player for Windows*: WVista in
  video mode only.

They have no Images / Videos switch and only one set of three folder tabs
(WinIPV defaults to Pictures, WinVMP to Videos, with the same fallback rules).
The browser lists only their media kind, the Open dialog filters only that kind,
and controls and menu items that apply only to the other kind are hidden
(WinIPV has no playback position, volume, track or subtitle controls; WinVMP has
no Fit / Actual size). A file of the other kind given on the command line or
by drag and drop is refused with a message naming the application to use
instead; at start-up its folder still opens in the application's own kind.
WinIPV never loads libmpv or the Vulkan loader, and WinVMP never loads
ImageMagick.

Each keeps the same `settings.json` format in its own folder,
`%USERPROFILE%\.winipv` and `%USERPROFILE%\.winvmp`, so the three applications
never share or overwrite state. **File > Register Open with associations**
registers only the application's own extensions, with separate ProgIDs
(`WaveDSP.WinIPV.Image`, `WaveDSP.WinVMP.Video`, `WaveDSP.WVista.Image/.Video`)
and Default Apps capabilities, so Windows lists all three independently. Each
also has its own taskbar identity (AppUserModelID) and single-instance-safe
settings lock. WinIPV and WinVMP currently use the WVista icon.

**Help > About WVista** (WinIPV, WinVMP) uses WinSap's About layout: the
flower-ring app icon, the product name, version, copyright, author and license
note, with OK centred below. **Help > Help Topics** (F1) opens a scrollable
guide to folders and tabs, picture sizing, video playback, playing order and
all shortcut keys; each application shows only the parts that apply to it.
Both follow the selected light/dark appearance and accent.

## Total Commander plugin

`bin\WVista_wlx.zip` is WVista's image view as a Lister plugin (`WVista.wlx64`)
for 64-bit Total Commander: F3 and Quick View (Ctrl+Q) show JPEG, PNG, BMP, WebP,
HEIC/HEIF, AVIF, TIFF, JPEG XL, HDR, EXR and PSD with WVista's decoders and
sizing. To install it, press Enter on the zip in Total Commander and confirm. It
carries its own copy of ImageMagick and does not need WVista to be installed.

A slim bar below the image has Previous, Next, **Auto**, **1:1**, **Fit**, zoom and
a menu button; right-clicking the image opens the same menu, which can also hide
the bar. A narrow Quick View panel shows fewer buttons, and the menu always has all
of its commands. The sizing choice and the bar are remembered.

| Key | Action |
| --- | --- |
| N / P, Page Down / Page Up, Right / Left | Next / previous image |
| Ctrl+0, Ctrl+1, Ctrl+2 | Auto, 1:1, Fit |
| Ctrl+Plus / Ctrl+Minus, Ctrl+wheel | Zoom |
| Arrows, or drag | Pan an image larger than the view |
| Double-click | Switch between Auto and 1:1 |
| Ctrl+B | Show or hide the bar |

F3 on one file steps through the images of its folder in name order. With several
files selected, Previous and Next follow Lister's own list. After stepping through a
folder, Lister's own File menu (Save as, Reload) still means the file F3 opened.
Quick View follows the file list and has no Previous or Next.

GIF is left to Lister, which plays the animation. Videos are not supported.
Animated WebP and multi-page TIFF show their first frame or page.

## Media and color

Video uses bundled LGPL libmpv, its FFmpeg decoders, and the D3D11 `gpu-next`
renderer. H.264, HEVC/H.265, VP8, VP9, AV1, WMV and MPEG-4/AVI have actual decoding
regressions. Other listed containers include MOV, MKV, WebM and MPEG transport
streams. Hardware decoding is automatic with software fallback; Options can
disable it. A usable Windows D3D11 adapter or software adapter is required.
Hardware decoding/performance on physical GPUs has not been validated on this
development machine.

Ordinary JPEG, 8-bit PNG and BMP images use Windows Imaging Component with
decoder-sized previews. Other images use ImageMagick 7 Q16 HDRI with built-in
HEIC/libheif, AVIF, JPEG, PNG, BMP, WebP, TIFF, GIF, JPEG XL, Radiance HDR and
OpenEXR decoders. Format selection checks file contents, so a PNG named `.jpg`
still opens correctly. High-bit-depth/HDR and EXIF-bearing PNGs retain the
bundled decoder path. Images are
auto-oriented; embedded SDR ICC profiles are converted to sRGB. GIF and
multi-page TIFF currently show only their first frame/page.

### Supported formats

On first run, and again after an upgrade, each application checks which extra
formats this machine's decoders open and saves the result as
`FormatCapabilities` in its `settings.json`. It takes well under a second and
does not load ImageMagick, or keep libmpv loaded. The built-in list is always
accepted. Only these candidates can be added:

- Images: `.jfif` (when WIC or the bundled JPEG coder is present) and `.psd`
  (when the bundled PSD coder is present; the merged image is shown).
- Videos: `.flv`, `.f4v`, `.ogv`, `.3gp`, `.3g2`, `.asf`, `.vob` and `.mxf`, each
  when the bundled FFmpeg has its demuxer.

Camera raw, JPEG XR, ICO, TGA and DDS are not offered: the image path cannot
show them reliably. The result controls the folder browser, the Open dialog,
drag and drop and the command line. Use **Options > Detect Supported Formats**
to check again and see the list, then F5 to refresh the folder. Open with
registration and the installer keep the built-in list.
**Output is always SDR sRGB; HDR-monitor output is a later phase.**
PQ/HLG video is tone-mapped by libmpv using BT.2390 with a 100-nit target.
PQ/HLG HEIC/AVIF images and linear-light EXR/Radiance images use the application's
SDR tone-mapping pipeline. Untagged ordinary images are treated as sRGB;
untagged linear HDR uses BT.709 primaries. The initial image mapper assumes a
1,000-nit source peak and is intended for viewing, not reference-grade color
measurement. Preview resizing and conversion trade precision for bounded work.

For Apple's two-layer HEIC, WVista renders the color-managed **primary SDR base**
and deliberately does not apply the auxiliary gain map on an SDR screen.
This has been exercised using a real 27-megapixel HEIC containing Apple's
`urn:com:apple:photo:2020:aux:hdrgainmap` auxiliary layer, plus synthetic
10-bit PQ, Display P3 and tiled 12-megapixel HEIC fixtures.

The viewer limits previews to the viewport/4,096 pixels, caches at most three
images/64 MiB of decoded output, and preloads the next image. Prefetch decodes
the next file in natural folder order, not the previous file;
backward navigation can reuse recently viewed images still in the bounded cache.
Image navigation keeps a useful prefetch alive instead of canceling it and decoding
the same file again; cached views do not wait behind a background decode.
The preceding image remains visible until its replacement is ready. Image-only
sessions do not load libmpv, and ImageMagick (the `bin\imagemagick` folder) is
loaded only when the first file that needs it is opened, so JPEG/PNG/BMP
sessions never load it. ImageMagick's pixel cache is capped at 512 MiB with
disk spill disabled. Very large files can exceed this budget and fail explicitly;
100+ megapixels and actual-size display above 24 megapixels are not supported.
Native image decoding cannot be interrupted mid-call; cancellation prevents a
completed stale decode from replacing the current file. Folder lists are
virtualized and do not load thumbnails.

Detailed MediaInfo-style inspection, animated-image playback, gain-map
reconstruction for HDR displays, and HDR display output are not implemented.

## Build

The app icon keeps three flowers with short stems and minimal leaves inside the
same lit green, light-orange, red and blue ring as WPlayer. Coral-red, blue and purple
petals have coordinated gradient lighting. Its editable source is
`src\WVista\wvista.svg`; run
`powershell.exe -STA -NoProfile -File .\tools\generate-icon.ps1` to regenerate
the 16-256 pixel icon and `artifacts\wvista-icon-256.png` preview, then copy
`src\WVista\wvista.ico` to `src\Win32\wvista.ico`.

WinIPV uses the same icon. WinVMP has its own: the same ring with an Ayu orange
(`#FF8F40`, the WinMDV M) filmstrip and play button instead of the flowers. Its source is
`src\Win32\winvmp.svg`; regenerate it with
`powershell.exe -STA -NoProfile -File .\tools\generate-icon.ps1 -Source src\Win32\winvmp.svg -Target src\Win32\winvmp.ico`.
The generator renders through WPF, which produces blank frames when the Windows
session is disconnected or has no active display; run it from an interactive desktop.

The 2.x application is the native C++20 source in `src\Win32` with native unit
tests in `tests\Native`. The WPF/.NET 1.x source remains under `src\WVista` and
`tests\WVista.Tests` for reference only; `build.ps1` no longer builds it.

Run the build scripts in PowerShell 7 (`pwsh`). The `powershell` command always
starts Windows PowerShell 5.1, even from a PowerShell 7 terminal; only the icon
generator above uses it.

Use Visual Studio 2022 or newer (or Build Tools) with the **Desktop development with
C++** workload, including its CMake component, and 7-Zip (`7z.exe` on PATH).
`build.ps1` locates MSVC and CMake through `vswhere`, uses the CMake generator for
that Visual Studio and the newest installed MSVC with an x64 compiler (reconfiguring
`out` from scratch when either changes; see `out\wvista-toolset.txt`), and builds a static-CRT
Release x64 binary into `out` with warnings treated as errors. When the Visual Studio
component **MSVC C++ ARM64/ARM64EC build tools** is installed it also builds native
ARM64 binaries into `out-arm64` against the ARM64 dependencies in `native\arm64`
(`-Publish` stages them in `bin-arm64`, same layout as `bin`; `-NoArm64` skips
this, and `-Test` runs only the x64 tests because ARM64 code cannot run here):

```powershell
Set-Location C:\projects\wavedsp\wvista
.\build.ps1
.\build.ps1 -Test -Publish
.\build-installer.ps1 -SkipBuild
.\build-installer.ps1 -SkipBuild -Architecture ARM64
```

`-Publish` creates the `bin` application directory: `wvista.exe`, `winipv.exe`,
`winvmp.exe` (one CMake build of the same sources with a product define),
`libmpv-2.dll`, `vulkan-1.dll`, the `imagemagick` folder (ImageMagick DLLs,
coder modules and configuration), `LICENSE` and `licenses`. For x64 it also
holds `WVista_wlx.zip`, the Total Commander plugin.
`-Test` runs the native unit tests through `ctest` (settings, folder rules,
natural sort, file associations, image decoding through WIC and ImageMagick,
metadata, tone mapping, and headless libmpv playback and subtitles).
`-Test` also requires an existing `ffmpeg.exe` on PATH to generate synthetic
video fixtures. The test FFmpeg is **not** bundled. External HEIC reference files
are downloaded with pinned hashes into ignored `artifacts\test-media`; they are
never included in the published app or installer.

`.\tests\test-release.ps1` checks the actual published processes: no .NET
runtime is loaded, a JPEG session loads neither ImageMagick nor libmpv, and
HEIC loads the app-local ImageMagick. It also checks the version information of
all three executables, that WinIPV and WinVMP start with their own titles and
settings, refuse the other media kind, and never load the other kind's engine.
Add `-Installer` to exercise an isolated test-identity
install, file hashes, Unicode shortcuts, locked-file preflight, Audio coexistence
and uninstall, then restore the production setup. All-users tests run only when
the test process is already elevated; UAC is not automated.

`get-dependencies.ps1` verifies pinned libmpv, Vulkan runtime and ImageMagick
archives. ImageMagick's official Q16-HDRI x64 DLL setup is unpacked with the
pinned innoextract tool (setup is never run) and trimmed to the coders WVista
uses; an import library for libmpv is generated from the DLL with MSVC `lib`.
The app-local Vulkan loader is required by the selected libmpv build even
though WVista uses D3D11, not Vulkan, for presentation. Updating a dependency
requires updating its lock and notices.

For ARM64, libmpv is zhongfly's `mpv-dev-lgpl-aarch64` build and ImageMagick its
official Q16-HDRI arm64 DLL setup. LunarG publishes no ARM64 Vulkan runtime, so
the ARM64 `vulkan-1.dll` is built from the pinned Khronos `Vulkan-Loader` and
`Vulkan-Headers` source archives (static CRT, needs Python 3 on PATH for the
loader's cross-compile step); its Apache-2.0 license is shipped as
`licenses\Vulkan-Loader-LICENSE.txt`.

Each archive is taken, in order, from the `artifacts\downloads` cache, from the
folder named by the `WAVEDSP_DEPS_MIRROR` environment variable, or from its
pinned URL, always checked against the pinned SHA-256. The upstream mpv build
service keeps only about a month of builds, so the pinned libmpv URL expires
quickly: preserve the verified `artifacts\downloads` cache (or a mirror folder).
If a pinned archive has disappeared, the newest release is downloaded instead
(checked against GitHub's published digest when there is one; for the Vulkan
runtime the newest SDK version that has a runtime zip), a warning says so, and
the choice is recorded in `artifacts\downloads\resolved-dependencies.json` so
later builds reuse it. Pin it in `native-dependencies.json` and update the
notices once it is tested. If nothing can be downloaded, the build stops with an
error listing what was tried and which file to restore. A stamp in `native\`
skips unpacking when the archives are unchanged. Set `GITHUB_TOKEN` if the
GitHub API rate limit is hit.

Installer output:
`artifacts\installer\wavedsp-vista-setup-<version>-x64.exe` from `bin`, or with
`-Architecture ARM64` `artifacts\installer\wavedsp-vista-setup-<version>-arm64.exe` from
`bin-arm64`. Each refuses to run on the other kind of Windows and checks that every
packaged binary is of its architecture; both install the same product, so one
replaces the other.
It installs under `Program Files\wavedsp\WVista`, or
`%LOCALAPPDATA%\Programs\wavedsp\WVista` for Only me, with **WaveDSP - WinIPV**
and **WaveDSP - WinVMP** desktop shortcuts (matching WaveDSP Audio's **WaveDSP - WPlayer**)
and a WaveDSP Vista Start menu folder with WVista, WinIPV and WinVMP shortcuts (each
carrying its application's taskbar identity). WVista has no desktop shortcut; upgrades
remove the older **WaveDSP - WVista** and **WaveDSP Vista - WVista** desktop shortcuts.
`Uninstall-Vista.exe`, `install-vista.ini` and the `WaveDSP.Vista`
registration are separate from WaveDSP Audio. Uninstall removes only its known
files, preserves extra files/settings/media, and does not remove WinSap/WPlayer.
Windows Installed apps lists the bundle as **WaveDSP WVista (WinIPV and WinVMP)**, separately from
**WaveDSP Audio (WPlayer and WinSap)**; existing registration identities are
retained for upgrades.
Uninstall also removes each application's Open with registration when it points
into the installation. It never removes or modifies `%USERPROFILE%\.wvista`,
`%USERPROFILE%\.winipv`, `%USERPROFILE%\.winvmp`,
`%USERPROFILE%\.wplayer` or `HKCU\Software\WangTian\WinSap`.
File associations remain opt-in from the app.
Setup needs no runtime; Only me installs never ask for administrator
permission. Upgrading a 1.x installation removes its .NET and Magick.NET files.
A .NET Desktop Runtime installed by 1.x setup is shared and is left installed.
Setup, uninstall and desktop/Start menu shortcuts use the current flower-ring
icon; the shortcuts explicitly reference the packaged `WVista\wvista.ico`
(WinVMP's shortcut uses `WVista\winvmp.ico`).

```powershell
.\build-installer.ps1
.\build-installer.ps1 -Version 2.0.1 -SkipBuild
```

The version is set in one place, the three numbers in `src\Win32\version.h`.
The About dialog, VERSIONINFO, CMake's `project(VERSION)`, the manifests and
the default setup version all take it from there; `-Version` overrides the
setup version only. Portable NSIS 3.13 is hash-verified/downloaded if no
compiler is supplied (the newest portable NSIS if 3.13 has disappeared).
`-CompilerPath` selects an existing `makensis.exe`.

## Source control

Keep this repository beside `winsap` and `wplayer` under
`C:\projects\wavedsp`. Each folder has its own Git repository; the parent is
not a combined repository. WVista builds independently of the audio apps.

Commit source, projects, tests, SVG/ICO artwork, build/installer scripts,
`get-dependencies.ps1`, `download-helper.ps1`, `native-dependencies.json`, `LICENSE` and the `licenses`
directory. The checked-in `.gitignore` excludes all `bin`/`obj` output,
`artifacts` (download caches, media fixtures, previews and installers), `native`
(restored third-party binaries), `out` (CMake build), `.vs` and `*.user` settings.
Do not force-add these generated or downloaded files.

On a fresh checkout, `build.ps1` restores the pinned native dependencies with
`get-dependencies.ps1`. Do not commit native DLLs or other downloaded binaries
to make the checkout build. Keep a separate backup of
the verified dependency download cache because upstream binary URLs may expire.
Publishing source is separate from publishing installers; the redistribution
work described below still applies before sharing compiled WVista releases.

## Distribution

This is an **unsigned local preview**, not a Store submission. MIT applies to
WVista code only, not the complete dependency bundle. Keep all bundled licenses
and notices. See `licenses\THIRD-PARTY-NOTICES.txt`,
`licenses\native-dependencies.json`, the full upstream licenses and ImageMagick
notices. The `Magick.NET-*` notices belong to the 1.x source and are not
shipped with 2.x. The replaceable native DLLs must remain separate.

Before publishing externally, complete the corresponding-source/version and
license inventory for every statically linked dependency of the prebuilt libmpv
DLL, archive those sources/build instructions with the release, and arrange
signing/Store packaging. A link to mpv alone is not a complete source inventory
for its combined native binary.
