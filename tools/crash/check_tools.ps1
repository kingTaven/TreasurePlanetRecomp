# check_tools.ps1 - prove the Crash tools still produce exactly the same files.
#   pwsh tools\crash\check_tools.ps1                  (compare with the last commit)
#   pwsh tools\crash\check_tools.ps1 -Ref master~3    (or any other commit)
#
# Builds every output twice from your data folder - once with tools\crash as committed in
# git (-Ref), once with the tools in your working folder - and compares them byte for byte:
# a blob for EVERY jim*.json, and crash_ride.bin. Run it after changing any tool, before
# committing. IDENTICAL everywhere means nothing the game loads has changed; a difference
# means the change does change Crash (fine when that is the point - then check in game).
param([string]$Data = $env:TP_CRASH_DATA, [string]$Ref = 'HEAD')
$ErrorActionPreference = 'Stop'
if (-not $Data) { throw 'say where your Crash data folder is: -Data <folder> (or set TP_CRASH_DATA)' }
$root = Split-Path (Split-Path $PSScriptRoot)
$tmp = Join-Path ([IO.Path]::GetTempPath()) 'tpr_check_tools'
Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue
$zip = Join-Path $tmp 'old.zip'
$oldDir = Join-Path $tmp 'old'
$outs = @{ old = (Join-Path $tmp 'out_old'); new = (Join-Path $tmp 'out_new') }
New-Item -ItemType Directory -Force $oldDir, $outs.old, $outs.new | Out-Null

Push-Location $root
try {
    git archive --format=zip -o $zip $Ref tools/crash
    if ($LASTEXITCODE) { throw "git could not export tools/crash at $Ref" }
} finally { Pop-Location }
Expand-Archive $zip $oldDir
$sides = @{ old = (Join-Path (Join-Path $oldDir 'tools') 'crash'); new = $PSScriptRoot }

$crash = Join-Path (Join-Path $Data 'crash') 'crash.json'
$jims = Get-ChildItem $Data -File -Filter 'jim*.json' | Sort-Object Name
$shirt = $jims | Where-Object Name -eq 'jim_shirt.json' | Select-Object -First 1
$rides = Join-Path (Join-Path $Data 'ride') 'ride_*.json'
foreach ($side in 'old', 'new') {
    $tools, $out = $sides[$side], $outs[$side]
    "== building with the $side tools ($tools)"
    foreach ($j in $jims) {
        $bin, $log = (Join-Path $out "$($j.BaseName).bin"), (Join-Path $out "$($j.BaseName).log")
        python (Join-Path $tools 'crash_to_tp.py') $crash $j.FullName $bin *> $log
        if ($LASTEXITCODE) { "   $($j.Name): FAILED (see $log)" } else { "   $($j.Name)" }
    }
    if ($shirt -and (Get-ChildItem $rides -ErrorAction SilentlyContinue)) {
        python (Join-Path $tools 'crash_ride.py') $crash (Join-Path $Data 'jim.json') $shirt.FullName "$rides" (Join-Path $out 'crash_ride.bin') *> (Join-Path $out 'crash_ride.log')
        if ($LASTEXITCODE) { '   riding sets: FAILED (see log)' } else { '   riding sets' }
    }
}

''
$fail = 0
foreach ($f in Get-ChildItem $outs.old -Filter *.bin | Sort-Object Name) {
    $n = Join-Path $outs.new $f.Name
    if (-not (Test-Path $n)) { Write-Host ("DIFFERENT  {0,-22} (the new tools made no file)" -f $f.Name) -ForegroundColor Red; $fail++; continue }
    if ((Get-FileHash $f.FullName).Hash -eq (Get-FileHash $n).Hash) {
        Write-Host ("IDENTICAL  {0,-22} {1,9:N0} bytes" -f $f.Name, $f.Length) -ForegroundColor Green
    } else {
        Write-Host ("DIFFERENT  {0,-22} old {1:N0} bytes, new {2:N0} bytes" -f $f.Name, $f.Length, (Get-Item $n).Length) -ForegroundColor Red; $fail++
    }
}
if (-not (Get-ChildItem $outs.old -Filter *.bin)) { Write-Host 'nothing was built - check -Data and the logs' -ForegroundColor Red; $fail++ }
"logs and files: $tmp"
exit $fail
