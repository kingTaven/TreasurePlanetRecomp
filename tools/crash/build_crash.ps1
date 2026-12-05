# build_crash.ps1 - build Crash's files from the exports and put them next to the game.
#   pwsh tools\crash\build_crash.ps1 -Data D:\CrashData   then F7 in game reloads them
#   (or set TP_CRASH_DATA to that folder once and leave -Data out)
#
# Reads from the data folder (-Data, or the TP_CRASH_DATA environment variable):
#   crash\crash.json + crash\textures   Crash from the Crash 1 disc (crash1_export.py)
#   spin\crash.json  + spin\textures    his spin (crash1_export.py ... WiBlG); without it, no spin
#   jim.json                            Level 1's coat Jim (jim_extract.py)
#   jim_*.json                          other Jims (jim_extract.py, jim_merge.py), e.g. jim_shirt.json
#   ride\ride_*.json                    the races' riding Jims (surfer_extract.py); without them, no races
# Writes into <Data>\crash and copies to build-release:
#   crash_tp.bin          for jim.json (207 vertices)
#   crash_tp_<n>.bin      for each other Jim, by vertex count n; when several jim_*.json
#                         have the same count, the one with the most animation slots is used
#                         (jim_shirt.json - Level 3's Jim plus the bosses' moves)
#   crash_ride.bin        all riding sets
# Afterwards: pwsh tools\crash\check_tools.ps1 proves a tool change left the files identical.
param([string]$Data = $env:TP_CRASH_DATA)
$ErrorActionPreference = 'Stop'
if (-not $Data) { throw 'say where your Crash data folder is: -Data <folder> (or set TP_CRASH_DATA)' }
$root = Split-Path (Split-Path $PSScriptRoot)
$game = Join-Path $root 'build-release'
$crashDir = Join-Path $Data 'crash'
$crash = Join-Path $crashDir 'crash.json'
$rides = Join-Path (Join-Path $Data 'ride') 'ride_*.json'
foreach ($need in $crash, (Join-Path $Data 'jim.json')) {
    if (-not (Test-Path $need)) { throw "missing $need - see the inputs at the top of this script" }
}
if (-not (Test-Path (Join-Path (Join-Path $Data 'spin') 'crash.json'))) { Write-Warning 'no spin\crash.json: Crash will have no spin' }

# which Jim builds which blob: jim.json -> crash_tp.bin; the others by vertex count
$info = python -c @"
import glob, json, os, sys
for p in sorted(glob.glob(os.path.join(sys.argv[1], 'jim*.json'))):
    j = json.load(open(p)); print(f"{os.path.basename(p)}|{j['nv']}|{len(j['slots'])}")
"@ $Data
$jims = foreach ($line in $info) { $f, $nv, $slots = $line -split '\|'; [pscustomobject]@{ File = $f; Nv = [int]$nv; Slots = [int]$slots } }
$builds = @()
foreach ($j in $jims | Where-Object File -eq 'jim.json') { $builds += [pscustomobject]@{ Jim = $j; Out = 'crash_tp.bin' } }
foreach ($group in $jims | Where-Object File -ne 'jim.json' | Group-Object Nv) {
    $pick = $group.Group | Sort-Object Slots -Descending | Select-Object -First 1
    foreach ($skip in $group.Group | Where-Object File -ne $pick.File) { "   ($($skip.File): same Jim as $($pick.File), which has more animation slots - skipped)" }
    $builds += [pscustomobject]@{ Jim = $pick; Out = "crash_tp_$($pick.Nv).bin" }
}

$built = @()
foreach ($b in $builds) {
    "== $($b.Jim.File) ($($b.Jim.Nv) vertices, $($b.Jim.Slots) slots) -> $($b.Out)"
    python (Join-Path $PSScriptRoot 'crash_to_tp.py') $crash (Join-Path $Data $b.Jim.File) (Join-Path $crashDir $b.Out)
    if ($LASTEXITCODE) { throw "the converter failed for $($b.Jim.File)" }
    $built += $b.Out
}
if (Get-ChildItem $rides -ErrorAction SilentlyContinue) {
    $shirt = $builds | Where-Object { $_.Jim.Nv -eq 179 } | Select-Object -First 1
    if (-not $shirt) { throw 'the races need the shirt Jim (a jim_*.json with 179 vertices)' }
    '== riding sets -> crash_ride.bin'
    python (Join-Path $PSScriptRoot 'crash_ride.py') $crash (Join-Path $Data 'jim.json') (Join-Path $Data $shirt.Jim.File) "$rides" (Join-Path $crashDir 'crash_ride.bin')
    if ($LASTEXITCODE) { throw 'the riding build failed' }
    $built += 'crash_ride.bin'
} else { Write-Warning 'no ride\ride_*.json: crash_ride.bin not rebuilt' }

foreach ($f in $built) { Copy-Item (Join-Path $crashDir $f) (Join-Path $game $f) -Force }
''
foreach ($f in $built) { '{0,-18} {1,9:N0} bytes  -> build-release' -f $f, (Get-Item (Join-Path $game $f)).Length }
'press F7 in game to reload Crash'
