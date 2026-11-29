# build_3ds.ps1 - build Doom 64 Multiplayer for 3DS from source (developers; players use the builder from the
# Releases page instead, which needs none of this).
#   powershell -ExecutionPolicy Bypass -File scripts\build_3ds.ps1 [-Clean] [-NoCia] [-Jobs 12] [-Dev | -TestHooks]
#
# Needs:
#   - devkitPro with the 3ds-dev package (devkitARM, libctru, citro3d, 3dstools): https://devkitpro.org
#   - Python 3 with Pillow (banner/icon generation)
#   - data\DOOM64.WAD/WMD/WSD/WDD made from your own ROM: python tools\make_data.py "<Doom 64 (USA).z64>" data
#   - for the .cia only: makerom (github.com/3DSGuy/Project_CTR) and bannertool (github.com/Steveice10/bannertool),
#     on PATH or in tools\3ds\bin\
# Outputs in dist\ (git-ignored; they contain your game data, so do not share them):
#   Doom64MP.3dsx (Homebrew Launcher), Doom64MP.cia (install with FBI), Doom64MP-Slim.cia (no data inside: reads
#   sdmc:/3ds/doom64mp/data/), and build\3ds\d64mp.elf for crash reports.
# Release build by default. -Dev adds diagnostics (SHOT/REC touch buttons, a network log server, periodic statistics,
# SD-card test files); -TestHooks only the SD-card test files.
param(
    [switch]$Clean,
    [switch]$NoCia,
    [switch]$Dev,
    [switch]$TestHooks,
    [int]$Jobs = 12,
    [string]$DevkitProRoot = $(if ($env:DEVKITPRO_ROOT) { $env:DEVKITPRO_ROOT } else { 'C:\devkitPro' })
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
Push-Location $root
try {
    # Title id 0xD0064: a new CIA upgrades an installed one in place.
    $title = 'Doom 64 Multiplayer'; $productCode = 'CTR-H-D64M'; $uniqueId = '0xD0064'; $stem = 'Doom64MP'

    # ---- banner, icon and banner sound: generated, no game data (tools\3ds\make_public_art.py)
    $pk = Join-Path $root 'build\packaging'
    New-Item -ItemType Directory -Force $pk | Out-Null
    & python tools\3ds\make_public_art.py $pk
    if ($LASTEXITCODE) { throw 'banner/icon generation failed' }

    # ---- RomFS with the data (only for the full .3dsx/.cia)
    $romfs = Join-Path $root 'build\romfs'
    $haveData = $true
    foreach ($f in 'DOOM64.WAD', 'DOOM64.WMD', 'DOOM64.WSD', 'DOOM64.WDD') { if (-not (Test-Path "data\$f")) { $haveData = $false } }
    if ($haveData) {
        New-Item -ItemType Directory -Force "$romfs\data" | Out-Null
        Copy-Item data\DOOM64.* "$romfs\data\" -Force
    } else {
        Write-Host "no data\DOOM64.*: building only the Slim CIA and a data-free .3dsx (see tools\make_data.py)"
    }

    # ---- compile + link
    $full = [IO.Path]::GetFullPath($DevkitProRoot)
    $env:DEVKITPRO = '/' + $full.Substring(0, 1).ToLower() + $full.Substring(2).Replace([string][char]92, '/')
    $env:DEVKITARM = "$($env:DEVKITPRO)/devkitARM"
    $make = Join-Path $DevkitProRoot 'msys2\usr\bin\make.exe'
    $variant = if ($Dev) { 'dev' } elseif ($TestHooks) { 'testhooks' } else { 'release' }
    $vfile = Join-Path $root 'build\3ds\variant.txt'
    $was = if (Test-Path $vfile) { (Get-Content $vfile -Raw).Trim() } else { '' }
    if ($Clean -or $was -ne $variant) { & $make -f Makefile.3ds clean }
    & $make -f Makefile.3ds build/3ds/gamesrc/stamp
    $romfsArg = if ($haveData) { 'ROMFS=build/romfs' } else { 'ROMFS=' }
    & $make -f Makefile.3ds "-j$Jobs" "ICON=build/packaging/icon.png" $romfsArg `
        "DEVTOOLS=$(if ($Dev) { 1 } else { 0 })" "TESTHOOKS=$(if ($TestHooks) { 1 } else { 0 })"
    if ($LASTEXITCODE) { throw '3DS build failed' }
    New-Item -ItemType Directory -Force (Split-Path $vfile) | Out-Null
    Set-Content -Encoding ascii $vfile $variant

    $dist = Join-Path $root 'dist'
    New-Item -ItemType Directory -Force $dist | Out-Null
    Copy-Item build\3ds\d64mp.3dsx (Join-Path $dist "$stem.3dsx") -Force

    if (-not $NoCia) {
        function Find-Tool([string]$name) {
            $local = Join-Path $root "tools\3ds\bin\$name.exe"
            if (Test-Path $local) { return $local }
            $c = Get-Command $name -ErrorAction SilentlyContinue
            if ($c) { return $c.Source }
            throw "$name not found: put $name.exe in tools\3ds\bin\ or on PATH (or use -NoCia)"
        }
        $makerom = Find-Tool 'makerom'; $bannertool = Find-Tool 'bannertool'
        & $bannertool makebanner -i "$pk\banner.png" -a "$pk\banner.wav" -o "$pk\banner.bnr"
        if ($LASTEXITCODE) { throw 'bannertool failed' }
        function Invoke-Makerom([string]$Out, [string]$Romfs) {
            & $makerom -f cia -o $Out -target t -desc app:2.50 -rsf packaging\Doom64MP.rsf `
                -elf build\3ds\d64mp.elf -icon build\3ds\d64mp.smdh -banner "$pk\banner.bnr" `
                "-DAPP_TITLE=$title" "-DAPP_PRODUCT_CODE=$productCode" "-DAPP_UNIQUE_ID=$uniqueId" "-DDIR_ROMFS=$Romfs"
            if ($LASTEXITCODE) { throw "makerom failed for $Out" }
        }
        if ($haveData) { Invoke-Makerom (Join-Path $dist "$stem.cia") $romfs }
        Invoke-Makerom (Join-Path $dist "$stem-Slim.cia") (Join-Path $root 'packaging\romfs-slim')
    }
    Write-Host "variant: $variant"
    Get-ChildItem $dist -File | Select-Object Name, Length | Format-Table -AutoSize | Out-String | Write-Host
} finally { Pop-Location }
