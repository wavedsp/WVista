param([switch]$Installer)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$header = Get-Content -Raw -LiteralPath (Join-Path $root 'src\Win32\version.h')
$version = (@('MAJOR', 'MINOR', 'PATCH') | ForEach-Object { [regex]::Match($header, "WVISTA_VERSION_$_\s+(\d+)").Groups[1].Value }) -join '.'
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
    foreach ($name in @('.wplayer','.wvista','.winipv','.winvmp')) {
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
function StartViewer([string]$Exe, [string]$Settings, [string]$Media) {
    $arguments = '--settings-dir "' + $Settings + '"'
    if ($Media) { $arguments += ' "' + $Media + '"' }
    $process = Start-Process -FilePath $Exe -ArgumentList $arguments -PassThru
    $processes.Add($process)
    WaitFor { $process.Refresh(); -not $process.HasExited -and $process.MainWindowHandle -ne 0 } 'Published viewer did not open a real window.'
    Check (-not ($process.Modules | Where-Object ModuleName -in @('coreclr.dll','hostfxr.dll'))) 'The native 2.x viewer must not load a .NET runtime.'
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
    delegate bool EnumProc(IntPtr window, IntPtr data);
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc callback, IntPtr data);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr window, out uint process);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr window);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetClassName(IntPtr window, StringBuilder name, int capacity);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetWindowText(IntPtr window, StringBuilder text, int capacity);
    [DllImport("user32.dll")] static extern bool PostMessage(IntPtr window, uint message, IntPtr wParam, IntPtr lParam);
    // Caption of a process's visible message box. Its text is not readable: Windows 11
    // draws the message without child controls, so the wording is covered by unit tests.
    public static string DialogText(int processId, bool dismiss) {
        string found = null;
        EnumWindows((window, data) => {
            uint owner;
            GetWindowThreadProcessId(window, out owner);
            var name = new StringBuilder(64);
            GetClassName(window, name, name.Capacity);
            if (owner != (uint)processId || !IsWindowVisible(window) || name.ToString() != "#32770") return true;
            var text = new StringBuilder(1024);
            GetWindowText(window, text, text.Capacity);
            found = text.ToString();
            if (dismiss) PostMessage(window, 0x0010, IntPtr.Zero, IntPtr.Zero);
            return false;
        }, IntPtr.Zero);
        return found;
    }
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
        (Join-Path ([Environment]::GetFolderPath('DesktopDirectory')) ($Prefix + ' - WinIPV.lnk')),
        (Join-Path ([Environment]::GetFolderPath('Programs')) ($Name + '\WVista.lnk')),
        (Join-Path ([Environment]::GetFolderPath('Programs')) ($Name + '\WinIPV.lnk')))) {
        $shortcut = [WVistaReleaseWindow]::ReadShortcut($link)
        Check ($shortcut.Icon -eq $iconPath -and $shortcut.IconIndex -eq 0) "Shortcut must explicitly use the packaged flower-ring icon: $link"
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
    $playIcon = Join-Path $Install 'WVista\winvmp.ico'
    foreach ($link in @(
        (Join-Path ([Environment]::GetFolderPath('DesktopDirectory')) ($Prefix + ' - WinVMP.lnk')),
        (Join-Path ([Environment]::GetFolderPath('Programs')) ($Name + '\WinVMP.lnk')))) {
        $playShortcut = [WVistaReleaseWindow]::ReadShortcut($link)
        Check ($playShortcut.Icon -eq $playIcon -and $playShortcut.IconIndex -eq 0) "WinVMP shortcut must explicitly use the packaged play-button icon: $link"
    }
    $icon = [Drawing.Icon]::ExtractAssociatedIcon((Join-Path $Install 'WVista\winvmp.exe'))
    try {
        $bitmap = $icon.ToBitmap()
        try {
            # The triangle's centroid sits at the icon centre, where WVista shows its flowers.
            $play = $bitmap.GetPixel([int][Math]::Floor($bitmap.Width * 0.5), [int][Math]::Floor($bitmap.Height * 0.5))
            $green = $bitmap.GetPixel([int][Math]::Floor($bitmap.Width * 0.22), [int][Math]::Floor($bitmap.Height * 0.22))
            Check ($play.R -gt 200 -and $play.G -gt 100 -and $play.G -lt 180 -and $play.B -lt 110 -and
                $green.G -gt $green.R * 1.3) 'WinVMP must embed the orange play button inside the ring.'
        }
        finally { $bitmap.Dispose() }
    }
    finally { $icon.Dispose() }
}
try {
    Copy-Item -LiteralPath (Join-Path $root 'artifacts\test-media\basic.heic') -Destination (Join-Path $test 'image.heic')
    & ffmpeg.exe -hide_banner -loglevel error -f lavfi -i 'testsrc2=size=320x180:rate=24:duration=12' `
        -an -c:v libx264 -preset ultrafast -threads 1 (Join-Path $test 'video.mp4')
    if ($LASTEXITCODE -ne 0) { throw 'Release video fixture generation failed.' }
    & ffmpeg.exe -hide_banner -loglevel error -f lavfi -i 'testsrc2=size=320x180' -frames:v 1 (Join-Path $test 'image.jpg')
    if ($LASTEXITCODE -ne 0) { throw 'Release JPEG fixture generation failed.' }
    $exe = Join-Path $root 'bin\wvista.exe'
    $jpeg = StartViewer $exe (Join-Path $test 'jpeg settings') (Join-Path $test 'image.jpg')
    WaitFor { $jpeg.Refresh(); $jpeg.MainWindowTitle -like 'image.jpg*' } 'Published viewer did not show the JPEG.'
    Start-Sleep -Milliseconds 500
    $jpeg.Refresh()
    Check (-not ($jpeg.Modules | Where-Object { $_.ModuleName -like 'CORE_RL_*' -or $_.ModuleName -eq 'libmpv-2.dll' })) 'A JPEG must open without loading ImageMagick or the video engine.'
    CloseViewer $jpeg
    $first = StartViewer $exe (Join-Path $test 'first settings') (Join-Path $test 'image.heic')
    $second = StartViewer $exe (Join-Path $test 'second settings') (Join-Path $test 'video.mp4')
    WaitFor { $second.Refresh(); @($second.Modules | Where-Object ModuleName -eq 'libmpv-2.dll').Count -eq 1 } 'Published video engine did not load.'
    WaitFor { $first.Refresh(); @($first.Modules | Where-Object ModuleName -eq 'CORE_RL_MagickCore_.dll').Count -eq 1 } 'Published image decoder did not load.'
    $first.Refresh()
    $magick = $first.Modules | Where-Object ModuleName -eq 'CORE_RL_MagickCore_.dll'
    Check ($magick.FileName.StartsWith((Join-Path $root 'bin\imagemagick') + '\', [StringComparison]::OrdinalIgnoreCase)) 'ImageMagick must load from the private bin\imagemagick folder.'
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

    # WinIPV and WinVMP: the same code base restricted to one media kind.
    $products = @(
        @{ Exe='wvista.exe'; Name='WVista'; Description='WaveDSP image and video viewer' },
        @{ Exe='winipv.exe'; Name='WinIPV'; Description='Image and Photo Viewer for Windows' },
        @{ Exe='winvmp.exe'; Name='WinVMP'; Description='Movie and Video Player for Windows' })
    foreach ($product in $products) {
        $path = Join-Path $root ('bin\' + $product.Exe)
        Check (Test-Path -LiteralPath $path) "Publish must contain $($product.Exe)."
        $info = (Get-Item -LiteralPath $path).VersionInfo
        Check ($info.ProductName -eq $product.Name -and $info.OriginalFilename -eq $product.Exe -and $info.InternalName -eq ($product.Exe -replace '\.exe$') -and
            $info.ProductVersion -like "$version*" -and $info.FileVersion -like "$version*") "$($product.Exe) must carry its own $version version information."
        Check ($info.FileDescription -like ($product.Name + '*')) "$($product.Exe) must describe itself as $($product.Name)."
    }
    $ipvSettings = Join-Path $test 'winipv settings'
    $ipv = StartViewer (Join-Path $root 'bin\winipv.exe') $ipvSettings (Join-Path $test 'image.jpg')
    WaitFor { $ipv.Refresh(); $ipv.MainWindowTitle -eq 'image.jpg - WinIPV' } 'WinIPV did not show the JPEG with its own title.'
    Start-Sleep -Milliseconds 500
    $ipv.Refresh()
    Check (-not ($ipv.Modules | Where-Object { $_.ModuleName -in @('libmpv-2.dll','vulkan-1.dll') -or $_.ModuleName -like 'CORE_RL_*' })) 'WinIPV must open a JPEG without the video engine or ImageMagick.'
    CloseViewer $ipv
    $saved = Get-Content (Join-Path $ipvSettings 'settings.json') -Raw | ConvertFrom-Json
    Check ($saved.LastFile -eq (Join-Path $test 'image.jpg')) 'WinIPV must persist its own settings.json.'
    $refused = StartViewer (Join-Path $root 'bin\winipv.exe') (Join-Path $test 'winipv refusal') (Join-Path $test 'video.mp4')
    $dialog = $null
    WaitFor { $script:dialog = [WVistaReleaseWindow]::DialogText($refused.Id, $false); $null -ne $script:dialog } 'WinIPV must explain why it does not open a video.'
    Check ($dialog -eq 'WinIPV') "WinIPV refusal must be its own message box: $dialog"
    $refused.Refresh()
    Check (-not ($refused.Modules | Where-Object ModuleName -in @('libmpv-2.dll','vulkan-1.dll'))) 'WinIPV must not load the video engine for a refused video.'
    [WVistaReleaseWindow]::DialogText($refused.Id, $true) | Out-Null
    # The refused file's folder still opens in WinIPV's own kind, as browsing to it would.
    Start-Sleep -Milliseconds 700
    WaitFor { $refused.Refresh(); -not $refused.HasExited -and $refused.MainWindowTitle -like '* - WinIPV' -and $refused.MainWindowTitle -notlike 'video.mp4*' } 'WinIPV must stay open in its own kind after refusing a video.'
    CloseViewer $refused
    $vmpSettings = Join-Path $test 'winvmp settings'
    $vmp = StartViewer (Join-Path $root 'bin\winvmp.exe') $vmpSettings (Join-Path $test 'video.mp4')
    WaitFor { $vmp.Refresh(); $vmp.MainWindowTitle -eq 'video.mp4 - WinVMP' } 'WinVMP did not show the video with its own title.'
    WaitFor { $vmp.Refresh(); @($vmp.Modules | Where-Object ModuleName -eq 'libmpv-2.dll').Count -eq 1 } 'WinVMP video engine did not load.'
    Check (-not ($vmp.Modules | Where-Object ModuleName -like 'CORE_RL_*')) 'WinVMP must never load ImageMagick.'
    CloseViewer $vmp
    $saved = Get-Content (Join-Path $vmpSettings 'settings.json') -Raw | ConvertFrom-Json
    Check ($saved.LastFile -eq (Join-Path $test 'video.mp4') -and $saved.Kind -eq 1) 'WinVMP must persist its own settings.json.'
    $refused = StartViewer (Join-Path $root 'bin\winvmp.exe') (Join-Path $test 'winvmp refusal') (Join-Path $test 'image.heic')
    $dialog = $null
    WaitFor { $script:dialog = [WVistaReleaseWindow]::DialogText($refused.Id, $false); $null -ne $script:dialog } 'WinVMP must explain why it does not open an image.'
    Check ($dialog -eq 'WinVMP') "WinVMP refusal must be its own message box: $dialog"
    [WVistaReleaseWindow]::DialogText($refused.Id, $true) | Out-Null
    Start-Sleep -Milliseconds 700
    WaitFor { $refused.Refresh(); -not $refused.HasExited -and $refused.MainWindowTitle -eq 'video.mp4 - WinVMP' } 'WinVMP must stay open in its own kind after refusing an image.'
    $refused.Refresh()
    Check (-not ($refused.Modules | Where-Object ModuleName -like 'CORE_RL_*')) 'WinVMP must not load ImageMagick for a refused image.'
    CloseViewer $refused
    if ($Installer) {
        $identity = 'WaveDSP.Vista.Test.' + [guid]::NewGuid().ToString('N')
        $name = 'WaveDSP Vista Test ' + [guid]::NewGuid().ToString('N')
        $prefix = $name + ' Desktop'
        $setup = & (Join-Path $root 'build-installer.ps1') -SkipBuild -ProductKey $identity -ProductName $name -ShortcutPrefix $prefix | Select-Object -Last 1
        $legacyShortcut = Join-Path ([Environment]::GetFolderPath('DesktopDirectory')) ($name + ' - WVista.lnk')
        [IO.File]::WriteAllText($legacyShortcut, 'legacy shortcut')
        $oldViewerShortcut = Join-Path ([Environment]::GetFolderPath('DesktopDirectory')) ($prefix + ' - WVista.lnk')
        [IO.File]::WriteAllText($oldViewerShortcut, 'WVista 2.0 desktop shortcut')
        $install = Join-Path $test 'installed wavedsp'
        [IO.Directory]::CreateDirectory((Join-Path $install 'WPlayer')) | Out-Null
        [IO.File]::WriteAllText((Join-Path $install 'WPlayer\audio-sentinel.txt'), 'Preserve WaveDSP Audio')
        $job = Start-Process $setup -ArgumentList ('/S /CURRENTUSER /D=' + $install) -PassThru -Wait
        Check ($job.ExitCode -eq 0) 'Per-user installer must succeed.'
        $manifest = Get-Content (Join-Path $root "artifacts\installer\wavedsp-vista-$version-manifest.json") -Raw | ConvertFrom-Json
        foreach ($file in $manifest) {
            $path = Join-Path $install $file.Path
            Check ((Test-Path -LiteralPath $path) -and (Get-FileHash -LiteralPath $path).Hash -eq $file.SHA256) "Installed file must exactly match the publish: $($file.Path)"
        }
        $key = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\' + $identity
        Check ((Get-ItemProperty $key).InstallLocation -eq $install) 'Per-user uninstall registration must point to the selected directory.'
        Check ((Get-ItemProperty $key).DisplayName -eq 'WaveDSP WVista (WinIPV and WinVMP)') 'Installed apps must use the exact WaveDSP WVista (WinIPV and WinVMP) package name.'
        Check ((Get-ItemProperty $key).DisplayIcon -eq (Join-Path $install 'WVista\wvista.ico')) 'Installed apps must use the packaged flower-ring icon.'
        $desktopLinks = @(
            @{ Path=(Join-Path ([Environment]::GetFolderPath('DesktopDirectory')) ($prefix + ' - WinIPV.lnk')); Exe='winipv.exe' },
            @{ Path=(Join-Path ([Environment]::GetFolderPath('DesktopDirectory')) ($prefix + ' - WinVMP.lnk')); Exe='winvmp.exe' })
        foreach ($desktopLink in $desktopLinks) {
            Check ((Test-Path -LiteralPath $desktopLink.Path) -and [WVistaReleaseWindow]::ReadShortcut($desktopLink.Path).Target -eq (Join-Path $install ('WVista\' + $desktopLink.Exe))) "Desktop shortcut must point to the installed $($desktopLink.Exe), including Unicode directory names."
        }
        Check (-not (Test-Path -LiteralPath $oldViewerShortcut)) 'Setup must remove the WVista desktop shortcut; WVista keeps only its Start menu shortcut.'
        Check (-not (Test-Path -LiteralPath $legacyShortcut)) 'Setup must replace the legacy product-named desktop shortcut.'
        Check-InstalledIcon $setup $install $name $prefix
        foreach ($product in @(@{ Link='WVista.lnk'; Exe='wvista.exe' }, @{ Link='WinIPV.lnk'; Exe='winipv.exe' }, @{ Link='WinVMP.lnk'; Exe='winvmp.exe' })) {
            $link = Join-Path ([Environment]::GetFolderPath('Programs')) ($name + '\' + $product.Link)
            Check ((Test-Path -LiteralPath $link) -and [WVistaReleaseWindow]::ReadShortcut($link).Target -eq (Join-Path $install ('WVista\' + $product.Exe))) "Start menu shortcut $($product.Link) must point to the installed $($product.Exe)."
        }
        # Open with registrations as the installed WinIPV / WinVMP would write them; uninstall must remove them.
        # Only exercised when this user has no real registration that the test could overwrite.
        $registrations = @(
            @{ Exe='winipv.exe'; Name='WinIPV'; ProgId='WaveDSP.WinIPV.Image'; Type='.jpg' },
            @{ Exe='winvmp.exe'; Name='WinVMP'; ProgId='WaveDSP.WinVMP.Video'; Type='.mkv' })
        $registered = $false
        $existing = @($registrations | Where-Object { (Test-Path ('HKCU:\Software\Classes\Applications\' + $_.Exe)) -or (Test-Path ('HKCU:\Software\Classes\' + $_.ProgId)) -or (Test-Path ('HKCU:\Software\WaveDSP\' + $_.Name)) })
        if ($existing.Count -eq 0) {
            foreach ($entry in $registrations) {
                $open = '"' + (Join-Path $install ('WVista\' + $entry.Exe)) + '" "%1"'
                New-Item -Path ('HKCU:\Software\Classes\Applications\' + $entry.Exe + '\shell\open\command') -Force | Set-ItemProperty -Name '(default)' -Value $open
                New-Item -Path ('HKCU:\Software\Classes\' + $entry.ProgId + '\shell\open\command') -Force | Set-ItemProperty -Name '(default)' -Value $open
                New-Item -Path ('HKCU:\Software\Classes\' + $entry.Type + '\OpenWithList\' + $entry.Exe) -Force | Out-Null
                $progIds = 'HKCU:\Software\Classes\' + $entry.Type + '\OpenWithProgids'
                if (-not (Test-Path $progIds)) { New-Item -Path $progIds -Force | Out-Null }
                New-ItemProperty -Path $progIds -Name $entry.ProgId -PropertyType None -Value ([byte[]]@()) -Force | Out-Null
                New-Item -Path ('HKCU:\Software\WaveDSP\' + $entry.Name + '\Capabilities\FileAssociations') -Force | Set-ItemProperty -Name $entry.Type -Value $entry.ProgId
                Set-ItemProperty -Path 'HKCU:\Software\RegisteredApplications' -Name $entry.Name -Value ('Software\WaveDSP\' + $entry.Name + '\Capabilities')
            }
            $registered = $true
        }
        else { Write-Output 'Open with removal not exercised: this user already has a WinIPV or WinVMP registration.' }
        $installed = StartViewer (Join-Path $install 'WVista\wvista.exe') (Join-Path $test 'installed settings') (Join-Path $test 'video.mp4')
        Start-Sleep -Milliseconds 700
        $job = Start-Process $setup -ArgumentList ('/S /CURRENTUSER /D=' + $install) -PassThru -Wait
        Check ($job.ExitCode -eq 1618) 'Upgrade must refuse a running viewer before overwriting its files.'
        CloseViewer $installed
        $extra = Join-Path $install 'WVista\keep-personal.txt'
        [IO.File]::WriteAllText($extra, 'Preserve unknown files')
        $userSettings = Get-UserSettingsState
        $uninstaller = Start-Process (Join-Path $install 'Uninstall-Vista.exe') -ArgumentList '/S' -PassThru
        $uninstaller.WaitForExit(20000) | Out-Null
        WaitFor { -not (Test-Path -LiteralPath (Join-Path $install 'install-vista.ini')) } 'Uninstaller must complete.'
        Check ((Get-UserSettingsState) -ceq $userSettings) 'Uninstall must leave .wplayer, .wvista, .winipv, .winvmp and all WinSap settings registry values unchanged.'
        Check (-not (Test-Path -LiteralPath (Join-Path $install 'WVista\wvista.exe'))) 'Uninstaller must remove its executable.'
        Check ((Test-Path -LiteralPath $extra) -and (Test-Path -LiteralPath (Join-Path $install 'WPlayer\audio-sentinel.txt'))) 'Uninstall must preserve personal files and WaveDSP Audio.'
        Check (-not (Test-Path $key) -and -not ($desktopLinks | Where-Object { Test-Path -LiteralPath $_.Path })) 'Uninstall must remove its own registration and desktop shortcuts.'
        Check (-not (Test-Path -LiteralPath (Join-Path ([Environment]::GetFolderPath('Programs')) $name))) 'Uninstall must remove the WVista, WinIPV and WinVMP Start menu shortcuts.'
        if ($registered) {
            foreach ($entry in $registrations) {
                Check (-not (Test-Path ('HKCU:\Software\Classes\Applications\' + $entry.Exe)) -and -not (Test-Path ('HKCU:\Software\Classes\' + $entry.ProgId)) -and
                    -not (Test-Path ('HKCU:\Software\Classes\' + $entry.Type + '\OpenWithList\' + $entry.Exe)) -and
                    $null -eq (Get-ItemProperty ('HKCU:\Software\Classes\' + $entry.Type + '\OpenWithProgids') -Name $entry.ProgId -ErrorAction SilentlyContinue) -and
                    -not (Test-Path ('HKCU:\Software\WaveDSP\' + $entry.Name)) -and
                    $null -eq (Get-ItemProperty 'HKCU:\Software\RegisteredApplications' -Name $entry.Name -ErrorAction SilentlyContinue)) "Uninstall must remove the $($entry.Name) Open with registration."
            }
        }
        $principal = [Security.Principal.WindowsPrincipal]::new([Security.Principal.WindowsIdentity]::GetCurrent())
        if ($principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
            $machine = Join-Path $test 'machine wavedsp'
            $job = Start-Process $setup -ArgumentList ('/S /ALLUSERS /D=' + $machine) -PassThru -Wait
            Check ($job.ExitCode -eq 0) 'All-users installation must succeed when already elevated.'
            $machineKey = 'HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall\' + $identity
            Check ((Get-ItemProperty $machineKey).InstallLocation -eq $machine) 'All-users registration must be in the machine hive.'
            Check ((Get-ItemProperty $machineKey).DisplayName -eq 'WaveDSP WVista (WinIPV and WinVMP)') 'All-users Installed apps name must be WaveDSP WVista (WinIPV and WinVMP).'
            $commonLink = Join-Path ([Environment]::GetFolderPath('CommonDesktopDirectory')) ($prefix + ' - WinVMP.lnk')
            Check ((Test-Path $commonLink) -and [WVistaReleaseWindow]::ReadShortcut($commonLink).Target -eq (Join-Path $machine 'WVista\winvmp.exe')) 'All-users desktop shortcut must preserve Unicode paths.'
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
        if (-not $process.HasExited) { $process.Kill() }
        $process.Dispose()
    }
}
Remove-Item -LiteralPath $test -Recurse -Force
