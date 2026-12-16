# Runs Glidulator's VXDLOAD tests in a guest and fetches their logs.
# The guest must already be running with the V9x agent.
[CmdletBinding()]
param(
    [string]$Guest = "127.0.0.1",
    [int]$Port = 9895,
    # Each entry is a VXDLOAD mode; "" is the plain start and stop test, and
    # "ht-run" runs jobs with hyperthreads included.
    [string[]]$Modes = @("", "run", "nostop", "x2apic", "notbsp", "race", "switch"),
    [Parameter(Mandatory = $true)]
    [string]$Output
)

$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent $PSScriptRoot
$control = $env:V9X_AGENT_CTL
if (-not $control) { $control = "C:\everything\v9x-remote-agent\scripts\v9xctl.ps1" }
$logs = @{
    "" = "VXDLOAD.TXT"; "run" = "VXDRUN.TXT"; "nostop" = "VXDNOST.TXT"
    "x2apic" = "VXDX2A.TXT"; "notbsp" = "VXDNBSP.TXT"; "hi4g" = "VXDHI4G.TXT"
    "race" = "VXDRACE.TXT"; "switch" = "VXDSW.TXT"; "ht-run" = "VXDRUN.TXT"
}
New-Item -ItemType Directory -Force -Path $Output | Out-Null
& $control mkdir -Host $Guest -Port $Port -RemotePath 'C:\VCTEST' | Out-Null
foreach ($name in "GLSMP.VXD", "VXDLOAD.EXE", "VXDLDHT.EXE") {
    & $control put -Host $Guest -Port $Port -Source (Join-Path $repoRoot "build\glsmp\$name") -Destination "C:\VCTEST\$name" | Out-Null
    if ($LASTEXITCODE) { throw "Could not copy $name to the guest" }
}
foreach ($mode in $Modes) {
    $program = "VXDLOAD.EXE"; $argument = $mode
    if ($mode -eq "ht-run") { $program = "VXDLDHT.EXE"; $argument = "run" }
    $label = $mode; if (-not $label) { $label = "startstop" }
    $call = @{
        Host = $Guest; Port = $Port; Application = "C:\VCTEST\$program"
        WorkingDirectory = "C:\VCTEST"; TimeoutSeconds = 120; Json = $true
    }
    if ($argument) { $call.Arguments = $argument }
    "===== $label"
    $result = & $control exec @call
    "$result"
    $file = Join-Path $Output "$label.txt"
    & $control get -Host $Guest -Port $Port -Source "C:\VCTEST\$($logs[$mode])" -Destination $file | Out-Null
    if (Test-Path -LiteralPath $file) { Get-Content -LiteralPath $file } else { "no log came back" }
}
