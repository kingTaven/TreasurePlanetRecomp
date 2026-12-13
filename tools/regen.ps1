# regen.ps1 - regenerate the recompiled game code (generated\) after changing game.toml,
# for example a new address in mod_function_entry_funcs. Then rebuild the game.
#   pwsh tools\regen.ps1
# Output goes to research\regen.log; at the end every entry hook listed in game.toml is
# checked against the generated code ("hooked" or "MISSING").
param([string]$Disc)
$root = Split-Path $PSScriptRoot
if (-not $Disc) {
    $m = Select-String (Join-Path $root 'game.toml') -Pattern '^\s*disc\s*=\s*"(.+)"' | Select-Object -First 1
    if ($m) { $Disc = $m.Matches[0].Groups[1].Value.Replace('\\', '\') }
}
if (-not $Disc) { throw 'say where your disc is: -Disc <path to the .cue> (or set disc in game.toml)' }
Push-Location $root
try {
    New-Item -ItemType Directory -Force research | Out-Null    # a fresh clone has no research\ folder
    python psxrecomp\psxrecomp_cli.py generate --disc $Disc *>&1 | Tee-Object research\regen.log
    if ($LASTEXITCODE) { throw 'regeneration failed - see research\regen.log' }
    $line = Select-String game.toml -Pattern '^\s*mod_function_entry_funcs' | Select-Object -First 1
    $want = [regex]::Matches($line.Line, '0x[0-9A-Fa-f]{8}') | ForEach-Object { $_.Value.ToUpper() }
    $have = Select-String -Path generated\*.c -Pattern 'psx_mod_function_entry' |
            ForEach-Object { [regex]::Match($_.Line, '(?i)0x800[0-9a-f]{5}').Value.ToUpper() } | Sort-Object -Unique
    ''
    'entry hooks from game.toml:'
    foreach ($a in $want) { '  {0}  {1}' -f $a, $(if ($have -contains $a) { 'hooked' } else { 'MISSING' }) }
} finally { Pop-Location }
