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
Write-Output "Verified LGPL libmpv $($lock.mpv.version) is ready."
