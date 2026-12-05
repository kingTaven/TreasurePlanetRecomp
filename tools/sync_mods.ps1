# sync_mods.ps1 - copy the repo's mod packages (mods\preloaded\packages) into the build the game
# runs from (build-release\mods\bundled), so changes made by the level tools show up without a
# rebuild. Each package folder is replaced as a whole, so files a tool removed disappear from the
# build too; packages that exist only in the build are left alone.
#   pwsh tools\sync_mods.ps1                 (or -Build <folder> for another build)
param([string]$Build = 'build-release')
$source = Join-Path $PSScriptRoot '..\mods\preloaded\packages'
$target = Join-Path $PSScriptRoot "..\$Build\mods\bundled"
if (-not (Test-Path $target)) { throw "no $target - build the game first" }
foreach ($package in Get-ChildItem $source -Directory) {
    $dest = Join-Path $target $package.Name
    if (Test-Path $dest) { Remove-Item $dest -Recurse -Force }
    Copy-Item $package.FullName $dest -Recurse
    $manifests = @(Get-ChildItem $dest -Recurse -Filter manifest.toml)
    '{0}: copied, {1} manifest(s)' -f $package.Name, $manifests.Count
}
