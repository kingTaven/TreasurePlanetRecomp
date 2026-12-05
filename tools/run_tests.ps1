# run_tests.ps1 - build the plugin test suite and run it against your snapshots and blobs.
#   pwsh tools\run_tests.ps1     (after a game build, in the same build environment)
# It builds tests\ into build-tests\ with the same generator and compiler as the game
# build (read from build-release\CMakeCache.txt), then runs tp_tests with the project
# folder, so it finds research\disc\... snapshots and build-release\ blobs. A test
# whose files are missing is skipped, not failed. Exit code 0 = everything passed.
param([string]$Root = (Split-Path $PSScriptRoot))
$ErrorActionPreference = 'Stop'
$cache = Join-Path $Root 'build-release\CMakeCache.txt'
function CacheValue([string]$name) {
    if (-not (Test-Path $cache)) { return $null }
    $m = Select-String -Path $cache -Pattern "^$name(:[A-Z]+)?=(.*)$" | Select-Object -First 1
    if ($m) { return $m.Matches[0].Groups[2].Value }
    return $null
}
$build = Join-Path $Root 'build-tests'
$cfg = @('-S', (Join-Path $Root 'tests'), '-B', $build)
$gen = CacheValue 'CMAKE_GENERATOR'
if ($gen) { $cfg += @('-G', $gen) }
if ($gen -like 'Visual Studio*') {
    $plat = CacheValue 'CMAKE_GENERATOR_PLATFORM'; if ($plat) { $cfg += @('-A', $plat) }
    $ts   = CacheValue 'CMAKE_GENERATOR_TOOLSET';  if ($ts)   { $cfg += @('-T', $ts) }
} else {
    $cc = CacheValue 'CMAKE_C_COMPILER';   if ($cc) { $cfg += "-DCMAKE_C_COMPILER=$cc" }
    $mk = CacheValue 'CMAKE_MAKE_PROGRAM'; if ($mk) { $cfg += "-DCMAKE_MAKE_PROGRAM=$mk" }
    $cfg += '-DCMAKE_BUILD_TYPE=Release'
}
"== configure: cmake $($cfg -join ' ')"
cmake @cfg
if ($LASTEXITCODE) { throw 'configuring the tests failed (is the build environment set up?)' }
cmake --build $build --config Release
if ($LASTEXITCODE) { throw 'building the tests failed' }
$exe = 'tp_tests.exe', 'Release\tp_tests.exe', 'tp_tests' | ForEach-Object { Join-Path $build $_ } |
       Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $exe) { throw "tp_tests was not built (looked in $build)" }
Push-Location $build
try { & $exe $Root; $code = $LASTEXITCODE } finally { Pop-Location }
"plugin log: $(Join-Path $build 'tests.log')"
exit $code
