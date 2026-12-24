param(
    [ValidateSet('x64', 'ARM64')]
    [string]$Architecture = 'x64'
)
# Provides libmpv, the Vulkan loader and ImageMagick in the git-ignored native folder
# (native\arm64 for -Architecture ARM64). LunarG publishes no ARM64 Vulkan runtime, so
# the ARM64 vulkan-1.dll is built from the Khronos source with CMake, MSVC and Python.
# Each archive comes from the download cache, the WAVEDSP_DEPS_MIRROR folder or its
# pinned URL (all checked against the SHA-256 in native-dependencies.json). If a pinned
# archive has disappeared upstream, the newest version is used with a warning, and if
# nothing works the script stops with an error saying what to do (download-helper.ps1).
# A stamp file skips the unpacking when native already holds the same archives.
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$lockFile = Join-Path $PSScriptRoot 'native-dependencies.json'
# A replacement mpv build is described by its upstream mpv commit (the tag's suffix); the
# provider's build-recipe, workflow-run and FFmpeg pointers can't be derived, so drop them.
$mpvPinFields = { param($v) [ordered]@{ source = "https://github.com/mpv-player/mpv/tree/$($v -replace '.*-', '')"; buildSource = $null; buildLog = $null; ffmpegSource = $null } }
$lock = Get-Content -LiteralPath $lockFile -Raw | ConvertFrom-Json
$native = Join-Path $PSScriptRoot $(if ($Architecture -eq 'x64') { 'native' } else { 'native\arm64' })
$cache = Join-Path $PSScriptRoot 'artifacts\downloads'
. (Join-Path $PSScriptRoot 'download-helper.ps1')

if ($Architecture -eq 'x64') {
    $mpv = Get-Dependency -Name 'mpv' -Entry $lock.mpv -LockFile $lockFile -PinFields $mpvPinFields -Cache $cache -FileName { param($v) "libmpv-$v-lgpl.7z" } -Latest {
        Get-GitHubReleaseAsset 'zhongfly/mpv-winbuild' '^mpv-dev-lgpl-x86_64-\d{8}-git-[0-9a-f]+\.7z$'
    }
    $vulkan = Get-Dependency -Name 'vulkanLoader' -Entry $lock.vulkanLoader -LockFile $lockFile -Cache $cache -FileName { param($v) "VulkanRT-X64-$v-Components.zip" } -Latest {
        # The newest SDK version sometimes ships without a runtime zip, so a few are offered.
        $versions = Invoke-RestMethod 'https://vulkan.lunarg.com/sdk/versions/windows.json' -UseBasicParsing -TimeoutSec 60
        $versions | Select-Object -First 4 | ForEach-Object {
            [pscustomobject]@{ Version = $_; Url = "https://sdk.lunarg.com/sdk/download/$_/windows/VulkanRT-X64-$_-Components.zip" }
        }
    }
    $vulkanParts = @($vulkan)
    $magickSetup = Get-Dependency -Name 'imageMagick' -Entry $lock.imageMagick -LockFile $lockFile -Cache $cache -TimeoutSec 300 -FileName { param($v) "ImageMagick-$v-Q16-HDRI-x64-dll.exe" } -Latest {
        Get-GitHubReleaseAsset 'ImageMagick/ImageMagick' '^ImageMagick-[\d.]+-\d+-Q16-HDRI-x64-dll\.exe$'
    }
} else {
    $mpv = Get-Dependency -Name 'mpvArm64' -Entry $lock.mpvArm64 -LockFile $lockFile -PinFields $mpvPinFields -Cache $cache -FileName { param($v) "libmpv-$v-lgpl-aarch64.7z" } -Latest {
        Get-GitHubReleaseAsset 'zhongfly/mpv-winbuild' '^mpv-dev-lgpl-aarch64-\d{8}-git-[0-9a-f]+\.7z$'
    }
    # The loader and the headers it is compiled against must be the same version, so neither falls back to a newer one.
    $vulkan = Get-Dependency -Name 'vulkanLoaderSource' -Entry $lock.vulkanLoaderSource -LockFile $lockFile -Cache $cache -FileName { param($v) "Vulkan-Loader-$v.tar.gz" }
    $vulkanHeaders = Get-Dependency -Name 'vulkanHeadersSource' -Entry $lock.vulkanHeadersSource -LockFile $lockFile -Cache $cache -FileName { param($v) "Vulkan-Headers-$v.tar.gz" }
    $vulkanParts = @($vulkan, $vulkanHeaders)
    $magickSetup = Get-Dependency -Name 'imageMagickArm64' -Entry $lock.imageMagickArm64 -LockFile $lockFile -Cache $cache -TimeoutSec 300 -FileName { param($v) "ImageMagick-$v-Q16-HDRI-arm64-dll.exe" } -Latest {
        Get-GitHubReleaseAsset 'ImageMagick/ImageMagick' '^ImageMagick-[\d.]+-\d+-Q16-HDRI-arm64-dll\.exe$'
    }
}
$inno = Get-Dependency -Name 'innoextract' -Entry $lock.innoextract -LockFile $lockFile -Cache $cache -FileName { param($v) "innoextract-$v-windows.zip" } -Latest {
    Get-GitHubReleaseAsset 'dscharrer/innoextract' '^innoextract-[\d.]+-windows\.zip$'
}

$stampText = ((@($mpv) + $vulkanParts + @($magickSetup, $inno) | ForEach-Object { "$($_.Name) $($_.Version) $($_.Sha256)" }) -join '; ') + "; $Architecture"
$stamp = Join-Path $native 'dependency.stamp'
$required = @('libmpv-2.dll', 'include\mpv\client.h', 'vulkan-1.dll', 'imagemagick\include\MagickCore\MagickCore.h', 'imagemagick\lib\CORE_RL_MagickCore_.lib')
if ((Test-Path -LiteralPath $stamp) -and (Get-Content -LiteralPath $stamp -Raw).Trim() -eq $stampText -and
    -not ($required | Where-Object { -not (Test-Path -LiteralPath (Join-Path $native $_)) })) {
    Write-Output "libmpv $($mpv.Version) and ImageMagick $($magickSetup.Version) ($Architecture) are ready."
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
if ($Architecture -eq 'x64') {
    $zip = [IO.Compression.ZipFile]::OpenRead($vulkan.Path)
    try {
        $dll = $zip.Entries | Where-Object FullName -like '*/x64/vulkan-1.dll' | Select-Object -First 1
        $license = $zip.Entries | Where-Object FullName -like '*/VulkanRT-License.txt' | Select-Object -First 1
        if (-not $dll -or -not $license) { throw "The Vulkan runtime $($vulkan.Version) archive does not have x64/vulkan-1.dll and VulkanRT-License.txt." }
        [IO.Compression.ZipFileExtensions]::ExtractToFile($dll, (Join-Path $native 'vulkan-1.dll'), $true)
        [IO.Compression.ZipFileExtensions]::ExtractToFile($license, (Join-Path $PSScriptRoot 'licenses\VulkanRT-License.txt'), $true)
    }
    finally { $zip.Dispose() }
} else {
    . (Join-Path $PSScriptRoot 'vs-helper.ps1')
    $msvc = Find-Msvc ARM64
    if (-not $msvc) { throw 'Building the ARM64 Vulkan loader needs the MSVC ARM64 build tools (Microsoft.VisualStudio.Component.VC.Tools.ARM64).' }
    # The loader generates its assembly offsets with a Python script when cross-compiling.
    $python = Get-Command python -ErrorAction SilentlyContinue
    $py = Get-Command py -ErrorAction SilentlyContinue
    if (-not $python -and -not $py) {
        throw 'Building the ARM64 Vulkan loader needs Python 3 on PATH (https://www.python.org/).'
    }
    $pythonExtractCode = @'
import sys
import tarfile

archive, destination = sys.argv[1:3]
with tarfile.open(archive, "r:gz") as source:
    try:
        source.extractall(destination, filter="data")
    except (AttributeError, TypeError, tarfile.TarError):
        # Older Python lacks the data filter; 3.14's default is also data,
        # which can reject valid entries in archives from trusted build sources.
        try:
            source.extractall(destination, filter="fully_trusted")
        except (AttributeError, TypeError):
            source.extractall(destination)
'@
    # Run from a file, not python -c: Windows PowerShell 5.1 strips the double quotes from native arguments.
    function Invoke-PythonCode([string]$ScriptPath, [string]$Code, [string[]]$Arguments) {
        [IO.File]::WriteAllText($ScriptPath, $Code, [Text.UTF8Encoding]::new($false))
        if ($python) {
            & $python.Source $ScriptPath @Arguments
        } else {
            & $py.Source -3 $ScriptPath @Arguments
        }
    }
    $patchVulkanSourceCode = @'
import pathlib
import sys

loader_source = pathlib.Path(sys.argv[1])
cmake_lists = loader_source / "loader" / "CMakeLists.txt"
text = cmake_lists.read_text(encoding="utf-8")
old = '            target_compile_options(asm_offset PRIVATE "/Fa$<TARGET_FILE_DIR:asm_offset>/asm_offset.asm" /FA)'
new = '            target_compile_options(asm_offset PRIVATE "/Faasm_offset.asm" /FAcs)'
if old not in text:
    raise RuntimeError("Vulkan loader CMakeLists.txt assembly-listing pattern not found")
text = text.replace(old, new)
old = '                    "$<TARGET_FILE_DIR:asm_offset>/asm_offset.asm" "${LOADER_ASM_DIALECT}" "${CMAKE_C_COMPILER_ID}" "${SYSTEM_PROCESSOR}"'
new = '                    "${CMAKE_CURRENT_BINARY_DIR}/asm_offset.asm" "${LOADER_ASM_DIALECT}" "${CMAKE_C_COMPILER_ID}" "${SYSTEM_PROCESSOR}"'
if old not in text:
    raise RuntimeError("Vulkan loader CMakeLists.txt parser-input pattern not found")
cmake_lists.write_text(text.replace(old, new), encoding="utf-8")

parser = loader_source / "scripts" / "parse_asm_values.py"
text = parser.read_text(encoding="utf-8")
old = '''            if 'arm' in arch.lower():
                match = re.search('\\\\|'+ d + '\\\\| DCD[\\t ]*0x([0-9a-f]+)', asm_intermediate_file)
            else:
                match = re.search(d + " DD [ ]*([0-9a-f]+)H", asm_intermediate_file)'''
new = '''            if arch.lower() in ["aarch64", "arm64"]:
                symbol_match = re.search(r'\\\\|([^|]+)\\\\|[\\t ]+DCB[\\t ]+"' + re.escape(d) + r'"', asm_intermediate_file)
                if symbol_match:
                    symbol = symbol_match.group(1)
                    reference_match = re.search(r'adrp[\\t ]+\\w+,[\\t ]*\\\\|' + re.escape(symbol) + r'\\\\|', asm_intermediate_file[symbol_match.end():])
                    if reference_match:
                        value_start = symbol_match.end() + reference_match.end()
                        next_reference = re.search(r'adrp[\\t ]+\\w+,', asm_intermediate_file[value_start:])
                        value_end = value_start + next_reference.start() if next_reference else len(asm_intermediate_file)
                        value_segment = asm_intermediate_file[value_start:value_end]
                        match = re.search(r'\\bmov(?:z)?[\\t ]+\\w+,[\\t ]*#(-?(?:0x)?[0-9A-Fa-f]+)', value_segment)
            elif 'arm' in arch.lower():
                match = re.search('\\\\|'+ d + '\\\\| DCD[\\t ]*0x([0-9a-f]+)', asm_intermediate_file)
            else:
                match = re.search(d + " DD [ ]*([0-9a-f]+)H", asm_intermediate_file)'''
if old not in text:
    raise RuntimeError("Vulkan offset parser ARM pattern not found")
text = text.replace(old, new)
old = '''                value = str(int(match.group(1), 16))'''
new = '''                token = match.group(1)
                if token.lower().startswith("0x"):
                    value = str(int(token, 16))
                elif arch.lower() in ["aarch64", "arm64"] and token.isdigit():
                    value = str(int(token, 10))
                elif arch.lower() in ["aarch64", "arm64"] and re.fullmatch(r'-?[0-9]+', token):
                    value = str(int(token, 10))
                else:
                    value = str(int(token, 16))'''
if old not in text:
    raise RuntimeError("Vulkan offset parser value conversion not found")
text = text.replace(old, new, 1)
text = text.replace("        if len(match.groups()) > 0:", "        if match and len(match.groups()) > 0:", 1)
compiler_start = text.index('        if compiler == "MSVC":')
posix_start = text.index('        elif compiler in POSIX_COMPILERS:', compiler_start)
compiler_block = '''        if compiler == "MSVC":
            if d == "VULKAN_LOADER_ERROR_BIT":
                continue
            if arch.lower() in ["aarch64", "arm64"]:
                symbol_match = re.search(r'[|]([^|]+)[|][\\t ]+DCB[\\t ]+"' + re.escape(d) + r'"', asm_intermediate_file)
                if symbol_match:
                    symbol = symbol_match.group(1)
                    reference_match = re.search(r'adrp[\\t ]+\\w+,[\\t ]*[|]' + re.escape(symbol) + r'[|]', asm_intermediate_file[symbol_match.end():])
                    if reference_match:
                        value_start = symbol_match.end() + reference_match.end()
                        next_reference = re.search(r'adrp[\\t ]+\\w+,', asm_intermediate_file[value_start:])
                        value_end = value_start + next_reference.start() if next_reference else len(asm_intermediate_file)
                        value_segment = asm_intermediate_file[value_start:value_end]
                        match = re.search(r'\\bmov(?:z)?[\\t ]+\\w+,[\\t ]*#(-?(?:0x)?[0-9A-Fa-f]+)', value_segment)
            elif 'arm' in arch.lower():
                match = re.search(r'[|]' + d + r'[|] DCD[\\t ]*0x([0-9a-f]+)', asm_intermediate_file)
            else:
                match = re.search(d + " DD [ ]*([0-9a-f]+)H", asm_intermediate_file)
'''
text = text[:compiler_start] + compiler_block + text[posix_start:]
parser.write_text(text, encoding="utf-8")
'@
    $stage = Join-Path $PSScriptRoot "artifacts\vulkan-arm64-$([guid]::NewGuid().ToString('N'))"
    try {
        [IO.Directory]::CreateDirectory($stage) | Out-Null
        foreach ($archive in @($vulkan, $vulkanHeaders)) {
            Invoke-PythonCode (Join-Path $stage 'extract_archive.py') $pythonExtractCode @($archive.Path, $stage)
            if ($LASTEXITCODE -ne 0) { throw "Unpacking $($archive.Path) failed." }
        }
        $loaderSource = Join-Path $stage "Vulkan-Loader-$($vulkan.Version)"
        $headersSource = Join-Path $stage "Vulkan-Headers-$($vulkanHeaders.Version)"
        $headers = Join-Path $stage 'headers'
        Invoke-PythonCode (Join-Path $stage 'patch_vulkan_source.py') $patchVulkanSourceCode @($loaderSource)
        if ($LASTEXITCODE -ne 0) { throw 'Patching the Vulkan ARM64 source build failed.' }
        Invoke-WithMsvc $msvc {
            Push-Location $stage
            try {
                Write-Host "Building the Vulkan loader $($vulkan.Version) for ARM64 (MSVC $msvc)..."
                & $cmake -S $headersSource -B (Join-Path $stage 'headers-build') -G $generator -A x64 "-DCMAKE_GENERATOR_INSTANCE=$vs" | Out-Null
                if ($LASTEXITCODE -ne 0) { throw 'Vulkan-Headers configuration failed.' }
                & $cmake --install (Join-Path $stage 'headers-build') --prefix $headers | Out-Null
                if ($LASTEXITCODE -ne 0) { throw 'Vulkan-Headers installation failed.' }
                # CMAKE_SYSTEM_PROCESSOR marks the build as cross-compiled, so the loader does not try to run its ARM64 helper here.
                $loaderBuild = Join-Path $stage 'loader-build'
                & $cmake -S $loaderSource -B $loaderBuild -G $generator -A ARM64 -T "host=x64" "-DCMAKE_GENERATOR_INSTANCE=$vs" -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_SYSTEM_PROCESSOR=ARM64 `
                    "-DCMAKE_PREFIX_PATH=$headers" -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded -DBUILD_TESTS=OFF -DUPDATE_DEPS=OFF
                if ($LASTEXITCODE -ne 0) { throw 'Vulkan loader configuration failed.' }
                & $cmake --build $loaderBuild --config Release --target vulkan
                if ($LASTEXITCODE -ne 0) { throw 'Vulkan loader build failed.' }
                Copy-Item -LiteralPath (Join-Path $loaderBuild 'loader\Release\vulkan-1.dll') -Destination $native -Force
            } finally {
                Pop-Location
            }
        }
        $licenseSource = Join-Path $loaderSource 'LICENSE.txt'
        $licenseDestination = Join-Path $PSScriptRoot 'licenses\Vulkan-Loader-LICENSE.txt'
        $licenseText = [IO.File]::ReadAllText($licenseSource).Replace("`r`n", "`n").Replace("`r", "`n").Replace("`n", "`r`n")
        [IO.File]::WriteAllText($licenseDestination, $licenseText, [Text.UTF8Encoding]::new($false))
    }
    catch {
        throw "Building the ARM64 Vulkan loader $($vulkan.Version) failed: $($_.Exception.Message)"
    }
    finally {
        if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Recurse -Force }
    }
}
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
    # vcruntime140_1.dll exists only for x64 (the arm64 setup carries an unused x64 copy).
    $runtimes = @('vcruntime140.dll', 'vcruntime140_1.dll', 'msvcp140.dll', 'msvcp140_atomic_wait.dll', 'vcomp140.dll')
    if ($Architecture -ne 'x64') { $runtimes = $runtimes -ne 'vcruntime140_1.dll' }
    foreach ($name in $runtimes) {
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
$note = if ($mpv.Pinned -and -not ($vulkanParts | Where-Object { -not $_.Pinned }) -and $magickSetup.Pinned -and $inno.Pinned) { 'Verified' } else { 'Prepared (not all pinned, see the warnings above)' }
Write-Output "$note LGPL libmpv $($mpv.Version), Vulkan loader $($vulkan.Version) and ImageMagick $($magickSetup.Version) ($Architecture) are ready."
