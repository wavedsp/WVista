param([switch]$Installer)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$test = Join-Path $root ('artifacts\release-tests\' + [guid]::NewGuid().ToString('N') + ' ' + [char]0x97F3)
[IO.Directory]::CreateDirectory($test) | Out-Null
$processes = [Collections.Generic.List[Diagnostics.Process]]::new()
$script:checks = 0
function Check([bool]$Condition, [string]$Message) {
    $script:checks++
    if (-not $Condition) { throw $Message }
}
function Get-UserSettingsState {
    $state = [ordered]@{}
    foreach ($name in @('.wplayer','.wvista')) {
        $path = Join-Path ([Environment]::GetFolderPath('UserProfile')) $name
        $state[$name] = Test-Path -LiteralPath $path
        if ($state[$name]) {
            foreach ($entry in Get-ChildItem -LiteralPath $path -Force -Recurse | Sort-Object FullName) {
                $state[$entry.FullName] = if ($entry.PSIsContainer) { 'directory' } else {
                    (Get-FileHash -LiteralPath $entry.FullName).Hash
                }
            }
        }
    }
    $registry = 'HKCU:\Software\WangTian\WinSap'
    $state[$registry] = Test-Path -LiteralPath $registry
    if ($state[$registry]) {
        foreach ($key in @((Get-Item -LiteralPath $registry)) + @(Get-ChildItem -LiteralPath $registry -Recurse) | Sort-Object Name) {
            $state[$key.Name] = @($key.GetValueNames() | Sort-Object | ForEach-Object {
                [ordered]@{ Name=$_; Kind=$key.GetValueKind($_).ToString()
                    Value=$key.GetValue($_, $null, [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames) }
            })
        }
    }
    return $state | ConvertTo-Json -Depth 10 -Compress
}
function WaitFor([scriptblock]$Condition, [string]$Message) {
    $watch = [Diagnostics.Stopwatch]::StartNew()
    while (-not (& $Condition) -and $watch.Elapsed.TotalSeconds -lt 20) { Start-Sleep -Milliseconds 100 }
    Check ([bool](& $Condition)) $Message
}
function Test-DesktopRuntime([string]$Root) {
    if (-not $Root) { return $false }
    foreach ($version in @(Get-ChildItem -LiteralPath (Join-Path $Root 'shared\Microsoft.WindowsDesktop.App') -Directory -Filter '10.0.*' -ErrorAction SilentlyContinue)) {
        if (Test-Path -LiteralPath (Join-Path $Root "shared\Microsoft.NETCore.App\$($version.Name)\coreclr.dll")) { return $true }
    }
    return $false
}
$machineRuntimeRoot = (Get-ItemProperty 'HKLM:\SOFTWARE\WOW6432Node\dotnet\Setup\InstalledVersions\x64' -ErrorAction SilentlyContinue).InstallLocation
if (-not $machineRuntimeRoot) { $machineRuntimeRoot = Join-Path $env:ProgramFiles 'dotnet' }
$machineRuntimeRoot = $machineRuntimeRoot.TrimEnd('\')
$hasMachineRuntime = Test-DesktopRuntime $machineRuntimeRoot
$runtimeRoot = if ($hasMachineRuntime) { $machineRuntimeRoot } else {
    @($env:DOTNET_ROOT, (Join-Path $env:USERPROFILE '.dotnet')) | Where-Object { Test-DesktopRuntime $_ } | Select-Object -First 1
}
if (-not $runtimeRoot) { throw 'The .NET 10 Desktop Runtime is required to run the release tests.' }
$runtimeRoot = $runtimeRoot.TrimEnd('\')
$setupRuntimeOption = if ($hasMachineRuntime) { '' } else { '/NORUNTIME ' }
if (-not $hasMachineRuntime) { Write-Output "No machine-wide .NET 10 Desktop Runtime: using $runtimeRoot and installing with /NORUNTIME." }
function StartViewer([string]$Exe, [string]$Settings, [string]$Media) {
    $arguments = '--settings-dir "' + $Settings + '"'
    if ($Media) { $arguments += ' "' + $Media + '"' }
    $oldRoot = $env:DOTNET_ROOT
    $oldRootX64 = $env:DOTNET_ROOT_X64
    try {
        $env:DOTNET_ROOT = if ($hasMachineRuntime) { $null } else { $runtimeRoot }
        $env:DOTNET_ROOT_X64 = $env:DOTNET_ROOT
        $process = Start-Process -FilePath $Exe -ArgumentList $arguments -PassThru
    }
    finally {
        $env:DOTNET_ROOT = $oldRoot
        $env:DOTNET_ROOT_X64 = $oldRootX64
    }
    $processes.Add($process)
    WaitFor { $process.Refresh(); -not $process.HasExited -and $process.MainWindowHandle -ne 0 } 'Published viewer did not open a real window.'
    $runtime = @($process.Modules | Where-Object ModuleName -eq 'coreclr.dll')
    Check ($runtime.Count -eq 1 -and $runtime[0].FileName.StartsWith((Join-Path $runtimeRoot 'shared\Microsoft.NETCore.App\10.0.'), [StringComparison]::OrdinalIgnoreCase)) 'Viewer must load the shared .NET 10 runtime, not an app-local copy.'
    Check (-not (Test-Path -LiteralPath (Join-Path (Split-Path $Exe -Parent) 'coreclr.dll'))) 'Viewer must not bundle the .NET runtime.'
    return $process
}
function CloseViewer([Diagnostics.Process]$Process) {
    $Process.Refresh()
    Check ($Process.CloseMainWindow()) 'Could not close the owned viewer window.'
    Check ($Process.WaitForExit(20000)) 'Owned viewer did not shut down cleanly.'
    Check ($Process.ExitCode -eq 0) 'Published viewer exited with an error.'
}
Add-Type @'
using System;
using System.Runtime.InteropServices;
using System.Text;
[ComImport, Guid("000214F9-0000-0000-C000-000000000046"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
public interface WVistaReleaseLink {
    void GetPath([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder path, int capacity, IntPtr data, uint flags);
    void GetIDList(out IntPtr list);
    void SetIDList(IntPtr list);
    void GetDescription([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder text, int capacity);
    void SetDescription([MarshalAs(UnmanagedType.LPWStr)] string text);
    void GetWorkingDirectory([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder path, int capacity);
    void SetWorkingDirectory([MarshalAs(UnmanagedType.LPWStr)] string path);
    void GetArguments([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder text, int capacity);
    void SetArguments([MarshalAs(UnmanagedType.LPWStr)] string text);
    void GetHotkey(out short hotkey);
    void SetHotkey(short hotkey);
    void GetShowCmd(out int command);
    void SetShowCmd(int command);
    void GetIconLocation([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder path, int capacity, out int index);
}
public sealed class WVistaReleaseShortcut {
    public string Target;
    public string Icon;
    public int IconIndex;
}
public static class WVistaReleaseWindow {
    [DllImport("user32.dll", EntryPoint="GetWindowLongPtrW")]
    public static extern IntPtr GetStyle(IntPtr window, int index);
    public static WVistaReleaseShortcut ReadShortcut(string path) {
        var link = Activator.CreateInstance(Type.GetTypeFromCLSID(new Guid("00021401-0000-0000-C000-000000000046")));
        try {
            ((System.Runtime.InteropServices.ComTypes.IPersistFile)link).Load(path, 0);
            var target = new StringBuilder(32768);
            var icon = new StringBuilder(32768);
            int index;
            ((WVistaReleaseLink)link).GetPath(target, target.Capacity, IntPtr.Zero, 4);
            ((WVistaReleaseLink)link).GetIconLocation(icon, icon.Capacity, out index);
            return new WVistaReleaseShortcut { Target=target.ToString(), Icon=icon.ToString(), IconIndex=index };
        }
        finally { Marshal.FinalReleaseComObject(link); }
    }
}
'@
function Check-InstalledIcon([string]$Setup, [string]$Install, [string]$Name, [string]$Prefix) {
    Add-Type -AssemblyName System.Drawing
    $iconPath = Join-Path $Install 'WVista\wvista.ico'
    foreach ($link in @(
        (Join-Path ([Environment]::GetFolderPath('DesktopDirectory')) ($Prefix + ' - WVista.lnk')),
        (Join-Path ([Environment]::GetFolderPath('Programs')) ($Name + '\WVista.lnk')))) {
        $shortcut = [WVistaReleaseWindow]::ReadShortcut($link)
        Check ($shortcut.Icon -eq $iconPath -and $shortcut.IconIndex -eq 0) 'WVista shortcut must explicitly use the packaged flower-ring icon.'
    }
    foreach ($file in @($Setup, (Join-Path $Install 'Uninstall-Vista.exe'), (Join-Path $Install 'WVista\wvista.exe'))) {
        $icon = [Drawing.Icon]::ExtractAssociatedIcon($file)
        try {
            $bitmap = $icon.ToBitmap()
            try {
                $green = $bitmap.GetPixel([int][Math]::Floor($bitmap.Width * 0.22), [int][Math]::Floor($bitmap.Height * 0.22))
                $orange = $bitmap.GetPixel([int][Math]::Floor($bitmap.Width * 0.78), [int][Math]::Floor($bitmap.Height * 0.22))
                Check ($green.G -gt $green.R * 1.3 -and $green.G -gt $green.B * 1.3 -and
                    $orange.R -gt 200 -and $orange.R -gt $orange.G * 1.1 -and $orange.G -gt $orange.B * 1.2) "Executable must embed the green/orange ring rather than the old flowers or NSIS default: $file"
            }
            finally { $bitmap.Dispose() }
        }
        finally { $icon.Dispose() }
    }
}
try {
    Copy-Item -LiteralPath (Join-Path $root 'artifacts\test-media\basic.heic') -Destination (Join-Path $test 'image.heic')
    & ffmpeg.exe -hide_banner -loglevel error -f lavfi -i 'testsrc2=size=320x180:rate=24:duration=12' `
        -an -c:v libx264 -preset ultrafast -threads 1 (Join-Path $test 'video.mp4')
    if ($LASTEXITCODE -ne 0) { throw 'Release video fixture generation failed.' }
    $exe = Join-Path $root 'bin\wvista.exe'
    $first = StartViewer $exe (Join-Path $test 'first settings') (Join-Path $test 'image.heic')
    $second = StartViewer $exe (Join-Path $test 'second settings') (Join-Path $test 'video.mp4')
    WaitFor { $second.Refresh(); @($second.Modules | Where-Object ModuleName -eq 'libmpv-2.dll').Count -eq 1 } 'Published video engine did not load.'
    WaitFor { $first.Refresh(); @($first.Modules | Where-Object ModuleName -eq 'Magick.Native-Q16-HDRI-x64.dll').Count -eq 1 } 'Published image decoder did not load.'
    $first.Refresh(); $second.Refresh()
    Check (-not $first.HasExited -and -not $second.HasExited -and $first.Id -ne $second.Id) 'Independent processes must remain open simultaneously.'
    Check (([WVistaReleaseWindow]::GetStyle($first.MainWindowHandle, -16).ToInt64() -band 0xC00000) -ne 0) 'Image process must restore its main-window placement rather than force fullscreen.'
    Check (([WVistaReleaseWindow]::GetStyle($second.MainWindowHandle, -16).ToInt64() -band 0xC00000) -ne 0) 'Video process must retain its main-window title bar.'
    $firstModules = @($first.Modules)
    $secondModules = @($second.Modules)
    Check (-not ($firstModules | Where-Object ModuleName -eq 'libmpv-2.dll')) 'Image-only process must not load the video engine.'
    foreach ($name in @('libmpv-2.dll','vulkan-1.dll')) {
        $module = $secondModules | Where-Object ModuleName -eq $name
        Check ($module -and $module.FileName.StartsWith((Join-Path $root 'bin') + '\', [StringComparison]::OrdinalIgnoreCase)) "Decoder must load app-locally: $name"
    }
    CloseViewer $first
    CloseViewer $second
    $saved = Get-Content (Join-Path $test 'first settings\settings.json') -Raw | ConvertFrom-Json
    Check ($saved.LastFile -eq (Join-Path $test 'image.heic')) 'Image process must persist its own last view.'
    $restored = StartViewer $exe (Join-Path $test 'first settings') ''
    Start-Sleep -Milliseconds 700
    Check (([WVistaReleaseWindow]::GetStyle($restored.MainWindowHandle, -16).ToInt64() -band 0xC00000) -ne 0) 'No-file launch must restore the complete main window, not fullscreen.'
    CloseViewer $restored
    if ($Installer) {
        $identity = 'WaveDSP.Vista.Test.' + [guid]::NewGuid().ToString('N')
        $name = 'WaveDSP Vista Test ' + [guid]::NewGuid().ToString('N')
        $prefix = $name + ' Desktop'
        $setup = & (Join-Path $root 'build-installer.ps1') -SkipBuild -ProductKey $identity -ProductName $name -ShortcutPrefix $prefix | Select-Object -Last 1
        $legacyShortcut = Join-Path ([Environment]::GetFolderPath('DesktopDirectory')) ($name + ' - WVista.lnk')
        [IO.File]::WriteAllText($legacyShortcut, 'legacy shortcut')
        $install = Join-Path $test 'installed wavedsp'
        [IO.Directory]::CreateDirectory((Join-Path $install 'WPlayer')) | Out-Null
        [IO.File]::WriteAllText((Join-Path $install 'WPlayer\audio-sentinel.txt'), 'Preserve WaveDSP Audio')
        $job = Start-Process $setup -ArgumentList ($setupRuntimeOption + '/S /CURRENTUSER /D=' + $install) -PassThru -Wait
        Check ($job.ExitCode -eq 0) 'Per-user installer must succeed.'
        $manifest = Get-Content (Join-Path $root 'artifacts\installer\wavedsp-vista-1.0.0-manifest.json') -Raw | ConvertFrom-Json
        foreach ($file in $manifest) {
            $path = Join-Path $install $file.Path
            Check ((Test-Path -LiteralPath $path) -and (Get-FileHash -LiteralPath $path).Hash -eq $file.SHA256) "Installed file must exactly match the publish: $($file.Path)"
        }
        $key = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\' + $identity
        Check ((Get-ItemProperty $key).InstallLocation -eq $install) 'Per-user uninstall registration must point to the selected directory.'
        Check ((Get-ItemProperty $key).DisplayName -eq 'WaveDsp WVista') 'Installed apps must use the exact WaveDsp WVista package name.'
        Check ((Get-ItemProperty $key).DisplayIcon -eq (Join-Path $install 'WVista\wvista.ico')) 'Installed apps must use the packaged flower-ring icon.'
        $shortcut = Join-Path ([Environment]::GetFolderPath('DesktopDirectory')) ($prefix + ' - WVista.lnk')
        Check ((Test-Path $shortcut) -and [WVistaReleaseWindow]::ReadShortcut($shortcut).Target -eq (Join-Path $install 'WVista\wvista.exe')) 'Desktop shortcut must point to the installed viewer, including Unicode directory names.'
        Check (-not (Test-Path -LiteralPath $legacyShortcut)) 'Setup must replace the legacy product-named desktop shortcut.'
        Check-InstalledIcon $setup $install $name $prefix
        $installed = StartViewer (Join-Path $install 'WVista\wvista.exe') (Join-Path $test 'installed settings') (Join-Path $test 'video.mp4')
        Start-Sleep -Milliseconds 700
        $job = Start-Process $setup -ArgumentList ($setupRuntimeOption + '/S /CURRENTUSER /D=' + $install) -PassThru -Wait
        Check ($job.ExitCode -eq 1618) 'Upgrade must refuse a running viewer before overwriting its files.'
        CloseViewer $installed
        $extra = Join-Path $install 'WVista\keep-personal.txt'
        [IO.File]::WriteAllText($extra, 'Preserve unknown files')
        $userSettings = Get-UserSettingsState
        $uninstaller = Start-Process (Join-Path $install 'Uninstall-Vista.exe') -ArgumentList '/S' -PassThru
        $uninstaller.WaitForExit(20000) | Out-Null
        WaitFor { -not (Test-Path -LiteralPath (Join-Path $install 'install-vista.ini')) } 'Uninstaller must complete.'
        Check ((Get-UserSettingsState) -ceq $userSettings) 'Uninstall must leave .wplayer, .wvista and all WinSap settings registry values unchanged.'
        Check (-not (Test-Path -LiteralPath (Join-Path $install 'WVista\wvista.exe'))) 'Uninstaller must remove its executable.'
        Check ((Test-Path -LiteralPath $extra) -and (Test-Path -LiteralPath (Join-Path $install 'WPlayer\audio-sentinel.txt'))) 'Uninstall must preserve personal files and WaveDSP Audio.'
        Check (-not (Test-Path $key) -and -not (Test-Path $shortcut)) 'Uninstall must remove its own registration and shortcut.'
        $principal = [Security.Principal.WindowsPrincipal]::new([Security.Principal.WindowsIdentity]::GetCurrent())
        if ($principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
            $machine = Join-Path $test 'machine wavedsp'
            $job = Start-Process $setup -ArgumentList ($setupRuntimeOption + '/S /ALLUSERS /D=' + $machine) -PassThru -Wait
            Check ($job.ExitCode -eq 0) 'All-users installation must succeed when already elevated.'
            $machineKey = 'HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall\' + $identity
            Check ((Get-ItemProperty $machineKey).InstallLocation -eq $machine) 'All-users registration must be in the machine hive.'
            Check ((Get-ItemProperty $machineKey).DisplayName -eq 'WaveDsp WVista') 'All-users Installed apps name must be WaveDsp WVista.'
            $commonLink = Join-Path ([Environment]::GetFolderPath('CommonDesktopDirectory')) ($prefix + ' - WVista.lnk')
            Check ((Test-Path $commonLink) -and [WVistaReleaseWindow]::ReadShortcut($commonLink).Target -eq (Join-Path $machine 'WVista\wvista.exe')) 'All-users desktop shortcut must preserve Unicode paths.'
            $userSettings = Get-UserSettingsState
            $uninstaller = Start-Process (Join-Path $machine 'Uninstall-Vista.exe') -ArgumentList '/S' -PassThru
            $uninstaller.WaitForExit(20000) | Out-Null
            WaitFor { -not (Test-Path -LiteralPath (Join-Path $machine 'install-vista.ini')) } 'All-users uninstaller must complete.'
            Check ((Get-UserSettingsState) -ceq $userSettings) 'All-users uninstall must preserve both profile settings folders and WinSap settings registry values.'
            Check (-not (Test-Path $machineKey) -and -not (Test-Path $commonLink)) 'All-users uninstall must remove only its own machine registration and shortcuts.'
        }
        else { Write-Output 'All-users install/uninstall not exercised: this test process is not elevated.' }
        & (Join-Path $root 'build-installer.ps1') -SkipBuild | Out-Host
    }
    Write-Output "PASS: $script:checks release assertions (installer requested: $Installer)."
}
finally {
    foreach ($process in $processes) {
        if (-not $process.HasExited) { Stop-Process -Id $process.Id -Force }
        $process.Dispose()
    }
}
Remove-Item -LiteralPath $test -Recurse -Force
