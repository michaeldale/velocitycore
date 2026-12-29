# Builds everything and makes the zip for testers, VelocityCore-<version>-win32.zip
# in the repository root. The update server needs that form of name. sign-release.ps1 signs it. It refuses a tree with uncommitted changes, because a
# report must lead back to the source; -AllowDirty is for trying the script.
[CmdletBinding()]
param([switch]$AllowDirty)

$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent $PSScriptRoot
if (-not $AllowDirty -and (& git -C $repoRoot status --porcelain)) {
    throw "There are uncommitted changes. Commit first, or use -AllowDirty."
}
& (Join-Path $PSScriptRoot "build.ps1") | Out-Null
$built = Join-Path $repoRoot "build\package"
$header = Get-Content -Raw -LiteralPath (Join-Path $repoRoot "include\velocitycore\build.h")
if ($header -notmatch 'VC_VERSION_STRING\s+"(\d+\.\d+\.\d+)"') { throw "No version in build.h" }
$version = $Matches[1]
$build = (& git -C $repoRoot rev-parse --short=8 HEAD)
if (& git -C $repoRoot status --porcelain) { $build += "-dirty" }

$folder = Join-Path $repoRoot "build\tester\VelocityCore"
if (Test-Path -LiteralPath $folder) { Remove-Item -LiteralPath $folder -Recurse -Force }
New-Item -ItemType Directory -Force -Path $folder | Out-Null
foreach ($name in "VCSETUP.EXE", "VELCORE.VXD", "VELCORE.INF", "VCPANEL.EXE", "VCUPDATE.EXE", "VCDEMO.EXE",
    "VCTEST.EXE", "VCTESTD.VXD", "VCSURVEY.EXE", "VCSURVEY.VXD", "VCPERIOD.EXE") {
    Copy-Item -LiteralPath (Join-Path $built $name) -Destination $folder
}
$text = Get-Content -Raw -LiteralPath (Join-Path $repoRoot "packaging\README.TXT")
$text = $text.Replace("@VERSION@", $version).Replace("@BUILD@", $build) -replace "\r?\n", "`r`n"
[IO.File]::WriteAllText((Join-Path $folder "README.TXT"), $text, [Text.Encoding]::ASCII)
$licence = (Get-Content -Raw -LiteralPath (Join-Path $repoRoot "LICENSE")) -replace "\r?\n", "`r`n"
[IO.File]::WriteAllText((Join-Path $folder "LICENSE.TXT"), $licence, [Text.Encoding]::ASCII)

$zip = Join-Path $repoRoot "VelocityCore-$version-win32.zip"
if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip }
Compress-Archive -LiteralPath $folder -DestinationPath $zip
"$zip, build $build"
Get-ChildItem -LiteralPath $folder | Select-Object Name, Length | Format-Table -AutoSize
