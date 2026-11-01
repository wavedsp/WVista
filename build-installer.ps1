param(
    [ValidatePattern('^\d+\.\d+\.\d+$')][string]$Version = '1.0.0',
    [string]$CompilerPath,
    [string]$ProductKey = 'WaveDSP.Vista',
    [string]$ProductName = 'WaveDSP Vista',
    [string]$ShortcutPrefix = 'WaveDSP',
    [switch]$SkipBuild
)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
if (-not $SkipBuild) { & (Join-Path $PSScriptRoot 'build.ps1') -Publish }
$published = Join-Path $PSScriptRoot 'bin'
$config = Get-Content (Join-Path $published 'wvista.runtimeconfig.json') -Raw | ConvertFrom-Json
if ($config.runtimeOptions.includedFrameworks -or
    @($config.runtimeOptions.frameworks | Where-Object { $_.name -eq 'Microsoft.WindowsDesktop.App' -and $_.version -match '^10\.0\.' }).Count -ne 1) {
    throw 'The installer requires a WVista publish that uses the shared .NET 10 Desktop Runtime. Run build.ps1 -Publish.'
}
foreach ($name in @('coreclr.dll','hostfxr.dll','hostpolicy.dll')) {
    if (Test-Path -LiteralPath (Join-Path $published $name)) { throw "WVista publish bundles a runtime file: $name. Run build.ps1 -Publish." }
}
if ($ProductKey -notmatch '^[A-Za-z0-9._-]+$' -or $ProductName -notmatch '^[A-Za-z0-9 ._-]+$' -or $ShortcutPrefix -notmatch '^[A-Za-z0-9 ._-]+$') { throw 'Invalid installer product identity.' }
$tools = Join-Path $PSScriptRoot 'artifacts\installer-tools'
if (-not $CompilerPath) {
    $command = Get-Command makensis.exe -ErrorAction SilentlyContinue
    if ($command) { $CompilerPath = $command.Source }
    else {
        $CompilerPath = Join-Path $tools 'compiler\nsis-3.13\makensis.exe'
        if (-not (Test-Path -LiteralPath $CompilerPath)) {
            [IO.Directory]::CreateDirectory($tools) | Out-Null
            $archive = Join-Path $tools 'nsis-3.13.zip'
            if (-not (Test-Path -LiteralPath $archive)) {
                Invoke-WebRequest 'https://github.com/tauri-apps/binary-releases/releases/download/nsis-3.13/nsis-3.13.zip' -OutFile $archive -TimeoutSec 180
            }
            if ((Get-FileHash $archive).Hash -ne 'BA63DFFC4410EE89193E1CB5A41989991BD77C61068DA17E3156D136B7B0B3D8') { throw 'NSIS compiler archive hash mismatch.' }
            Add-Type -AssemblyName System.IO.Compression.FileSystem
            [IO.Compression.ZipFile]::ExtractToDirectory($archive, (Join-Path $tools 'compiler'))
        }
    }
}
if (-not (Test-Path -LiteralPath $CompilerPath)) { throw "NSIS compiler not found: $CompilerPath" }

function Get-DesktopRuntimeInstaller([string]$Directory) {
    [IO.Directory]::CreateDirectory($Directory) | Out-Null
    $file = $null
    try {
        $metadata = Invoke-RestMethod 'https://builds.dotnet.microsoft.com/dotnet/release-metadata/10.0/releases.json' -TimeoutSec 60
        $release = @($metadata.releases | Where-Object { $_.'release-version' -eq $metadata.'latest-release' })[0]
        $file = @($release.windowsdesktop.files | Where-Object name -eq 'windowsdesktop-runtime-win-x64.exe')[0]
        if (-not $file -or $file.url -notmatch '^https://builds\.dotnet\.microsoft\.com/' -or $file.hash -notmatch '^[0-9a-fA-F]{128}$') {
            throw 'The .NET 10 release metadata has no x64 Windows Desktop Runtime installer.'
        }
        $path = Join-Path $Directory "windowsdesktop-runtime-$($release.windowsdesktop.version)-win-x64.exe"
        if (-not (Test-Path -LiteralPath $path)) {
            Invoke-WebRequest $file.url -OutFile "$path.partial" -UseBasicParsing -TimeoutSec 600
            Move-Item -LiteralPath "$path.partial" -Destination $path -Force
        }
    }
    catch {
        $path = Get-ChildItem -LiteralPath $Directory -Filter 'windowsdesktop-runtime-10.0.*-win-x64.exe' |
            Sort-Object { [version]($_.Name -replace '^windowsdesktop-runtime-|-win-x64\.exe$') } -Descending |
            Select-Object -First 1 -ExpandProperty FullName
        if (-not $path) { throw "The .NET 10 Desktop Runtime installer could not be downloaded: $($_.Exception.Message)" }
        Write-Warning "Using the cached $(Split-Path -Leaf $path): $($_.Exception.Message)"
        $file = $null
    }
    if ($file -and (Get-FileHash -LiteralPath $path -Algorithm SHA512).Hash -ne $file.hash.ToUpperInvariant()) {
        Remove-Item -LiteralPath $path -Force
        throw 'The .NET Desktop Runtime installer failed SHA-512 verification.'
    }
    $signature = Get-AuthenticodeSignature -LiteralPath $path
    if ($signature.Status -ne 'Valid' -or $signature.SignerCertificate.Subject -notmatch 'O=Microsoft Corporation') {
        throw "The .NET Desktop Runtime installer is not validly signed by Microsoft: $path"
    }
    return [pscustomobject]@{ Path = $path; Version = (Split-Path -Leaf $path) -replace '^windowsdesktop-runtime-|-win-x64\.exe$' }
}
$desktopRuntime = Get-DesktopRuntimeInstaller (Join-Path $tools 'dotnet')
$runtimeVersion = [version]$desktopRuntime.Version
$runtimeLabel = "$($runtimeVersion.Major).$($runtimeVersion.Minor)"
$output = Join-Path $PSScriptRoot 'artifacts\installer'
[IO.Directory]::CreateDirectory($output) | Out-Null
$stage = Join-Path $output ('staging-' + [guid]::NewGuid().ToString('N'))
[IO.Directory]::CreateDirectory($stage) | Out-Null
function NsisString([string]$Value) { return $Value.Replace('$', '$$') }
try {
    Copy-Item -LiteralPath $published -Destination (Join-Path $stage 'WVista') -Recurse
    Copy-Item -LiteralPath $desktopRuntime.Path -Destination (Join-Path $stage 'windowsdesktop-runtime-win-x64.exe')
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
        $check.Add('    MessageBox MB_OK|MB_ICONSTOP "Close all WVista windows and check file permissions before continuing." /SD IDOK')
        $check.Add('    SetErrorLevel 1618')
        $check.Add('    Abort')
        $check.Add('  ${EndIf}')
        $check.Add('  FileClose $8')
        $check.Add('${EndIf}')
        $remove.Add('${If} ${FileExists} "$INSTDIR\' + $relative + '"')
        $remove.Add('  ClearErrors')
        $remove.Add('  Delete "$INSTDIR\' + $relative + '"')
        $remove.Add('  ${If} ${Errors}')
        $remove.Add('    MessageBox MB_OK|MB_ICONSTOP "Could not remove application files. Close WVista and retry uninstall." /SD IDOK')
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
    $source = Get-Content (Join-Path $PSScriptRoot 'src\WVista\Models.cs') -Raw
    $types = @([regex]::Matches(($source -split 'public static MediaKind')[0], '"(\.[a-z0-9]+)"') | ForEach-Object { $_.Groups[1].Value })
    $unregister = @($types | ForEach-Object { 'DeleteRegKey HKCU "Software\Classes\' + $_ + '\OpenWithList\wvista.exe"' })
    $encoding = [Text.UTF8Encoding]::new($true)
    [IO.File]::WriteAllLines((Join-Path $stage 'install-files.nsh'), $install, $encoding)
    [IO.File]::WriteAllLines((Join-Path $stage 'uninstall-files.nsh'), $remove, $encoding)
    [IO.File]::WriteAllLines((Join-Path $stage 'check-files.nsh'), $check, $encoding)
    [IO.File]::WriteAllLines((Join-Path $stage 'unregister-files.nsh'), $unregister, $encoding)
    $setup = Join-Path $output "wavedsp-vista-setup-$Version-x64.exe"
    & $CompilerPath /V2 "/DVERSION=$Version" "/DPAYLOAD=$stage" "/DOUTPUT_FILE=$setup" `
        "/DRUNTIME_VERSION=$runtimeVersion" "/DRUNTIME_LABEL=$runtimeLabel" `
        "/DPRODUCT_KEY=$ProductKey" "/DPRODUCT_NAME=$ProductName" "/DSHORTCUT_PREFIX=$ShortcutPrefix" (Join-Path $PSScriptRoot 'installer\WaveDSPVista.nsi') | Out-Host
    if ($LASTEXITCODE -ne 0) { throw 'WaveDSP Vista installer compilation failed.' }
    $manifest | ConvertTo-Json -Depth 4 | Set-Content (Join-Path $output "wavedsp-vista-$Version-manifest.json") -Encoding utf8
    Write-Output $setup
}
finally { Remove-Item -LiteralPath $stage -Recurse -Force }
