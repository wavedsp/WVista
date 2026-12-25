param(
    [ValidatePattern('^\d+\.\d+\.\d+$')][string]$Version,
    [string]$CompilerPath,
    [string]$ProductKey = 'WaveDSP.Vista',
    [string]$ProductName = 'WaveDSP Vista',
    [string]$ShortcutPrefix = 'WaveDSP',
    [ValidateSet('x64', 'ARM64')]
    [string]$Architecture = 'x64',
    [switch]$SkipBuild
)
$ErrorActionPreference = 'Stop'
if (-not $Version) {
    # The version is set only in src\Win32\version.h.
    $header = Get-Content -Raw -LiteralPath (Join-Path $PSScriptRoot 'src\Win32\version.h')
    $Version = (@('MAJOR', 'MINOR', 'PATCH') | ForEach-Object { [regex]::Match($header, "WVISTA_VERSION_$_\s+(\d+)").Groups[1].Value }) -join '.'
}
$ProgressPreference = 'SilentlyContinue'
# The x64 installer packages bin\, the ARM64 one bin-arm64\.
$arch = $Architecture.ToLowerInvariant()
if (-not $SkipBuild) {
    if ($Architecture -eq 'x64') { & (Join-Path $PSScriptRoot 'build.ps1') -Publish -NoArm64 }
    else { & (Join-Path $PSScriptRoot 'build.ps1') -Publish }
}
$published = Join-Path $PSScriptRoot $(if ($Architecture -eq 'x64') { 'bin' } else { 'bin-arm64' })
foreach ($name in @('wvista.exe','winipv.exe','winvmp.exe','libmpv-2.dll','vulkan-1.dll','imagemagick\CORE_RL_MagickCore_.dll','LICENSE')) {
    if (-not (Test-Path -LiteralPath (Join-Path $published $name))) { throw "WVista publish is incomplete: $name. Run build.ps1 -Publish." }
}
foreach ($name in @('wvista.dll','wvista.runtimeconfig.json','coreclr.dll','Magick.NET.Core.dll')) {
    if (Test-Path -LiteralPath (Join-Path $published $name)) { throw "bin still holds the .NET 1.x file $name. Run build.ps1 -Publish." }
}
# Every executable and DLL must match the installer's architecture (PE machine 0x8664 for x64, 0xAA64 for ARM64).
$machine = if ($Architecture -eq 'x64') { 0x8664 } else { 0xAA64 }
# Windows PowerShell 5.1 ignores -Include together with -LiteralPath, so the extension is checked here.
foreach ($binary in Get-ChildItem -LiteralPath $published -Recurse -File | Where-Object { $_.Extension -in '.exe', '.dll' }) {
    $bytes = [IO.File]::ReadAllBytes($binary.FullName)
    if ([BitConverter]::ToUInt16($bytes, [BitConverter]::ToInt32($bytes, 0x3C) + 4) -ne $machine) {
        throw "$($binary.FullName) is not an $Architecture binary. Run build.ps1 -Publish."
    }
}
if ($ProductKey -notmatch '^[A-Za-z0-9._-]+$' -or $ProductName -notmatch '^[A-Za-z0-9 ._-]+$' -or $ShortcutPrefix -notmatch '^[A-Za-z0-9 ._-]+$') { throw 'Invalid installer product identity.' }
$tools = Join-Path $PSScriptRoot 'artifacts\installer-tools'
if (-not $CompilerPath) {
    $command = Get-Command makensis.exe -ErrorAction SilentlyContinue
    if ($command) { $CompilerPath = $command.Source }
    else {
        $compiler = Join-Path $tools 'compiler'
        $CompilerPath = Get-ChildItem -LiteralPath $compiler -Filter makensis.exe -Recurse -ErrorAction SilentlyContinue | Sort-Object { $_.FullName.Length } | Select-Object -First 1 -ExpandProperty FullName
        if (-not $CompilerPath) {
            . (Join-Path $PSScriptRoot 'download-helper.ps1')
            $nsis = Get-Dependency -Name 'nsis' -Cache $tools -FileName { param($v) "nsis-$v.zip" } -Entry ([pscustomobject]@{
                version = '3.13'
                url     = 'https://github.com/tauri-apps/binary-releases/releases/download/nsis-3.13/nsis-3.13.zip'
                sha256  = 'BA63DFFC4410EE89193E1CB5A41989991BD77C61068DA17E3156D136B7B0B3D8'
            }) -Latest { Get-GitHubReleaseAsset 'tauri-apps/binary-releases' '^nsis-[\d.]+\.zip$' '^nsis-' { param($tag) $tag -replace '^nsis-', '' } }
            Add-Type -AssemblyName System.IO.Compression.FileSystem
            [IO.Compression.ZipFile]::ExtractToDirectory($nsis.Path, $compiler)
            $CompilerPath = Get-ChildItem -LiteralPath $compiler -Filter makensis.exe -Recurse | Sort-Object { $_.FullName.Length } | Select-Object -First 1 -ExpandProperty FullName
        }
    }
}
if (-not (Test-Path -LiteralPath $CompilerPath)) { throw "NSIS compiler not found: $CompilerPath" }

$output = Join-Path $PSScriptRoot 'artifacts\installer'
[IO.Directory]::CreateDirectory($output) | Out-Null
$stage = Join-Path $output ('staging-' + [guid]::NewGuid().ToString('N'))
[IO.Directory]::CreateDirectory($stage) | Out-Null
function NsisString([string]$Value) { return $Value.Replace('$', '$$') }
try {
    Copy-Item -LiteralPath $published -Destination (Join-Path $stage 'WVista') -Recurse
    # Total Commander installs its plugin from the zip itself.
    Remove-Item -LiteralPath (Join-Path $stage 'WVista\WVista_wlx.zip') -ErrorAction SilentlyContinue
    $files = @(Get-ChildItem (Join-Path $stage 'WVista') -File -Recurse | Sort-Object FullName)
    $install = [Collections.Generic.List[string]]::new()
    $remove = [Collections.Generic.List[string]]::new()
    $check = [Collections.Generic.List[string]]::new()
    $check.Add('ClearErrors')
    $manifest = foreach ($file in $files) {
        $relative = NsisString $file.FullName.Substring($stage.Length + 1)
        $directory = Split-Path $relative -Parent
        $install.Add('SetOutPath "$INSTDIR\' + $directory + '"')
        $install.Add('File "' + (NsisString $file.FullName) + '"')
        $check.Add('${If} ${FileExists} "$INSTDIR\' + $relative + '"')
        $check.Add('  FileOpen $8 "$INSTDIR\' + $relative + '" a')
        $check.Add('  ${If} ${Errors}')
        $check.Add('    MessageBox MB_OK|MB_ICONSTOP "Close all WVista, WinIPV and WinVMP windows and check file permissions before continuing." /SD IDOK')
        $check.Add('    SetErrorLevel 1618')
        $check.Add('    Abort')
        $check.Add('  ${EndIf}')
        $check.Add('  FileClose $8')
        $check.Add('${EndIf}')
        $remove.Add('${If} ${FileExists} "$INSTDIR\' + $relative + '"')
        $remove.Add('  ClearErrors')
        $remove.Add('  Delete "$INSTDIR\' + $relative + '"')
        $remove.Add('  ${If} ${Errors}')
        $remove.Add('    MessageBox MB_OK|MB_ICONSTOP "Could not remove application files. Close WVista, WinIPV and WinVMP and retry uninstall." /SD IDOK')
        $remove.Add('    SetErrorLevel 1603')
        $remove.Add('    Abort')
        $remove.Add('  ${EndIf}')
        $remove.Add('${EndIf}')
        [pscustomobject]@{ Path=$file.FullName.Substring($stage.Length + 1); Size=$file.Length; SHA256=(Get-FileHash $file.FullName).Hash }
    }
    $directories = $files | ForEach-Object {
        $directory = Split-Path $_.FullName.Substring($stage.Length + 1) -Parent
        while ($directory) { $directory; $directory = Split-Path $directory -Parent }
    } | Sort-Object -Unique | Sort-Object Length -Descending
    foreach ($directory in $directories) {
        $remove.Add('RMDir "$INSTDIR\' + (NsisString $directory) + '"')
        $remove.Add('${If} ${Errors}')
        $remove.Add('  DetailPrint "Folder retained (additional files or restricted access): $INSTDIR\' + (NsisString $directory) + '"')
        $remove.Add('${EndIf}')
        $remove.Add('ClearErrors')
    }
    $source = Get-Content (Join-Path $PSScriptRoot 'src\Win32\models.cpp') -Raw
    function ReadTypes([string]$List) {
        $match = [regex]::Match($source, 'MediaFiles::' + $List + '\s*=\s*\{([^}]*)\}')
        $found = @([regex]::Matches($match.Groups[1].Value, 'L"(\.[a-z0-9]+)"') | ForEach-Object { $_.Groups[1].Value })
        if ($found.Count -lt 8) { throw "Could not read $List from src\Win32\models.cpp." }
        return $found
    }
    $imageTypes = ReadTypes 'ImageExtensions'
    $videoTypes = ReadTypes 'VideoExtensions'
    # Mirrors Associations::Register for each product (src\Win32\associations.cpp, product.cpp).
    $products = @(
        @{ Name='WVista'; Exe='wvista.exe'; Prefix='WaveDSP.WVista'; Images=$true; Videos=$true },
        @{ Name='WinIPV'; Exe='winipv.exe'; Prefix='WaveDSP.WinIPV'; Images=$true; Videos=$false },
        @{ Name='WinVMP'; Exe='winvmp.exe'; Prefix='WaveDSP.WinVMP'; Images=$false; Videos=$true })
    $unregister = [Collections.Generic.List[string]]::new()
    foreach ($product in $products) {
        if (-not (Test-Path -LiteralPath (Join-Path $published $product.Exe))) { throw "WVista publish is incomplete: $($product.Exe). Run build.ps1 -Publish." }
        $unregister.Add('ReadRegStr $0 HKCU "Software\Classes\Applications\' + $product.Exe + '\shell\open\command" ""')
        $unregister.Add('${If} $0 == ''"$INSTDIR\WVista\' + $product.Exe + '" "%1"''')
        $kinds = @()
        if ($product.Images) { $kinds += ,@('Image', $imageTypes) }
        if ($product.Videos) { $kinds += ,@('Video', $videoTypes) }
        foreach ($kind in $kinds) {
            $progId = $product.Prefix + '.' + $kind[0]
            foreach ($type in $kind[1]) {
                $unregister.Add('  DeleteRegKey HKCU "Software\Classes\' + $type + '\OpenWithList\' + $product.Exe + '"')
                $unregister.Add('  DeleteRegValue HKCU "Software\Classes\' + $type + '\OpenWithProgids" "' + $progId + '"')
            }
            $unregister.Add('  DeleteRegKey HKCU "Software\Classes\' + $progId + '"')
        }
        $unregister.Add('  DeleteRegValue HKCU "Software\RegisteredApplications" "' + $product.Name + '"')
        $unregister.Add('  DeleteRegKey HKCU "Software\WaveDSP\' + $product.Name + '"')
        $unregister.Add('  DeleteRegKey HKCU "Software\Classes\Applications\' + $product.Exe + '"')
        $unregister.Add('${EndIf}')
    }
    $unregister.Add('DeleteRegKey /ifempty HKCU "Software\WaveDSP"')
    $unregister.Add('ClearErrors')
    $encoding = [Text.UTF8Encoding]::new($true)
    [IO.File]::WriteAllLines((Join-Path $stage 'install-files.nsh'), $install, $encoding)
    [IO.File]::WriteAllLines((Join-Path $stage 'uninstall-files.nsh'), $remove, $encoding)
    [IO.File]::WriteAllLines((Join-Path $stage 'check-files.nsh'), $check, $encoding)
    [IO.File]::WriteAllLines((Join-Path $stage 'unregister-files.nsh'), $unregister, $encoding)
    $setup = Join-Path $output "wavedsp-vista-setup-$Version-$arch.exe"
    & $CompilerPath /V2 "/DVERSION=$Version" "/DARCH=$Architecture" "/DPAYLOAD=$stage" "/DOUTPUT_FILE=$setup" `
        "/DPRODUCT_KEY=$ProductKey" "/DPRODUCT_NAME=$ProductName" "/DSHORTCUT_PREFIX=$ShortcutPrefix" (Join-Path $PSScriptRoot 'installer\WaveDSPVista.nsi') | Out-Host
    if ($LASTEXITCODE -ne 0) { throw 'WaveDSP Vista installer compilation failed.' }
    $manifest | ConvertTo-Json -Depth 4 | Set-Content (Join-Path $output $(if ($Architecture -eq 'x64') { "wavedsp-vista-$Version-manifest.json" } else { "wavedsp-vista-$Version-$arch-manifest.json" })) -Encoding utf8
    Write-Output $setup
}
finally { Remove-Item -LiteralPath $stage -Recurse -Force }
