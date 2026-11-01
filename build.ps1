param(
    [switch]$Test,
    [switch]$Publish
)
$ErrorActionPreference = 'Stop'
& (Join-Path $PSScriptRoot 'get-dependencies.ps1')
if ($Test) { & (Join-Path $PSScriptRoot 'tests\get-media.ps1') }
& dotnet build (Join-Path $PSScriptRoot 'WVista.sln') -c Release --nologo -v minimal
if ($LASTEXITCODE -ne 0) { throw 'WVista build failed.' }
if ($Test) {
    & dotnet run --project (Join-Path $PSScriptRoot 'tests\WVista.Tests\WVista.Tests.csproj') -c Release --no-build
    if ($LASTEXITCODE -ne 0) { throw 'WVista regression tests failed.' }
}
if ($Publish) {
    $published = Join-Path $PSScriptRoot ('artifacts\publish-' + [guid]::NewGuid().ToString('N'))
    try {
        & dotnet publish (Join-Path $PSScriptRoot 'src\WVista\WVista.csproj') -c Release -r win-x64 --self-contained false `
            -p:DebugType=None -p:DebugSymbols=false -o $published --nologo -v minimal
        if ($LASTEXITCODE -ne 0) { throw 'WVista publish failed.' }
        Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'src\WVista\wvista.ico') -Destination (Join-Path $published 'wvista.ico')
        $config = Get-Content (Join-Path $published 'wvista.runtimeconfig.json') -Raw | ConvertFrom-Json
        $frameworks = @($config.runtimeOptions.frameworks)
        if ($config.runtimeOptions.includedFrameworks -or
            @($frameworks | Where-Object { $_.name -eq 'Microsoft.WindowsDesktop.App' -and $_.version -match '^10\.0\.' }).Count -ne 1) {
            throw 'Published WVista must use the shared .NET 10 Windows Desktop runtime.'
        }
        foreach ($name in @('wvista.exe','wvista.dll','libmpv-2.dll','vulkan-1.dll','Magick.Native-Q16-HDRI-x64.dll')) {
            if (-not (Test-Path -LiteralPath (Join-Path $published $name))) { throw "Publish is incomplete: $name" }
        }
        foreach ($name in @('coreclr.dll','hostfxr.dll','hostpolicy.dll')) {
            if (Test-Path -LiteralPath (Join-Path $published $name)) { throw "Publish unexpectedly bundles the runtime: $name" }
        }
        $destination = Join-Path $PSScriptRoot 'bin'
        # A stale app-local hostfxr.dll from an older self-contained publish would make the app ignore the shared runtime.
        if (Test-Path -LiteralPath $destination) { Remove-Item -LiteralPath $destination -Recurse -Force }
        [IO.Directory]::CreateDirectory($destination) | Out-Null
        Get-ChildItem -LiteralPath $published | ForEach-Object {
            Copy-Item -LiteralPath $_.FullName -Destination $destination -Recurse -Force
        }
        Write-Output "WVista (requires the .NET 10 Desktop Runtime): $(Join-Path $PSScriptRoot 'bin\wvista.exe')"
    }
    finally {
        if (Test-Path -LiteralPath $published) { Remove-Item -LiteralPath $published -Recurse -Force }
    }
}
