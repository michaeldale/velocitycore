# Runs VCTEST, the job and core thread tests, in a running guest. Each entry of
# -Tests is one command line; "" is every test but the long one ("/soak 3600").
# The driver beside the tool is used unless one is installed; check-driver.ps1
# stops the run if that one is another build.
# -Released runs the VCTEST.EXE and VCTESTD.VXD of 0.1.0 with the new driver.
# Interface version 1 is frozen as they were built for it, so they must pass with
# every later one (docs/decisions/2026-12-29-interface-version-1-frozen.md).
# -MinGW runs the VCTEST that build-mingw.ps1 made, with the driver it was made beside.
[CmdletBinding()]
param(
    [string]$Guest = "127.0.0.1",
    [int]$Port = 9895,
    [string[]]$Tests = @(""),
    [string]$Package,
    [int]$TimeoutSeconds = 900,
    [switch]$NoCopy,
    [switch]$Released,
    [switch]$MinGW
)

$ErrorActionPreference = "Stop"
if (-not $Package) { $Package = Join-Path (Split-Path -Parent $PSScriptRoot) $(if ($MinGW) { "build\mingw" } else { "build\package" }) }
if ($Released) {
    # The file on the GitHub release page, which nobody can rebuild byte for byte.
    $repoRoot = Split-Path -Parent $PSScriptRoot
    $zip = Join-Path $repoRoot "VelocityCore-0.1.0-test.zip"
    $hash = "2C65B7F68F7C2594EF61D1E14CB9B51F8B4B9FE21314F6B2FCF3DF6038CB1FA4"
    if (-not (Test-Path -LiteralPath $zip) -or (Get-FileHash -Algorithm SHA256 -LiteralPath $zip).Hash -ne $hash) {
        throw "Needs the published VelocityCore-0.1.0-test.zip in $repoRoot (GitHub release v0.1.0)"
    }
    $mixed = Join-Path $repoRoot "build\released-$Port" # its own, for runs side by side
    if (Test-Path -LiteralPath $mixed) { Remove-Item -LiteralPath $mixed -Recurse -Force }
    Expand-Archive -LiteralPath $zip -DestinationPath $mixed
    foreach ($name in "VCTEST.EXE", "VCTESTD.VXD") {
        Move-Item -LiteralPath (Join-Path $mixed "VelocityCore\$name") -Destination $mixed
    }
    foreach ($name in "VELCORE.VXD", "VCSETUP.EXE") {
        Copy-Item -LiteralPath (Join-Path $Package $name) -Destination $mixed
    }
    $Package = $mixed
    "Programs of 0.1.0 with the new driver"
}
$control = $env:V9X_AGENT_CTL
if (-not $control) { $control = "C:\everything\v9x-remote-agent\scripts\v9xctl.ps1" }
$failed = 0
if (-not $NoCopy) {
    & $control mkdir -Host $Guest -Port $Port -RemotePath 'C:\VCTEST' | Out-Null
    foreach ($name in "VCTEST.EXE", "VCTESTD.VXD", "VELCORE.VXD") {
        & $control put -Host $Guest -Port $Port -Source (Join-Path $Package $name) -Destination "C:\VCTEST\$name" | Out-Null
        if ($LASTEXITCODE) { throw "Could not copy $name to the guest" }
    }
}
& (Join-Path $PSScriptRoot "check-driver.ps1") -Guest $Guest -Port $Port -Package $Package
foreach ($test in $Tests) {
    "===== VCTEST $test"
    $answer = & $control exec -Host $Guest -Port $Port -Application 'C:\VCTEST\VCTEST.EXE' `
        -Arguments ("/load $test".Trim()) -WorkingDirectory 'C:\VCTEST' -TimeoutSeconds $TimeoutSeconds -Json
    $result = $null
    if ($answer) { $result = "$answer" | ConvertFrom-Json }
    if (-not $result -or $null -eq $result.Stdout) {
        "no answer from the guest"
        $failed++
        break
    }
    $result.Stdout.Trim()
    "exit code $($result.ExitCode), timed out: $($result.TimedOut)"
    if ($result.ExitCode -ne 0) { $failed++ }
}
exit $failed
