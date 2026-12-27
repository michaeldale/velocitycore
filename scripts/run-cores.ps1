# Runs VCCORES, the start, sleep, wake and stop test, in a running guest.
# Each entry of -Tests is one command line; "" is the single start and stop.
# The driver beside the tool is used unless one is installed; check-driver.ps1
# stops the run if that one is another build.
[CmdletBinding()]
param(
    [string]$Guest = "127.0.0.1",
    [int]$Port = 9895,
    [string[]]$Tests = @("", "/break", "/cycles 1000"),
    [int]$TimeoutSeconds = 600,
    [switch]$NoCopy
)

$ErrorActionPreference = "Stop"
$package = Join-Path (Split-Path -Parent $PSScriptRoot) "build\package"
$control = $env:V9X_AGENT_CTL
if (-not $control) { $control = "C:\everything\v9x-remote-agent\scripts\v9xctl.ps1" }
$failed = 0
if (-not $NoCopy) {
    & $control mkdir -Host $Guest -Port $Port -RemotePath 'C:\VCTEST' | Out-Null
    foreach ($name in "VCCORES.EXE", "VELCORE.VXD", "VCSETUP.EXE", "VCSTAT.EXE") {
        & $control put -Host $Guest -Port $Port -Source (Join-Path $package $name) -Destination "C:\VCTEST\$name" | Out-Null
        if ($LASTEXITCODE) { throw "Could not copy $name to the guest" }
    }
}
& (Join-Path $PSScriptRoot "check-driver.ps1") -Guest $Guest -Port $Port -Package $package
foreach ($test in $Tests) {
    "===== VCCORES $test"
    $answer = & $control exec -Host $Guest -Port $Port -Application 'C:\VCTEST\VCCORES.EXE' `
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
