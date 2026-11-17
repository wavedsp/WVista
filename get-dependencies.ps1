param()
# Provides libmpv, the Vulkan loader and ImageMagick in the git-ignored native folder.
# Each archive comes from the download cache, the WAVEDSP_DEPS_MIRROR folder or its
# pinned URL (all checked against the SHA-256 in native-dependencies.json). If a pinned
# archive has disappeared upstream, the newest version is used with a warning, and if
# nothing works the script stops with an error saying what to do (download-helper.ps1).
# A stamp file skips the unpacking when native already holds the same archives.
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$lock = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'native-dependencies.json') -Raw | ConvertFrom-Json
$native = Join-Path $PSScriptRoot 'native'
$cache = Join-Path $PSScriptRoot 'artifacts\downloads'
. (Join-Path $PSScriptRoot 'download-helper.ps1')

$mpv = Get-Dependency -Name 'mpv' -Entry $lock.mpv -Cache $cache -FileName { param($v) "libmpv-$v-lgpl.7z" } -Latest {
    Get-GitHubReleaseAsset 'zhongfly/mpv-winbuild' '^mpv-dev-lgpl-x86_64-\d{8}-git-[0-9a-f]+\.7z$'
}
$vulkan = Get-Dependency -Name 'vulkanLoader' -Entry $lock.vulkanLoader -Cache $cache -FileName { param($v) "VulkanRT-X64-$v-Components.zip" } -Latest {
    # The newest SDK version sometimes ships without a runtime zip, so a few are offered.
    $versions = Invoke-RestMethod 'https://vulkan.lunarg.com/sdk/versions/windows.json' -UseBasicParsing -TimeoutSec 60
    $versions | Select-Object -First 4 | ForEach-Object {
        [pscustomobject]@{ Version = $_; Url = "https://sdk.lunarg.com/sdk/download/$_/windows/VulkanRT-X64-$_-Components.zip" }
    }
}
$magickSetup = Get-Dependency -Name 'imageMagick' -Entry $lock.imageMagick -Cache $cache -TimeoutSec 300 -FileName { param($v) "ImageMagick-$v-Q16-HDRI-x64-dll.exe" } -Latest {
    Get-GitHubReleaseAsset 'ImageMagick/ImageMagick' '^ImageMagick-[\d.]+-\d+-Q16-HDRI-x64-dll\.exe$'
}
$inno = Get-Dependency -Name 'innoextract' -Entry $lock.innoextract -Cache $cache -FileName { param($v) "innoextract-$v-windows.zip" } -Latest {
    Get-GitHubReleaseAsset 'dscharrer/innoextract' '^innoextract-[\d.]+-windows\.zip$'
}

$stampText = (@($mpv, $vulkan, $magickSetup, $inno) | ForEach-Object { "$($_.Name) $($_.Version) $($_.Sha256)" }) -join '; '
$stamp = Join-Path $native 'dependency.stamp'
$required = @('libmpv-2.dll', 'include\mpv\client.h', 'vulkan-1.dll', 'imagemagick\include\MagickCore\MagickCore.h', 'imagemagick\lib\CORE_RL_MagickCore_.lib')
if ((Test-Path -LiteralPath $stamp) -and (Get-Content -LiteralPath $stamp -Raw).Trim() -eq $stampText -and
    -not ($required | Where-Object { -not (Test-Path -LiteralPath (Join-Path $native $_)) })) {
    Write-Output "libmpv $($mpv.Version) and ImageMagick $($magickSetup.Version) are ready."
    return
}
Remove-Item -LiteralPath $stamp -Force -ErrorAction SilentlyContinue

$sevenZip = Get-Command 7z.exe -ErrorAction SilentlyContinue
if (-not $sevenZip) {
    foreach ($candidate in @("$env:ProgramFiles\7-Zip\7z.exe", "${env:ProgramFiles(x86)}\7-Zip\7z.exe")) {
        if (Test-Path -LiteralPath $candidate) { $sevenZip = Get-Command $candidate; break }
    }
}
if (-not $sevenZip) { throw '7-Zip (7z.exe) is needed to unpack the libmpv development archive. Install it from https://www.7-zip.org/ and retry.' }
[IO.Directory]::CreateDirectory($native) | Out-Null
& $sevenZip.Source x -y "-o$native" $mpv.Path | Out-Host
if ($LASTEXITCODE -ne 0) { throw "libmpv extraction failed: $($mpv.Path)" }
if (-not (Test-Path -LiteralPath (Join-Path $native 'libmpv-2.dll'))) {
    throw "The libmpv $($mpv.Version) archive did not contain libmpv-2.dll."
}

Add-Type -AssemblyName System.IO.Compression.FileSystem
$zip = [IO.Compression.ZipFile]::OpenRead($vulkan.Path)
try {
    $dll = $zip.Entries | Where-Object FullName -like '*/x64/vulkan-1.dll' | Select-Object -First 1
    $license = $zip.Entries | Where-Object FullName -like '*/VulkanRT-License.txt' | Select-Object -First 1
    if (-not $dll -or -not $license) { throw "The Vulkan runtime $($vulkan.Version) archive does not have x64/vulkan-1.dll and VulkanRT-License.txt." }
    [IO.Compression.ZipFileExtensions]::ExtractToFile($dll, (Join-Path $native 'vulkan-1.dll'), $true)
    [IO.Compression.ZipFileExtensions]::ExtractToFile($license, (Join-Path $PSScriptRoot 'licenses\VulkanRT-License.txt'), $true)
}
finally { $zip.Dispose() }

$magick = Join-Path $native 'imagemagick'
# The setup is unpacked, never run, so the build machine's PATH and registry stay untouched.
$stage = Join-Path $cache ('imagemagick-' + [guid]::NewGuid().ToString('N'))
try {
    $innoDirectory = Join-Path $stage 'innoextract'
    [IO.Compression.ZipFile]::ExtractToDirectory($inno.Path, $innoDirectory)
    $innoextract = Get-ChildItem -LiteralPath $innoDirectory -Filter innoextract.exe -Recurse | Select-Object -First 1
    if (-not $innoextract) { throw "The innoextract $($inno.Version) archive did not contain innoextract.exe." }
    & $innoextract.FullName --silent --extract --output-dir (Join-Path $stage 'setup') $magickSetup.Path
    if ($LASTEXITCODE -ne 0) { throw "ImageMagick $($magickSetup.Version) setup extraction failed." }
    $app = Join-Path $stage 'setup\app'
    if (Test-Path -LiteralPath $magick) { Remove-Item -LiteralPath $magick -Recurse -Force }
    foreach ($directory in @('modules\coders', 'include', 'lib')) {
        [IO.Directory]::CreateDirectory((Join-Path $magick $directory)) | Out-Null
    }
    # Only the coders WVista hands to ImageMagick, and the libraries they load. tiff needs psd for layered TIFFs.
    $libraries = @('MagickCore', 'MagickWand', 'brotli', 'bzip2', 'exr', 'freetype', 'fribidi', 'glib', 'harfbuzz',
        'heif', 'jpeg-turbo', 'jpeg-xl', 'lcms', 'lqr', 'lzma', 'png', 'raqm', 'tiff', 'webp', 'xml', 'zlib', 'zstd')
    foreach ($name in $libraries) { Copy-Item -LiteralPath (Join-Path $app "CORE_RL_$($name)_.dll") -Destination $magick }
    foreach ($name in @('bmp', 'exr', 'gif', 'hdr', 'heic', 'jpeg', 'jxl', 'png', 'psd', 'tiff', 'webp')) {
        Copy-Item -LiteralPath (Join-Path $app "modules\coders\IM_MOD_RL_$($name)_.dll") -Destination (Join-Path $magick 'modules\coders')
    }
    # ImageMagick is built with the dynamic Visual C++ runtime; WVista itself links it statically.
    foreach ($name in @('vcruntime140.dll', 'vcruntime140_1.dll', 'msvcp140.dll', 'msvcp140_atomic_wait.dll', 'vcomp140.dll')) {
        Copy-Item -LiteralPath (Join-Path $app $name) -Destination $magick
    }
    # No delegates.xml: WVista never lets ImageMagick start external programs.
    foreach ($name in @('colors.xml', 'configure.xml', 'english.xml', 'locale.xml', 'log.xml', 'policy.xml', 'thresholds.xml', 'type.xml', 'sRGB.icc')) {
        Copy-Item -LiteralPath (Join-Path $app $name) -Destination $magick
    }
    Copy-Item -Path (Join-Path $app 'include\MagickCore'), (Join-Path $app 'include\MagickWand') -Destination (Join-Path $magick 'include') -Recurse
    Copy-Item -Path (Join-Path $app 'lib\CORE_RL_MagickCore_.lib'), (Join-Path $app 'lib\CORE_RL_MagickWand_.lib') -Destination (Join-Path $magick 'lib')
    Copy-Item -LiteralPath (Join-Path $app 'License.txt') -Destination (Join-Path $PSScriptRoot 'licenses\ImageMagick-LICENSE.txt') -Force
    Copy-Item -LiteralPath (Join-Path $app 'NOTICE.txt') -Destination (Join-Path $PSScriptRoot 'licenses\ImageMagick-NOTICE.txt') -Force
}
catch {
    throw "Preparing ImageMagick $($magickSetup.Version) failed: $($_.Exception.Message)"
}
finally {
    if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Recurse -Force }
}
[IO.File]::WriteAllText($stamp, $stampText)
$note = if ($mpv.Pinned -and $vulkan.Pinned -and $magickSetup.Pinned -and $inno.Pinned) { 'Verified' } else { 'Prepared (not all pinned, see the warnings above)' }
Write-Output "$note LGPL libmpv $($mpv.Version), Vulkan runtime $($vulkan.Version) and ImageMagick $($magickSetup.Version) are ready."
