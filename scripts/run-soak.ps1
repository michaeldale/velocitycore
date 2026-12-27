# Runs VCTEST /soak in a running guest for a long time: worker results compared
# with core 0 while another program uses more memory than the guest has. The
# agent does not wait this long, so the test runs by itself and writes a log.
# -Calm leaves out the other program, for a guest without a page file.
[CmdletBinding()]
param(
    [string]$Guest = "127.0.0.1",
    [int]$Port = 9895,
    [int]$Seconds = 3600,
    [string]$Package,
    [switch]$Calm
)

$ErrorActionPreference = "Stop"
if (-not $Package) { $Package = Join-Path (Split-Path -Parent $PSScriptRoot) "build\package" }
$control = $env:V9X_AGENT_CTL
if (-not $control) { $control = "C:\everything\v9x-remote-agent\scripts\v9xctl.ps1" }
& $control mkdir -Host $Guest -Port $Port -RemotePath 'C:\VCTEST' | Out-Null
foreach ($name in "VCTEST.EXE", "VELCORE.VXD") {
    & $control put -Host $Guest -Port $Port -Source (Join-Path $Package $name) -Destination "C:\VCTEST\$name" | Out-Null
    if ($LASTEXITCODE) { throw "Could not copy $name to the guest" }
}
& (Join-Path $PSScriptRoot "check-driver.ps1") -Guest $Guest -Port $Port -Package $Package
$log = 'C:\VCTEST\SOAK.LOG'
$arguments = "/load /log $log /soak $Seconds"
if ($Calm) { $arguments += " /calm" }
& $control exec -Host $Guest -Port $Port -Application 'C:\VCTEST\VCTEST.EXE' -Arguments $arguments `
    -WorkingDirectory 'C:\VCTEST' -Detach -Json | Out-Null
$copy = Join-Path (Split-Path -Parent $PSScriptRoot) "build\results\soak-$($Guest -replace '\D', '-').log"
New-Item -ItemType Directory -Force -Path (Split-Path -Parent $copy) | Out-Null
if (Test-Path -LiteralPath $copy) { Remove-Item -LiteralPath $copy }
$deadline = (Get-Date).AddSeconds($Seconds + 600)
$text = ""
while ((Get-Date) -lt $deadline -and $text -notmatch "PASSED|FAILED") {
    Start-Sleep -Seconds 30
    & $control get -Host $Guest -Port $Port -Source $log -Destination $copy -Json 2>$null | Out-Null
    if (Test-Path -LiteralPath $copy) { $text = "$(Get-Content -Raw -LiteralPath $copy)" }
}
$text
if ($text -notmatch "PASSED") { exit 1 }
