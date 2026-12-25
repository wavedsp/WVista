param(
    [switch]$Test,
    [switch]$Publish,
    [switch]$NoArm64
)
# Builds WVista, WinIPV and WinVMP with CMake and MSVC: x64 into out\ and, when the MSVC
# ARM64 build tools are installed, ARM64 (Windows on ARM PCs) into out-arm64\. -Test
# runs the native tests (x64 only; ARM64 tests cannot run on an x64 PC); -Publish
# stages the x64 apps in bin\ and the ARM64 apps in bin-arm64\. The Total Commander
# Lister plugin (WVista_wlx.zip) is x64 only and is staged in bin\.
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'vs-helper.ps1')

# Configures and builds one architecture into $Folder against the dependencies in $Native.
function Build-WVista([string]$Architecture, [string]$Folder, [string]$Native, [string[]]$Options) {
    $msvc = Find-Msvc $Architecture
    $toolset = "$generator, MSVC $msvc"
    $stamp = Join-Path $Folder 'wvista-toolset.txt'
    Reset-BuildFolder $Folder $stamp $toolset
    Invoke-WithMsvc $msvc {
        Write-Host "Configuring WVista $Architecture ($toolset)..."
        & $cmake -S $PSScriptRoot -B $Folder -G $generator -A $Architecture "-DCMAKE_GENERATOR_INSTANCE=$vs" "-DWVISTA_NATIVE:PATH=$Native" @Options
        if ($LASTEXITCODE -ne 0) { throw "WVista $Architecture CMake configuration failed." }
        Set-Content -LiteralPath $stamp $toolset
        & $cmake --build $Folder --config Release --parallel -- /nologo /v:minimal
        if ($LASTEXITCODE -ne 0) { throw "WVista $Architecture build failed." }
    }
}

# Stages the apps built in $Folder, with the dependencies in $Native, in $Destination.
function Publish-WVista([string]$Folder, [string]$Native, [string]$Destination) {
    # Leftovers of a 1.x publish (wvista.dll, Magick.NET, runtimeconfig) must not survive next to the native build.
    if (Test-Path -LiteralPath $Destination) { Remove-Item -LiteralPath $Destination -Recurse -Force }
    [IO.Directory]::CreateDirectory($Destination) | Out-Null
    # WVista, WinIPV and WinVMP share the DLLs, the ImageMagick folder and the licences.
    foreach ($name in @('wvista.exe','winipv.exe','winvmp.exe')) {
        Copy-Item -LiteralPath (Join-Path $Folder "Release\$name") -Destination $Destination
    }
    foreach ($name in @('wvista.ico','winvmp.ico')) {
        Copy-Item -LiteralPath (Join-Path $PSScriptRoot "src\Win32\$name") -Destination $Destination
    }
    foreach ($name in @('libmpv-2.dll','vulkan-1.dll')) {
        Copy-Item -LiteralPath (Join-Path $Native $name) -Destination $Destination
    }
    # ImageMagick keeps its own folder so its DLLs (and its VC++ runtime copies) are only found when it is loaded.
    $magick = Join-Path $Destination 'imagemagick'
    [IO.Directory]::CreateDirectory($magick) | Out-Null
    Get-ChildItem -LiteralPath (Join-Path $Native 'imagemagick') | Where-Object { $_.Name -notin @('include','lib') } | ForEach-Object {
        Copy-Item -LiteralPath $_.FullName -Destination $magick -Recurse -Force
    }
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'LICENSE') -Destination $Destination
    $licenses = Join-Path $Destination 'licenses'
    [IO.Directory]::CreateDirectory($licenses) | Out-Null
    # Magick.NET notices stay in the repository for the 1.x source but are not part of the native app.
    Get-ChildItem -LiteralPath (Join-Path $PSScriptRoot 'licenses') -File | Where-Object { $_.Name -notlike 'Magick.NET-*' } | ForEach-Object {
        Copy-Item -LiteralPath $_.FullName -Destination $licenses
    }
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'native-dependencies.json') -Destination $licenses
    foreach ($name in @('wvista.exe','winipv.exe','winvmp.exe','libmpv-2.dll','vulkan-1.dll','imagemagick\CORE_RL_MagickCore_.dll','imagemagick\CORE_RL_heif_.dll',
        'imagemagick\modules\coders\IM_MOD_RL_heic_.dll','LICENSE','licenses\THIRD-PARTY-NOTICES.txt')) {
        if (-not (Test-Path -LiteralPath (Join-Path $Destination $name))) { throw "Publish is incomplete: $name" }
    }
}

if (-not (Find-Msvc x64)) { throw 'No MSVC x64 compiler found; repair the Visual Studio C++ workload.' }
& (Join-Path $PSScriptRoot 'get-dependencies.ps1') -Architecture x64
if ($Test) { & (Join-Path $PSScriptRoot 'tests\get-media.ps1') }
$build = Join-Path $PSScriptRoot 'out'
$native = Join-Path $PSScriptRoot 'native'
Build-WVista x64 $build $native @()
if ($Test) {
    $ctest = Join-Path (Split-Path $cmake) 'ctest.exe'
    if (-not (Test-Path -LiteralPath $ctest)) { $ctest = (Get-Command ctest -ErrorAction Stop).Source }
    & $ctest --test-dir $build -C Release --output-on-failure
    if ($LASTEXITCODE -ne 0) { throw 'WVista native tests failed.' }
}

$arm64Build = Join-Path $PSScriptRoot 'out-arm64'
$arm64Native = Join-Path $native 'arm64'
$arm64 = $false
if (-not $NoArm64) {
    if (Find-Msvc ARM64) {
        & (Join-Path $PSScriptRoot 'get-dependencies.ps1') -Architecture ARM64
        Build-WVista ARM64 $arm64Build $arm64Native @('-DBUILD_TESTING=OFF')
        $arm64 = $true
    } else {
        Write-Warning 'Skipping the ARM64 build: add "MSVC C++ ARM64/ARM64EC build tools (Latest)" (Microsoft.VisualStudio.Component.VC.Tools.ARM64) in the Visual Studio Installer, or pass -NoArm64.'
    }
}

if ($Publish) {
    $destination = Join-Path $PSScriptRoot 'bin'
    Publish-WVista $build $native $destination
    # The zip is complete by itself: Total Commander installs the plugin from it.
    Copy-Item -LiteralPath (Join-Path $build 'Release\WVista_wlx.zip') -Destination $destination
    Write-Output "WVista, WinIPV, WinVMP: $(Join-Path $destination 'wvista.exe'), winipv.exe, winvmp.exe"
    Write-Output "Total Commander Lister plugin: $(Join-Path $destination 'WVista_wlx.zip')"
    if ($arm64) {
        $arm64Destination = Join-Path $PSScriptRoot 'bin-arm64'
        Publish-WVista $arm64Build $arm64Native $arm64Destination
        Write-Output "ARM64 WVista, WinIPV, WinVMP: $(Join-Path $arm64Destination 'wvista.exe'), winipv.exe, winvmp.exe"
    }
}