param(
    [string]$BuildDir = "build",
    [string]$DistDir = "dist"
)

$ErrorActionPreference = "Stop"

$repoRoot = Split-Path -Parent $PSScriptRoot
Push-Location $repoRoot
try {
    $versionHeader = Get-Content -Path "src\version.h" -Raw
    if ($versionHeader -notmatch '#define\s+APP_VERSION\s+"([^"]+)"') {
        throw "Could not read APP_VERSION from src\version.h"
    }
    $version = $Matches[1]
    Write-Host "Building ScreenResy $version..."

    cmake -S . -B $BuildDir -A x64
    if ($LASTEXITCODE -ne 0) { throw "CMake configure failed." }

    cmake --build $BuildDir --config Release
    if ($LASTEXITCODE -ne 0) { throw "CMake build failed." }

    ctest --test-dir $BuildDir -C Release --output-on-failure
    if ($LASTEXITCODE -ne 0) { throw "Unit tests failed." }

    $releaseExe = Join-Path $BuildDir "Release\ScreenResy.exe"
    if (-not (Test-Path $releaseExe)) {
        throw "Missing built executable: $releaseExe"
    }

    if (Test-Path $DistDir) {
        Remove-Item -Path $DistDir -Recurse -Force
    }
    New-Item -ItemType Directory -Path $DistDir | Out-Null

    # Portable standalone exe
    $portableExe = Join-Path $DistDir "ScreenResy.exe"
    Copy-Item -Path $releaseExe -Destination $portableExe

    # Portable zip archive
    $portableZip = Join-Path $DistDir "ScreenResy-$version-win-x64.zip"
    Compress-Archive -Path $portableExe, "README.md", "LICENSE" -DestinationPath $portableZip -CompressionLevel Optimal

    # Windows installer via Inno Setup 6
    $iscc = @(
        (Get-Command iscc.exe -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source),
        "C:\Program Files (x86)\Inno Setup 6\ISCC.exe",
        "C:\Program Files\Inno Setup 6\ISCC.exe"
    ) | Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1

    if (-not $iscc) {
        throw "Inno Setup 6 (ISCC.exe) was not found."
    }

    & $iscc "/DAppVersion=$version" "/DBuildDir=$(Resolve-Path (Join-Path $BuildDir 'Release'))" "/DOutputDir=$(Resolve-Path $DistDir)" "installer\ScreenResy.iss"
    if ($LASTEXITCODE -ne 0) { throw "Inno Setup build failed." }

    Write-Host ""
    Write-Host "Release artifacts in ${DistDir}:"
    Get-ChildItem -Path $DistDir -File | Sort-Object Name | ForEach-Object {
        $hash = (Get-FileHash -Path $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
        $sizeKb = [Math]::Round($_.Length / 1KB, 1)
        Write-Host ("  {0,-32} {1,8} KB   {2}" -f $_.Name, $sizeKb, $hash)
    }
}
finally {
    Pop-Location
}
