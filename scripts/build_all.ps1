param(
    [string]$Clang = "C:\msys64\mingw64\bin\clang.exe",
    [string]$Bash = "C:\msys64\usr\bin\bash.exe",
    [string]$Python = "",
    [string]$Z63PatchDir = "",
    [string]$EgPath = ""
)

$ErrorActionPreference = "Stop"
$Repo = Split-Path -Parent $PSScriptRoot

if (-not (Test-Path $Clang)) { throw "clang not found: $Clang" }
if (-not (Test-Path $Bash))  { throw "bash not found: $Bash" }

if (-not $Python) {
    $pyCmd = Get-Command python -ErrorAction SilentlyContinue
    if ($pyCmd) { $Python = $pyCmd.Source }
    elseif (Test-Path "$env:LOCALAPPDATA\Programs\Python\Python312\python.exe") {
        $Python = "$env:LOCALAPPDATA\Programs\Python\Python312\python.exe"
    }
}

$OutC201Bin   = Join-Path $Repo "out\nloader_c201\Z63P201.BIN"
$LayoutHeader = Join-Path $Repo "core\z63patch_c201\z63patch_c201_layout.h"

if (-not $Z63PatchDir) { $Z63PatchDir = $env:Z63PATCH_DIR }
if (-not $EgPath)      { $EgPath      = $env:Z63_STOCK_EG_201 }

Write-Host "=== 1. Generating / Verifying Rebased C2.01 z63patch Payload ==="
if ($Z63PatchDir -or $EgPath) {
    if (-not $Python -or -not $Z63PatchDir -or -not $EgPath) {
        throw "Payload generation requires Python, -Z63PatchDir and -EgPath"
    }
    if (-not (Test-Path -LiteralPath $Z63PatchDir -PathType Container) -or -not (Test-Path -LiteralPath $EgPath -PathType Leaf)) {
        throw "Payload inputs must be an existing z63patch directory and an unpacked stock EG file"
    }
    & $Python (Join-Path $Repo "tools\build_z63patch_payload.py") `
        --z63patch-dir $Z63PatchDir --eg $EgPath --cc $Clang `
        --out-bin $OutC201Bin --out-header $LayoutHeader
    if ($LASTEXITCODE -ne 0) { throw "build_z63patch_payload failed" }
} else {
    Write-Host "  (Skipping payload rebuild: Z63PATCH_DIR / Z63_STOCK_EG_201 not set; checking existing files)"
    if (-not (Test-Path $LayoutHeader)) { throw "missing $LayoutHeader" }
    if (-not (Test-Path $OutC201Bin))   { throw "missing $OutC201Bin; supply -Z63PatchDir and -EgPath to generate it" }
}

Write-Host "=== 2. Running Host Unit Tests (C2.01) ==="
$TestDir = Join-Path $env:TEMP ("z63ultra_tests_" + [System.Guid]::NewGuid().ToString("N").Substring(0, 8))
New-Item -ItemType Directory -Path $TestDir -Force | Out-Null

try {
    $CFlags = @("-Wall", "-Wextra", "-Werror", "-O2", "-I", (Join-Path $Repo "include"))

    & $Clang @CFlags (Join-Path $Repo "tests\test_gcsv.c") (Join-Path $Repo "core\gyro_gcsv\gcsv.c") -o (Join-Path $TestDir "test_gcsv.exe")
    if ($LASTEXITCODE -ne 0) { throw "compile test_gcsv failed" }
    & (Join-Path $TestDir "test_gcsv.exe")
    if ($LASTEXITCODE -ne 0) { throw "test_gcsv failed" }

    $NLoaderSdk = Join-Path (Split-Path $Repo -Parent) "NLoader\sdk"
    if (Test-Path (Join-Path $NLoaderSdk "nlr.h")) {
        $GyroBgFlags = $CFlags + @(
            "-I", $NLoaderSdk,
            "-I", (Join-Path $Repo "core\gyro_gcsv"),
            "-I", (Join-Path $Repo "core\z63patch_c201"),
            "-I", (Join-Path $Repo "adapters\nloader")
        )
        & $Clang @GyroBgFlags (Join-Path $Repo "tests\test_gyro_bg.c") `
            (Join-Path $Repo "adapters\nloader\nlr_gyro_bg.c") `
            (Join-Path $Repo "core\gyro_gcsv\gcsv.c") `
            -o (Join-Path $TestDir "test_gyro_bg.exe")
        if ($LASTEXITCODE -ne 0) { throw "compile test_gyro_bg failed" }
        & (Join-Path $TestDir "test_gyro_bg.exe")
        if ($LASTEXITCODE -ne 0) { throw "test_gyro_bg failed" }
    }

    & $Clang @CFlags (Join-Path $Repo "tests\test_z63patch_c201.c") (Join-Path $Repo "core\z63patch_c201\z63patch_c201.c") -o (Join-Path $TestDir "test_z63patch_c201.exe")
    if ($LASTEXITCODE -ne 0) { throw "compile test_z63patch_c201 failed" }
    & (Join-Path $TestDir "test_z63patch_c201.exe") $OutC201Bin
    if ($LASTEXITCODE -ne 0) { throw "test_z63patch_c201 failed" }

    & $Clang @CFlags (Join-Path $Repo "tests\test_tier2_modules.c") `
        (Join-Path $Repo "core\r3d_ne\r3d_ne.c") `
        (Join-Path $Repo "core\h265_log3g10\h265_log3g10.c") `
        (Join-Path $Repo "core\nraw_codec_tiers\nraw_codec_tiers.c") `
        -o (Join-Path $TestDir "test_tier2_modules.exe")
    if ($LASTEXITCODE -ne 0) { throw "compile test_tier2_modules failed" }
    & (Join-Path $TestDir "test_tier2_modules.exe")
    if ($LASTEXITCODE -ne 0) { throw "test_tier2_modules failed" }

    & $Clang @CFlags (Join-Path $Repo "tests\test_p1_modules.c") `
        (Join-Path $Repo "core\peaking_unlock\peaking_unlock.c") `
        (Join-Path $Repo "core\quality_unlock\quality_unlock.c") `
        (Join-Path $Repo "core\nraw_crop\nraw_crop.c") `
        (Join-Path $Repo "core\nraw_codec_tiers\nraw_codec_tiers.c") `
        (Join-Path $Repo "core\osd_overlay\osd_overlay.c") `
        (Join-Path $Repo "core\shooting_presets\shooting_presets.c") `
        -o (Join-Path $TestDir "test_p1_modules.exe")
    if ($LASTEXITCODE -ne 0) { throw "compile test_p1_modules failed" }
    & (Join-Path $TestDir "test_p1_modules.exe")
    if ($LASTEXITCODE -ne 0) { throw "test_p1_modules failed" }

    & $Clang @CFlags "-I" (Join-Path $Repo "core\ipu_models") (Join-Path $Repo "tests\test_ipu_models.c") `
        (Join-Path $Repo "core\ipu_models\ipu_models.c") `
        -o (Join-Path $TestDir "test_ipu_models.exe")
    if ($LASTEXITCODE -ne 0) { throw "compile test_ipu_models failed" }
    & (Join-Path $TestDir "test_ipu_models.exe")
    if ($LASTEXITCODE -ne 0) { throw "test_ipu_models failed" }
} finally {
    if (Test-Path $TestDir) {
        Get-ChildItem -LiteralPath $TestDir -File | ForEach-Object { Remove-Item -LiteralPath $_.FullName -Force }
        Remove-Item -LiteralPath $TestDir
    }
}

Write-Host "=== 3. Building NLB Packages (C2.01: Z63ULTRA + Z63PAUTO) ==="
$RepoUnix = $Repo -replace '\\', '/'
$RepoUnix = [regex]::Replace($RepoUnix, '^([A-Za-z]):', { param($m) '/' + $m.Groups[1].Value.ToLower() })

& $Bash -lc "export PATH=/mingw64/bin:/usr/bin:`$PATH; '$RepoUnix/adapters/nloader/build.sh'"
if ($LASTEXITCODE -ne 0) { throw "build C2.01 NLB failed" }

Write-Host "=== 4. Verifying NLB Headers, Manifests & Payload Container ==="
$Checks = @(
    @{ Path = "out\nloader_c201\Z63ULTRA.NLB"; Manifest = "out\nloader_c201\MANIFEST"; Id = "z63ultra"; Model = "z6iii/2.01" },
    @{ Path = "out\nloader_c201\Z63PAUTO.NLB"; Manifest = "out\nloader_c201\MANIFEST"; Id = "z63pauto"; Model = "z6iii/2.01" }
)

foreach ($c in $Checks) {
    $nlbPath = Join-Path $Repo $c.Path
    $manPath = Join-Path $Repo $c.Manifest
    if (-not (Test-Path $nlbPath)) { throw "missing $nlbPath" }
    if (-not (Test-Path $manPath)) { throw "missing $manPath" }

    $bytes = [System.IO.File]::ReadAllBytes($nlbPath)
    if ($bytes.Length -lt 0x40) { throw "NLB too small: $nlbPath" }
    $magic = [System.Text.Encoding]::ASCII.GetString($bytes, 0, 4)
    if ($magic -ne "NPLD") { throw "Bad NLB magic in $nlbPath`: $magic" }
    $hdrVer = [BitConverter]::ToUInt16($bytes, 0x04)
    $hdrSz  = [BitConverter]::ToUInt16($bytes, 0x06)
    $imgSz  = [BitConverter]::ToUInt32($bytes, 0x0C)
    $bssSz  = [BitConverter]::ToUInt32($bytes, 0x10)
    $abi    = [BitConverter]::ToUInt32($bytes, 0x18)
    $relSz  = [BitConverter]::ToUInt32($bytes, 0x24)
    $metaSz = if ($hdrVer -ge 3) { [BitConverter]::ToUInt32($bytes, 0x28) } else { 0 }
    $dataSz = $bytes.Length - $hdrSz - $metaSz - $relSz - $imgSz
    if ($dataSz -lt 0) { throw "Malformed NPLD layout in $nlbPath" }
    if ($abi -ne 5) {
        throw "Expected abi_version=5 in $nlbPath, got $abi"
    }
    if ($c.Id -eq "z63pauto") {
        if ($bssSz -ne 0 -or $dataSz -ne 0 -or $relSz -ne 0) {
            throw "z63pauto resource_extension must have zero .data/.bss/relocs: bss=$bssSz data=$dataSz reloc=$relSz"
        }
    }

    $manLine = (Get-Content $manPath | Where-Object { $_ -and -not $_.StartsWith("#") -and $_ -match "^$([regex]::Escape($c.Id))\s*\|" } | Select-Object -First 1)
    if (-not $manLine) { throw "Missing $($c.Id) entry in manifest: $manPath" }
    if ($manLine -notmatch "\|\s*5\s*\|\s*$([regex]::Escape($c.Model))\s*$") {
        throw "Manifest mismatch in $manPath`: $manLine (expected min_abi=5, model=$($c.Model))"
    }
    Write-Host ("OK: {0} ({1} B, v{2}, abi={3}, data={4}, bss={5}, reloc={6}) | {7}" -f $c.Path, $bytes.Length, $hdrVer, $abi, $dataSz, $bssSz, $relSz, $manLine)
}

Write-Host ("OK: Z63P201.BIN ({0} B)" -f (Get-Item $OutC201Bin).Length)
Write-Host "ALL TESTS AND BUILDS PASSED."
