# Builds everything and makes the zip for programmers, VelocityCoreSDK-<version>.zip in
# the repository root: both libraries, the headers, the guide, the samples and the driver
# to ship. test-sdk.ps1 builds the samples from it. Like package.ps1 it refuses a tree with
# uncommitted changes; -AllowDirty is for trying the script.
# The name does not start with "VelocityCore-", because the update server takes every zip
# of a release that does for an update.
[CmdletBinding()]
param([switch]$AllowDirty)

$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent $PSScriptRoot
if (-not $AllowDirty -and (& git -C $repoRoot status --porcelain)) {
    throw "There are uncommitted changes. Commit first, or use -AllowDirty."
}
& (Join-Path $PSScriptRoot "build.ps1") | Out-Null
& (Join-Path $PSScriptRoot "build-mingw.ps1") | Out-Null
$header = Get-Content -Raw -LiteralPath (Join-Path $repoRoot "include\velocitycore\build.h")
if ($header -notmatch 'VC_VERSION_STRING\s+"(\d+\.\d+\.\d+)"') { throw "No version in build.h" }
$version = $Matches[1]
$build = (& git -C $repoRoot rev-parse --short=8 HEAD)
if (& git -C $repoRoot status --porcelain) { $build += "-dirty" }

$folder = Join-Path $repoRoot "build\sdk\VelocityCoreSDK"
if (Test-Path -LiteralPath $folder) { Remove-Item -LiteralPath $folder -Recurse -Force }
$files = @(
    @{ To = "include\velocitycore"; From = "include\velocitycore"; Names = "velcore.h", "driver.h", "types.h" }
    @{ To = "samples"; From = "samples"; Names = "blur.c", "mixer.c", "vcdemo.c", "drvjob.c", "drvjob.asm", "drvjob.def", "BUILDWAT.BAT", "BUILDGCC.BAT" }
    @{ To = "docs"; From = "docs"; Names = @("integration.md") }
    @{ To = "."; From = "."; Names = @("LICENSE") }
    @{ To = "lib"; From = "build\package"; Names = @("velcore.lib"); Binary = $true }
    @{ To = "lib"; From = "build\mingw"; Names = @("libvelcore.a"); Binary = $true }
    @{ To = "driver"; From = "build\package"; Names = "VCSETUP.EXE", "VELCORE.VXD", "VELCORE.INF"; Binary = $true }
    @{ To = "tools"; From = "build\package"; Names = "VCTEST.EXE", "VCTESTD.VXD", "VCBENCH.EXE"; Binary = $true }
)
foreach ($set in $files) {
    $to = Join-Path $folder $set.To
    New-Item -ItemType Directory -Force -Path $to | Out-Null
    foreach ($name in $set.Names) {
        $from = Join-Path $repoRoot "$($set.From)\$name"
        if ($set.Binary) {
            Copy-Item -LiteralPath $from -Destination $to
        } else { # Notepad and COMMAND.COM of Windows 98 need both characters at a line's end
            $text = [IO.File]::ReadAllText($from) -replace "\r?\n", "`r`n"
            [IO.File]::WriteAllText((Join-Path $to $name), $text, [Text.Encoding]::ASCII)
        }
    }
}
$text = [IO.File]::ReadAllText((Join-Path $repoRoot "packaging\SDK.TXT")).Replace("@VERSION@", $version).Replace("@BUILD@", $build)
[IO.File]::WriteAllText((Join-Path $folder "README.TXT"), ($text -replace "\r?\n", "`r`n"), [Text.Encoding]::ASCII)

# The guide's links to what is not in the zip go to the source of this version on GitHub.
$guide = Join-Path $folder "docs\integration.md"
$text = [IO.File]::ReadAllText($guide)
$text = [regex]::Replace($text, '\]\((?!https?:)([^)#]+)(#[^)]*)?\)', {
        param($link)
        if (Test-Path -LiteralPath (Join-Path $folder "docs\$($link.Groups[1].Value)")) { return $link.Value }
        $path = [IO.Path]::GetFullPath("C:\docs\$($link.Groups[1].Value)").Substring(3).Replace("\", "/")
        if (-not (Test-Path -LiteralPath (Join-Path $repoRoot $path))) { throw "The guide links to $path, which is not there" }
        "](https://github.com/michaeldale/velocitycore/blob/v$version/$path$($link.Groups[2].Value))"
    })
[IO.File]::WriteAllText($guide, $text, [Text.Encoding]::ASCII)

# By hand: Compress-Archive of Windows PowerShell writes folders with a backslash, which
# other systems take for part of a name.
$zip = Join-Path $repoRoot "VelocityCoreSDK-$version.zip"
if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip }
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$archive = [IO.Compression.ZipFile]::Open($zip, "Create")
try {
    $parent = Split-Path -Parent $folder
    foreach ($file in Get-ChildItem -LiteralPath $folder -Recurse -File) {
        $name = $file.FullName.Substring($parent.Length + 1).Replace("\", "/")
        [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $file.FullName, $name, "Optimal")
    }
} finally { $archive.Dispose() }
"$zip, build $build"
Get-ChildItem -LiteralPath $folder -Recurse -File | ForEach-Object {
    [pscustomobject]@{ Name = $_.FullName.Substring($folder.Length + 1); Length = $_.Length } } | Format-Table -AutoSize
