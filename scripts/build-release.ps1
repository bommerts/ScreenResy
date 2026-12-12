param(
    [string]$BuildDir = "build",
    [string]$DistDir = "dist"
)

$ErrorActionPreference = "Stop"

$repoRoot = Split-Path -Parent $PSScriptRoot
Push-Location $repoRoot
try {
    # Never empty a user-supplied directory. Restrict output to ordinary directories
    # below the repository and replace only the three named files for this release.
    if ([string]::IsNullOrWhiteSpace($DistDir) -or [WildcardPattern]::ContainsWildcardCharacters($DistDir)) {
        throw "Invalid release directory."
    }
    $DistDir = [IO.Path]::GetFullPath($ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($DistDir))
    $prefix = $repoRoot.TrimEnd('\') + '\'
    if ($DistDir.TrimEnd('\') -eq $repoRoot -or
        -not $DistDir.StartsWith($prefix, [StringComparison]::OrdinalIgnoreCase) -or
        $DistDir.Substring($prefix.Length) -match '^(\.git|src|installer|scripts|tests|docs)(\\|$)') {
        throw "Choose a release directory inside the repository, outside source folders."
    }
    for ($dir = [IO.DirectoryInfo]$DistDir; $dir.FullName.TrimEnd('\') -ne $repoRoot; $dir = $dir.Parent) {
        if ($dir.Exists -and ($dir.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw "Release directories cannot be links or junctions."
        }
    }
    $versionHeader = Get-Content -Path "src\version.h" -Raw
    if ($versionHeader -notmatch '#define\s+APP_VERSION\s+"([^"]+)"') {
        throw "Could not read APP_VERSION from src\version.h"
    }
    $version = $Matches[1]
    Write-Host "Building ScreenResy $version..."

    cmake -S . -B $BuildDir -A x64 -DBUILD_TESTING=ON
    if ($LASTEXITCODE -ne 0) { throw "CMake configure failed." }

    cmake --build $BuildDir --config Release
    if ($LASTEXITCODE -ne 0) { throw "CMake build failed." }

    ctest --test-dir $BuildDir -C Release --output-on-failure --no-tests=error
    if ($LASTEXITCODE -ne 0) { throw "Unit tests failed." }

    $releaseExe = Join-Path $BuildDir "Release\ScreenResy.exe"
    if (-not (Test-Path -LiteralPath $releaseExe -PathType Leaf)) {
        throw "Missing built executable: $releaseExe"
    }

    # Windows installer via Inno Setup 6
    $iscc = @(
        (Get-Command iscc.exe -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source),
        "C:\Program Files (x86)\Inno Setup 6\ISCC.exe",
        "C:\Program Files\Inno Setup 6\ISCC.exe"
    ) | Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1

    if (-not $iscc) {
        throw "Inno Setup 6 (ISCC.exe) was not found."
    }

    $zipName = "ScreenResy-$version-win-x64.zip"
    $setupName = "ScreenResy-$version-Setup.exe"
    $artifacts = @("ScreenResy.exe", $zipName, $setupName)
    foreach ($name in $artifacts) {
        $file = Get-Item -LiteralPath (Join-Path $DistDir $name) -Force -ErrorAction SilentlyContinue
        if ($file -and ($file.PSIsContainer -or ($file.Attributes -band [IO.FileAttributes]::ReparsePoint))) {
            throw "Unsafe output file: $name"
        }
    }

    $release = (Get-Item -LiteralPath $releaseExe).DirectoryName
    if ($DistDir.TrimEnd('\') -eq $release) { throw "Release output must be separate from the build." }
    $stage = Join-Path $release ([IO.Path]::GetRandomFileName())
    New-Item -ItemType Directory -Path $stage | Out-Null
    try {
        Compress-Archive -LiteralPath $releaseExe, "README.md", "LICENSE" -DestinationPath (Join-Path $stage $zipName) -CompressionLevel Optimal
        & $iscc "/DAppVersion=$version" "/DBuildDir=$release" "/DOutputDir=$stage" "installer\ScreenResy.iss"
        if ($LASTEXITCODE -ne 0) { throw "Inno Setup build failed." }

        # Publish only after all three files have been built successfully.
        Copy-Item -LiteralPath $releaseExe -Destination $stage
        [IO.Directory]::CreateDirectory($DistDir) | Out-Null
        foreach ($name in $artifacts) {
            Move-Item -LiteralPath (Join-Path $stage $name) -Destination (Join-Path $DistDir $name) -Force
        }
    }
    finally {
        foreach ($name in $artifacts) {
            Remove-Item -LiteralPath (Join-Path $stage $name) -Force -ErrorAction SilentlyContinue
        }
        [IO.Directory]::Delete($stage)
    }

    Write-Host ""
    Write-Host "Release artifacts in ${DistDir}:"
    $artifacts | ForEach-Object { Get-Item -LiteralPath (Join-Path $DistDir $_) } | ForEach-Object {
        $hash = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
        $sizeKb = [Math]::Round($_.Length / 1KB, 1)
        Write-Host ("  {0,-32} {1,8} KB   {2}" -f $_.Name, $sizeKb, $hash)
    }
}
finally {
    Pop-Location
}
