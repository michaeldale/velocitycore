# Runs VCSURVEY in a guest and fetches its report.
[CmdletBinding()]
param(
    [string]$Guest = "127.0.0.1",
    [int]$Port = 9895,
    [Parameter(Mandatory = $true)]
    [string]$Output
)

$ErrorActionPreference = "Stop"
$package = Join-Path (Split-Path -Parent $PSScriptRoot) "build\package"
$control = $env:V9X_AGENT_CTL
if (-not $control) { $control = "C:\everything\v9x-remote-agent\scripts\v9xctl.ps1" }
& $control mkdir -Host $Guest -Port $Port -RemotePath 'C:\VCTEST' | Out-Null
foreach ($name in "VCSURVEY.EXE", "VCSURVEY.VXD") {
    & $control put -Host $Guest -Port $Port -Source (Join-Path $package $name) -Destination "C:\VCTEST\$name" | Out-Null
    if ($LASTEXITCODE) { throw "Could not copy $name to the guest" }
}
& $control exec -Host $Guest -Port $Port -Application 'C:\VCTEST\VCSURVEY.EXE' -TimeoutSeconds 60 -Json
New-Item -ItemType Directory -Force -Path (Split-Path -Parent $Output) | Out-Null
& $control get -Host $Guest -Port $Port -Source 'C:\VCTEST\VCSURVEY.TXT' -Destination $Output | Out-Null
Get-Content -LiteralPath $Output
