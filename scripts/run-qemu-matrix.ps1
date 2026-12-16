# Boots the QEMU guest once per processor layout and runs the reference tests.
[CmdletBinding()]
param(
    [string[]]$Only = @(),
    # Only run the survey, not Glidulator's tests.
    [switch]$SurveyOnly
)

$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent $PSScriptRoot
$control = $env:V9X_AGENT_CTL
if (-not $control) { $control = "C:\everything\v9x-remote-agent\scripts\v9xctl.ps1" }
$guest = Join-Path $PSScriptRoot "qemu-guest.ps1"
$survey = Join-Path $PSScriptRoot "run-survey.ps1"
$tests = Join-Path $PSScriptRoot "run-glsmp-reference.ps1"

$layouts = @(
    @{ Name = "1cpu"; Cpu = "pentium2"; Smp = "1"; Modes = @("") }
    @{ Name = "4cores"; Cpu = "pentium2"; Smp = "4"; Modes = @("", "run", "switch") }
    @{ Name = "4sockets"; Cpu = "pentium2"; Smp = "4,sockets=4,cores=1,threads=1"; Modes = @("") }
    @{ Name = "atom-n270-1c2t"; Cpu = "n270"; Smp = "2,sockets=1,cores=1,threads=2"; Modes = @("", "run", "ht-run") }
    @{ Name = "core2duo-2c"; Cpu = "core2duo"; Smp = "2,sockets=1,cores=2,threads=1"; Modes = @("", "run", "switch") }
    @{ Name = "nehalem-2c4t"; Cpu = "Nehalem"; Smp = "4,sockets=1,cores=2,threads=2"; Modes = @("", "run", "ht-run") }
    @{ Name = "4cores-acpi"; Cpu = "pentium2"; Smp = "4"; Machine = "pc"; Modes = @("") }
    @{ Name = "amd-phenom-4c"; Cpu = "phenom"; Smp = "4,sockets=1,cores=4,threads=1"; Modes = @("", "run", "ht-run") }
)
foreach ($layout in $layouts) {
    if ($Only.Count -and $Only -notcontains $layout.Name) { continue }
    "######## $($layout.Name): -cpu $($layout.Cpu) -smp $($layout.Smp)"
    $machine = $layout.Machine; if (-not $machine) { $machine = "pc,acpi=off" }
    & $guest start -Cpu $layout.Cpu -Smp $layout.Smp -Machine $machine | Out-Null
    $deadline = (Get-Date).AddSeconds(240)
    $ready = $false
    while (-not $ready -and (Get-Date) -lt $deadline) {
        Start-Sleep -Seconds 6
        $answer = & $control info -Host 127.0.0.1 -Port 9895 -Json -ConnectTimeoutSeconds 5 2>$null
        $ready = "$answer" -match '"DesktopReady":true'
    }
    if ($ready) {
        Start-Sleep -Seconds 4
        $folder = Join-Path $repoRoot "build\results\qemu-$($layout.Name)"
        & $survey -Output (Join-Path $folder "survey.txt")
        if (-not $SurveyOnly) {
            & $tests -Output $folder -Modes $layout.Modes |
                Where-Object { $_ -match '^(=====|START: (status|usable)|STATUS: alive|WATCH|DONE|FAULT: run|STOP|RESULT|CreateFile|no log)|"ExitCode":[^0]|"Success":false' }
        }
    } else {
        "guest did not reach the desktop in 240 seconds"
    }
    & $guest stop | Out-Null
    Start-Sleep -Seconds 3
}
