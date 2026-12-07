# to_chd.ps1 -- turn every game folder in a ROM folder into a CHD in its CHD subfolder.
#
#   pwsh -File scripts\to_chd.ps1 "<your downloads folder>\PS1 ROMs" [-Chdman PATH]
#
# chdman: -Chdman, else $env:CHDMAN, else CHDMAN in ~/wii-tools.env (scripts/tools.py), else chdman on PATH.
# One game per subfolder (the CHD subfolder itself is skipped). The game's .cue is used; a folder
# with no .cue and one .bin (a single data track, a multiple of 2352 bytes) gets a one-track cue
# (to_chd_temp.cue, next to the .bin, deleted after). The CHD is named after the folder. A CHD that is already there is left alone,
# and the originals are never changed or deleted.
# Compression: cdlz,cdzl,cdfl,cdzs, default hunk -- the smallest that still reads like a CUE on the
# Wii (Docs/testing/TEST_REGIMEN.md).
param(
    [Parameter(Mandatory)] [string] $Folder,
    [string] $Chdman = $env:CHDMAN
)
$ErrorActionPreference = "Stop"
if (-not $Chdman) {
    $envFile = if ($env:WII_TOOLS_ENV) { $env:WII_TOOLS_ENV } else { Join-Path $HOME "wii-tools.env" }
    if (Test-Path -LiteralPath $envFile) {
        $line = Get-Content -LiteralPath $envFile | Where-Object { $_ -match '^\s*CHDMAN\s*=' } | Select-Object -First 1
        if ($line) { $Chdman = ($line -replace '^\s*CHDMAN\s*=\s*', '').Trim().Trim('"') }
    }
}
if (-not $Chdman) { $Chdman = "chdman" }
$out = Join-Path $Folder "CHD"
New-Item -ItemType Directory -Force $out | Out-Null
$made = 0; $skipped = 0; $failed = 0

foreach ($dir in Get-ChildItem -LiteralPath $Folder -Directory | Where-Object Name -ne "CHD") {
    $chd = Join-Path $out ($dir.Name + ".chd")
    if (Test-Path -LiteralPath $chd) { "skip   $($dir.Name): CHD already there"; $skipped++; continue }

    $cue = Get-ChildItem -LiteralPath $dir.FullName -Filter *.cue | Select-Object -First 1
    $tmpCue = $null
    if ($cue) { $in = $cue.FullName }
    else {
        $bins = @(Get-ChildItem -LiteralPath $dir.FullName -Filter *.bin)
        if ($bins.Count -ne 1 -or $bins[0].Length % 2352) {
            "skip   $($dir.Name): no .cue, and not one single-track .bin"; $skipped++; continue
        }
        # next to the .bin: chdman reads a cue's FILE name relative to the cue, even a full path
        $tmpCue = Join-Path $dir.FullName "to_chd_temp.cue"
        Set-Content -LiteralPath $tmpCue -Encoding ascii -Value @(
            "FILE `"$($bins[0].Name)`" BINARY", "  TRACK 01 MODE2/2352", "    INDEX 01 00:00:00")
        $in = $tmpCue
    }

    "make   $($dir.Name)"
    $log = & $Chdman createcd -i $in -o $chd -c cdlz,cdzl,cdfl,cdzs 2>&1   # progress lines: shown only on a failure
    if ($LASTEXITCODE) {
        $log | Select-Object -Last 5
        "FAILED $($dir.Name) (chdman exit $LASTEXITCODE)"; $failed++
        if (Test-Path -LiteralPath $chd) { Remove-Item -LiteralPath $chd }   # a half-written CHD
    } else { $made++ }
    if ($tmpCue) { Remove-Item -LiteralPath $tmpCue }
}
"done: $made made, $skipped skipped, $failed failed -> $out"
if ($failed) { exit 1 }
