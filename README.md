# WVista

WaveDSP's folder-focused Windows image and video viewer. Version 1.0.0.
The application's own source is MIT-licensed. Native media components have
separate licenses.

## Run

Run `bin\wvista.exe` on x64 Windows 10/11. Keep the entire `bin` directory
together; it is an application directory, not a single-file EXE.
WVista is framework-dependent and uses the shared, machine-wide x64 .NET 10
Desktop Runtime; the installer adds it only when no .NET 10 Desktop Runtime is
installed. No VLC, FFmpeg executable, codec pack
or Visual C++ runtime is required. Internet access is not used during viewing.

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
the file information. F11 toggles fullscreen. Click the image/video in fullscreen
to show/hide the control overlay. Drag/drop one file or folder to open it.
Click or drag the position bar to seek; release returns focus to Play without
a rectangular slider focus outline. Right-click a video to pause/resume.

Volume shows its percentage beside a wider slider. Dragging snaps to whole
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

**1:1 and Fit are image-only controls** and are disabled for video:
1:1 maps one image pixel to one physical screen pixel (accounting for display
scaling), with scrolling for images larger than the view. Fit scales the
entire image to the available view while retaining its aspect ratio. Clicking
1:1 again returns to Fit. Video always fits the video panel while retaining
its aspect ratio; the fullscreen button enlarges the viewing area, not the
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
| Ctrl+Left / Ctrl+Right | Previous/next file |
| Space | Play/pause video; start/stop a three-second image slideshow |
| Period / comma | Next / previous video frame |
| F11 / Escape | Fullscreen / return to main window |
| I | Fold/unfold file information |
| 0 / 1 | Fit / actual image pixels |
| F5 | Refresh the folder |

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
fields as XVista's `settings.json`; older settings make the last folder the first tab). No user configuration files are written beside the app.
Instances have independent media state; the last instance closed wins shared
preferences/last-view settings. `--settings-dir "directory"` isolates settings,
including for automated tests.

**Help > About WVista** uses the same themed dialog layout as WPlayer, with a
large flower-ring app icon, application version and media/license information.
Its background, text and OK button follow the selected light/dark appearance.

## Media and color

Video uses bundled LGPL libmpv, its FFmpeg decoders, and the D3D11 `gpu-next`
renderer. H.264, HEVC/H.265, VP8, VP9, AV1, WMV and MPEG-4/AVI have actual decoding
regressions. Other listed containers include MOV, MKV, WebM and MPEG transport
streams. Hardware decoding is automatic with software fallback; Options can
disable it. A usable Windows D3D11 adapter or software adapter is required.
Hardware decoding/performance on physical GPUs has not been validated on this
development machine.

Ordinary JPEG, 8-bit PNG and BMP images use Windows Imaging Component with
decoder-sized previews. Other images use Magick.NET Q16 HDRI with built-in
HEIC/libheif, AVIF, JPEG, PNG, BMP, WebP, TIFF, GIF, JPEG XL, Radiance HDR and
OpenEXR decoders. Format selection checks file contents, so a PNG named `.jpg`
still opens correctly. High-bit-depth/HDR and EXIF-bearing PNGs retain the
bundled decoder path. Images are
auto-oriented; embedded SDR ICC profiles are converted to sRGB. GIF and
multi-page TIFF currently show only their first frame/page.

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
sessions do not load libmpv. ImageMagick's pixel cache is capped at 512 MiB with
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
the 16-256 pixel icon and `artifacts\wvista-icon-256.png` preview.

Use the .NET 10 SDK and 7-Zip (`7z.exe` on PATH):

```powershell
Set-Location C:\projects\wavedsp\wvista
.\build.ps1
.\build.ps1 -Test -Publish
.\build-installer.ps1 -SkipBuild
```

`-Publish` creates the framework-dependent `bin\wvista.exe` directory.
Publishing precompiles WVista and its packages with ReadyToRun
(`PublishReadyToRun`). WPF does not support Native AOT, and the shared .NET
and WPF framework assemblies are already ReadyToRun images. A self-contained
build made the first launch after a reboot about twice as slow, because
antivirus had to scan its private ~80 MB runtime copy; the shared runtime is
scanned and cached once for all .NET apps. Runtime security updates come from
Windows Update or the .NET installer, not from republishing WVista.
`-Test` also requires an existing `ffmpeg.exe` on PATH to generate synthetic
video fixtures. The test FFmpeg is **not** bundled. External HEIC reference files
are downloaded with pinned hashes into ignored `artifacts\test-media`; they are
never included in the published app or installer.

`dotnet run --project tests\WVista.Tests -c Release -- --image-benchmark`
measures 24-megapixel JPEG/PNG/BMP fit decoding and cache hits.
`--image-file "path"` instead checks one existing image and its metadata.
The regular suite includes physical mouse input. On a locked/noninteractive
desktop, `--no-input` runs the other checks and explicitly reports the omitted
mouse cases; it does not claim those cases passed.

`.\tests\test-release.ps1` checks the actual published processes, shared .NET 10
runtime loading and app-local decoder loading. Without a machine-wide .NET 10,
it uses `%USERPROFILE%\.dotnet` and installs with `/NORUNTIME`.
Add `-Installer` to exercise an isolated test-identity
install, file hashes, Unicode shortcuts, locked-file preflight, Audio coexistence
and uninstall, then restore the production setup. All-users tests run only when
the test process is already elevated; UAC is not automated.

`get-dependencies.ps1` verifies pinned libmpv and Vulkan runtime archives.
The app-local Vulkan loader is required by the selected libmpv build even
though WVista uses D3D11, not Vulkan, for presentation. Preserve the verified
`artifacts\downloads` cache: the upstream mpv build service can expire older
binary releases. Updating a dependency requires updating its lock and notices.

Installer output:
`artifacts\installer\wavedsp-vista-setup-1.0.0-x64.exe`.
It installs under `Program Files\wavedsp\WVista`, or
`%LOCALAPPDATA%\Programs\wavedsp\WVista` for Only me, with a **WaveDSP - WVista**
desktop shortcut (matching WaveDSP Audio's **WaveDSP - WPlayer**) and a WaveDSP
Vista Start menu folder. Upgrades remove the older **WaveDSP Vista - WVista**
desktop shortcut. `Uninstall-Vista.exe`, `install-vista.ini` and the `WaveDSP.Vista`
registration are separate from WaveDSP Audio. Uninstall removes only its known
files, preserves extra files/settings/media, and does not remove WinSap/WPlayer.
Windows Installed apps lists the bundle as **WaveDsp WVista**, separately from
**WaveDsp Audio (WPlayer and WinSap)**; existing registration identities are
retained for upgrades.
Uninstall never removes or modifies `%USERPROFILE%\.wvista`,
`%USERPROFILE%\.wplayer` or `HKCU\Software\WangTian\WinSap`.
File associations remain opt-in from the app.
Setup uses an existing machine-wide .NET 10 Desktop Runtime (any 10.0.x).
Otherwise it runs the embedded Microsoft runtime installer for all users, which
needs administrator permission (a UAC prompt even for Only me); failure returns
1603. `build-installer.ps1` downloads the latest .NET 10 Desktop Runtime from
Microsoft's release metadata, checks its SHA-512 hash and Microsoft signature,
and caches it in `artifacts\installer-tools\dotnet`. `/NORUNTIME` skips this
step. Uninstall leaves the shared runtime installed.
Setup, uninstall and desktop/Start menu shortcuts use the current flower-ring
icon; the shortcuts explicitly reference the packaged `WVista\wvista.ico`.

```powershell
.\build-installer.ps1
.\build-installer.ps1 -Version 1.0.1 -SkipBuild
```

`-Version` changes the setup version; application version is in
`src\WVista\WVista.csproj`. Portable NSIS is hash-verified/downloaded if no
compiler is supplied. `-CompilerPath` selects an existing `makensis.exe`.

## Source control

Keep this repository beside `winsap` and `wplayer` under
`C:\projects\wavedsp`. Each folder has its own Git repository; the parent is
not a combined repository. WVista builds independently of the audio apps.

Commit source, projects, tests, SVG/ICO artwork, build/installer scripts,
`get-dependencies.ps1`, `native-dependencies.json`, `LICENSE` and the `licenses`
directory. The checked-in `.gitignore` excludes all `bin`/`obj` output,
`artifacts` (download caches, media fixtures, previews and installers), `native`
(restored third-party binaries), `.vs` and `*.user` settings.
Do not force-add these generated or downloaded files.

On a fresh checkout, `build.ps1` restores the pinned native dependencies with
`get-dependencies.ps1` and restores NuGet packages. Do not commit native DLLs or
NuGet/runtime binaries to make the checkout build. Keep a separate backup of
the verified dependency download cache because upstream binary URLs may expire.
Publishing source is separate from publishing installers; the redistribution
work described below still applies before sharing compiled WVista releases.

## Distribution

This is an **unsigned local preview**, not a Store submission. MIT applies to
WVista code only, not the complete dependency bundle. Keep all bundled licenses
and notices. See `licenses\THIRD-PARTY-NOTICES.txt`,
`licenses\native-dependencies.json`, the full upstream licenses and Magick.NET
notices. The replaceable native DLLs must remain separate.

Before publishing externally, complete the corresponding-source/version and
license inventory for every statically linked dependency of the prebuilt libmpv
DLL, archive those sources/build instructions with the release, and arrange
signing/Store packaging. A link to mpv alone is not a complete source inventory
for its combined native binary.
