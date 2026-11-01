param()
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$target = Join-Path (Split-Path $PSScriptRoot -Parent) 'artifacts\test-media'
[IO.Directory]::CreateDirectory($target) | Out-Null
foreach ($item in (Get-Content -LiteralPath (Join-Path $PSScriptRoot 'media.json') -Raw | ConvertFrom-Json)) {
    $path = Join-Path $target $item.name
    if (-not (Test-Path -LiteralPath $path)) { Invoke-WebRequest $item.url -OutFile $path -TimeoutSec 120 }
    if ((Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -ne $item.sha256) {
        throw "Test image hash mismatch: $path"
    }
}
Write-Output 'Verified external HEIC test images; these are never included in the application.'
