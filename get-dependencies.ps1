param()
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$lock = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'native-dependencies.json') -Raw | ConvertFrom-Json
$native = Join-Path $PSScriptRoot 'native'
$cache = Join-Path $PSScriptRoot 'artifacts\downloads'
$archive = Join-Path $cache "libmpv-$($lock.mpv.version)-lgpl.7z"
[IO.Directory]::CreateDirectory($cache) | Out-Null
if (-not (Test-Path -LiteralPath $archive)) {
    Invoke-WebRequest $lock.mpv.url -OutFile $archive -TimeoutSec 180
}
if ((Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne $lock.mpv.sha256) {
    throw "libmpv archive hash mismatch. Remove the corrupt download and retry: $archive"
}
$sevenZip = Get-Command 7z.exe -ErrorAction SilentlyContinue
if (-not $sevenZip) { throw '7-Zip (7z.exe on PATH) is needed to unpack the pinned libmpv development archive.' }
[IO.Directory]::CreateDirectory($native) | Out-Null
& $sevenZip.Source x -y "-o$native" $archive | Out-Host
if ($LASTEXITCODE -ne 0) { throw 'libmpv extraction failed.' }
if (-not (Test-Path -LiteralPath (Join-Path $native 'libmpv-2.dll'))) {
    throw 'The libmpv archive did not contain libmpv-2.dll.'
}
$vulkan = Join-Path $cache "VulkanRT-X64-$($lock.vulkanLoader.version)-Components.zip"
if (-not (Test-Path -LiteralPath $vulkan)) {
    Invoke-WebRequest $lock.vulkanLoader.url -OutFile $vulkan -TimeoutSec 180
}
if ((Get-FileHash -LiteralPath $vulkan -Algorithm SHA256).Hash -ne $lock.vulkanLoader.sha256) {
    throw "Vulkan runtime archive hash mismatch: $vulkan"
}
Add-Type -AssemblyName System.IO.Compression.FileSystem
$zip = [IO.Compression.ZipFile]::OpenRead($vulkan)
try {
    $prefix = "VulkanRT-X64-$($lock.vulkanLoader.version)-Components"
    [IO.Compression.ZipFileExtensions]::ExtractToFile($zip.GetEntry("$prefix/x64/vulkan-1.dll"), (Join-Path $native 'vulkan-1.dll'), $true)
    [IO.Compression.ZipFileExtensions]::ExtractToFile($zip.GetEntry("$prefix/VulkanRT-License.txt"), (Join-Path $PSScriptRoot 'licenses\VulkanRT-License.txt'), $true)
}
finally { $zip.Dispose() }
$magick = Join-Path $native 'imagemagick'
$magickSetup = Join-Path $cache "ImageMagick-$($lock.imageMagick.version)-Q16-HDRI-x64-dll.exe"
if (-not (Test-Path -LiteralPath $magickSetup)) {
    Invoke-WebRequest $lock.imageMagick.url -OutFile $magickSetup -TimeoutSec 300
}
if ((Get-FileHash -LiteralPath $magickSetup -Algorithm SHA256).Hash -ne $lock.imageMagick.sha256) {
    throw "ImageMagick setup hash mismatch: $magickSetup"
}
$innoArchive = Join-Path $cache "innoextract-$($lock.innoextract.version)-windows.zip"
if (-not (Test-Path -LiteralPath $innoArchive)) {
    Invoke-WebRequest $lock.innoextract.url -OutFile $innoArchive -TimeoutSec 180
}
if ((Get-FileHash -LiteralPath $innoArchive -Algorithm SHA256).Hash -ne $lock.innoextract.sha256) {
    throw "innoextract archive hash mismatch: $innoArchive"
}
# The setup is unpacked, never run, so the build machine's PATH and registry stay untouched.
$stage = Join-Path $cache ('imagemagick-' + [guid]::NewGuid().ToString('N'))
try {
    $innoDirectory = Join-Path $stage 'innoextract'
    [IO.Compression.ZipFile]::ExtractToDirectory($innoArchive, $innoDirectory)
    $innoextract = Get-ChildItem -LiteralPath $innoDirectory -Filter innoextract.exe -Recurse | Select-Object -First 1
    & $innoextract.FullName --silent --extract --output-dir (Join-Path $stage 'setup') $magickSetup
    if ($LASTEXITCODE -ne 0) { throw 'ImageMagick setup extraction failed.' }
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
finally {
    if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Recurse -Force }
}
Write-Output "Verified LGPL libmpv $($lock.mpv.version) and ImageMagick $($lock.imageMagick.version) are ready."
