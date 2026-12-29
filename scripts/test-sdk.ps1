# Tests the zip for programmers as somebody would use it: unpacks it outside the
# repository, in a folder with a space in its name, and builds the samples there with
# BUILDWAT and BUILDGCC, a C++ program with each compiler, and the driver sample with the
# commands in drvjob.asm. Then run-samples.ps1 runs both sets in QEMU guests, side by side,
# with the driver from the zip. -BuildOnly leaves the guests out.
[CmdletBinding()]
param(
    [string]$Zip,
    [string]$MinGWRoot = "C:\mingw32",
    [string]$DdkRoot = "C:\98DDK",
    [switch]$BuildOnly
)

$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent $PSScriptRoot
if (-not $Zip) {
    $Zip = @(Get-ChildItem -LiteralPath $repoRoot -Filter "VelocityCoreSDK-*.zip" | Sort-Object LastWriteTime)[-1].FullName
}
$watcom = $env:WATCOM
if (-not $watcom) { $watcom = "C:\WATCOM" }
$place = Join-Path ([IO.Path]::GetTempPath()) "VelocityCore SDK test"
if (Test-Path -LiteralPath $place) { Remove-Item -LiteralPath $place -Recurse -Force }
$script:failed = 0

function Test-That([bool]$Condition, [string]$What) {
    if ($Condition) { Write-Host "  ok: $What" } else { Write-Host "  FAILED: $What"; $script:failed++ }
}

# Runs a command line in a folder with only the given compiler to be found.
function Invoke-There([string]$Folder, [string]$Path, [string]$Include, [string]$Line) {
    $saved = $env:Path, $env:INCLUDE, $env:WATCOM
    $env:Path = "$Path;$env:SystemRoot\system32"
    $env:INCLUDE = $Include
    $env:WATCOM = $watcom
    Push-Location -LiteralPath $Folder
    try {
        $text = & "$env:SystemRoot\system32\cmd.exe" /c "$Line 2>&1"
        if ($text) { $text | ForEach-Object { Write-Host "  | $_" } }
        $script:quiet = -not $text
        $LASTEXITCODE -eq 0
    } finally {
        Pop-Location
        $env:Path, $env:INCLUDE, $env:WATCOM = $saved
    }
}

$watcomPath = "$watcom\binnt64;$watcom\binnt"
$watcomInclude = "$watcom\h;$watcom\h\nt"
$results = @{}
foreach ($compiler in "wat", "gcc") {
    $to = Join-Path $place $compiler
    Expand-Archive -LiteralPath $Zip -DestinationPath $to
    $root = Join-Path $to "VelocityCoreSDK"
    $samples = Join-Path $root "samples"
    $results[$compiler] = $samples
    "===== $(Split-Path -Leaf $Zip), $(if ($compiler -eq 'wat') { 'Open Watcom' } else { 'MinGW' })"
    if ($compiler -eq "wat") {
        [void](Invoke-There $samples $watcomPath $watcomInclude ".\BUILDWAT.BAT")
        $cxx = "wcl386 -zq -bt=nt -l=nt -s -i=..\include plus.cpp ..\lib\velcore.lib"
    } else {
        [void](Invoke-There $samples "$MinGWRoot\bin" "" ".\BUILDGCC.BAT")
        $cxx = "g++ -static-libgcc -static-libstdc++ -I../include -o plus.exe plus.cpp ../lib/libvelcore.a"
    }
    $made = @("blur", "mixer", "vcdemo", "drvjob" | Where-Object { Test-Path -LiteralPath (Join-Path $samples "$_.exe") })
    Test-That ($made.Count -eq 4 -and $script:quiet) "all four samples build, without a warning"

    # driver.h too, and with it every name a C++ compiler could object to.
    Set-Content -LiteralPath (Join-Path $samples "plus.cpp") -Encoding Ascii -Value @(
        '#include <windows.h>', '#include "velocitycore/driver.h"',
        'static void __cdecl one(void *arg, vc_u32 i) { ((vc_u32 *)arg)[i] = i; }',
        'int main() { static vc_u32 out[100]; VC_CLIENT *vc = vcOpen(VC_API_VERSION); if (!vc) return 1;',
        'vc_u32 r = vcParallelFor(vc, one, out, 100, 0, 0); vcClose(vc); return r == VC_DONE && out[99] == 99 ? 0 : 2; }')
    $path = if ($compiler -eq "wat") { $watcomPath } else { "$MinGWRoot\bin" }
    $worked = Invoke-There $samples $path $(if ($compiler -eq "wat") { $watcomInclude } else { "" }) $cxx
    Test-That $worked "a C++ program builds"
    if ($worked) {
        & (Join-Path $samples "plus.exe")
        Test-That ($LASTEXITCODE -eq 0) "and runs here, without the driver"
    }
}

"===== the driver sample, with the Windows 98 DDK"
$ddk = "$DdkRoot\bin\win98;$DdkRoot\bin"
$worked = (Invoke-There $results["wat"] $ddk "$DdkRoot\inc\win98" "ml -nologo -coff -DBLD_COFF -DIS_32 -W2 -c -Cx -DMASM6 -Sg drvjob.asm") -and
    (Invoke-There $results["wat"] $ddk "" "link /NOLOGO /VXD /NOD /IGNORE:4078 drvjob.obj /DEF:drvjob.def")
Test-That ($worked -and (Test-Path -LiteralPath (Join-Path $results["wat"] "drvjob.vxd"))) "drvjob.vxd builds"
Copy-Item -LiteralPath (Join-Path $results["wat"] "drvjob.vxd") -Destination $results["gcc"]

"===== the guide"
$docs = Join-Path $place "wat\VelocityCoreSDK\docs"
$guide = [IO.File]::ReadAllText((Join-Path $docs "integration.md"))
$links = @([regex]::Matches($guide, '\]\(([^)#]+)') | ForEach-Object { $_.Groups[1].Value })
$broken = @($links | Where-Object { $_ -notmatch '^https://github.com/' -and -not (Test-Path -LiteralPath (Join-Path $docs $_)) })
Test-That ($links.Count -gt 5 -and -not $broken) "its $($links.Count) links go to files in the zip or to GitHub $broken"

if (-not $BuildOnly -and -not $script:failed) {
    "===== the samples in Windows 98 SE"
    $jobs = foreach ($compiler in "wat", "gcc") {
        $number = if ($compiler -eq "wat") { 3 } else { 4 }
        $log = Join-Path $place "$compiler.log"
        Start-Process powershell.exe -WindowStyle Hidden -PassThru -RedirectStandardOutput $log -ArgumentList @(
            "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", "`"$(Join-Path $PSScriptRoot 'run-samples.ps1')`"",
            "-Instance", $number, "-Samples", "`"$($results[$compiler])`"", "-Package",
            "`"$(Join-Path $place "$compiler\VelocityCoreSDK\driver")`"")
    }
    $jobs | ForEach-Object { $_.WaitForExit() }
    foreach ($compiler in "wat", "gcc") {
        $text = Get-Content -LiteralPath (Join-Path $place "$compiler.log")
        $text | Select-String 'under test|ok:|FAILED|PASSED' | ForEach-Object { "  $compiler $($_.Line.Trim())" }
        Test-That ($text -contains "PASSED") "the samples built with $(if ($compiler -eq 'wat') { 'Open Watcom' } else { 'MinGW' }) run"
    }
}
if ($script:failed) { "FAILED: $($script:failed)" } else { "PASSED" }
exit $script:failed
