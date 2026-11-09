param(
    [switch]$Test,
    [switch]$Publish
)
$ErrorActionPreference = 'Stop'
& (Join-Path $PSScriptRoot 'get-dependencies.ps1')
if ($Test) { & (Join-Path $PSScriptRoot 'tests\get-media.ps1') }
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = if (Test-Path -LiteralPath $vswhere) {
    & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
}
if (-not $vs) { throw 'Visual Studio with the C++ desktop workload (MSVC x64) is required.' }
$cmake = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
if (-not (Test-Path -LiteralPath $cmake)) { $cmake = (Get-Command cmake -ErrorAction Stop).Source }
$build = Join-Path $PSScriptRoot 'out'
& $cmake -S $PSScriptRoot -B $build -G 'Visual Studio 17 2022' -A x64
if ($LASTEXITCODE -ne 0) { throw 'CMake configuration failed.' }
& $cmake --build $build --config Release --parallel -- /nologo /v:minimal
if ($LASTEXITCODE -ne 0) { throw 'WVista build failed.' }
if ($Test) {
    $ctest = Join-Path (Split-Path $cmake) 'ctest.exe'
    & $ctest --test-dir $build -C Release --output-on-failure
    if ($LASTEXITCODE -ne 0) { throw 'WVista native tests failed.' }
}
if ($Publish) {
    $destination = Join-Path $PSScriptRoot 'bin'
    $native = Join-Path $PSScriptRoot 'native'
    # Leftovers of a 1.x publish (wvista.dll, Magick.NET, runtimeconfig) must not survive next to the native build.
    if (Test-Path -LiteralPath $destination) { Remove-Item -LiteralPath $destination -Recurse -Force }
    [IO.Directory]::CreateDirectory($destination) | Out-Null
    # WVista, WinIPV and WinVMP share the DLLs, the ImageMagick folder and the licences.
    foreach ($name in @('wvista.exe','winipv.exe','winvmp.exe')) {
        Copy-Item -LiteralPath (Join-Path $build "Release\$name") -Destination $destination
    }
    foreach ($name in @('wvista.ico','winvmp.ico')) {
        Copy-Item -LiteralPath (Join-Path $PSScriptRoot "src\Win32\$name") -Destination $destination
    }
    foreach ($name in @('libmpv-2.dll','vulkan-1.dll')) {
        Copy-Item -LiteralPath (Join-Path $native $name) -Destination $destination
    }
    # ImageMagick keeps its own folder so its DLLs (and its VC++ runtime copies) are only found when it is loaded.
    $magick = Join-Path $destination 'imagemagick'
    [IO.Directory]::CreateDirectory($magick) | Out-Null
    Get-ChildItem -LiteralPath (Join-Path $native 'imagemagick') | Where-Object { $_.Name -notin @('include','lib') } | ForEach-Object {
        Copy-Item -LiteralPath $_.FullName -Destination $magick -Recurse -Force
    }
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'LICENSE') -Destination $destination
    $licenses = Join-Path $destination 'licenses'
    [IO.Directory]::CreateDirectory($licenses) | Out-Null
    # Magick.NET notices stay in the repository for the 1.x source but are not part of the native app.
    Get-ChildItem -LiteralPath (Join-Path $PSScriptRoot 'licenses') -File | Where-Object { $_.Name -notlike 'Magick.NET-*' } | ForEach-Object {
        Copy-Item -LiteralPath $_.FullName -Destination $licenses
    }
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'native-dependencies.json') -Destination $licenses
    foreach ($name in @('wvista.exe','winipv.exe','winvmp.exe','libmpv-2.dll','vulkan-1.dll','imagemagick\CORE_RL_MagickCore_.dll','imagemagick\CORE_RL_heif_.dll',
        'imagemagick\modules\coders\IM_MOD_RL_heic_.dll','LICENSE','licenses\THIRD-PARTY-NOTICES.txt')) {
        if (-not (Test-Path -LiteralPath (Join-Path $destination $name))) { throw "Publish is incomplete: $name" }
    }
    Write-Output "WVista, WinIPV, WinVMP: $(Join-Path $destination 'wvista.exe'), winipv.exe, winvmp.exe"
}