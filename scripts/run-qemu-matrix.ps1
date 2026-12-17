# Boots the QEMU guest once per processor layout and runs the reference tests.
[CmdletBinding()]
param(
    [string[]]$Only = @(),
    # Only run the survey, not Glidulator's tests.
    [switch]$SurveyOnly,
    # Run our own driver's start and stop tests instead of Glidulator's.
    [switch]$Cores,
    # Run the job and core thread tests instead.
    [switch]$Jobs,
    [int]$Cycles = 1000
)

$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent $PSScriptRoot
$control = $env:V9X_AGENT_CTL
if (-not $control) { $control = "C:\everything\v9x-remote-agent\scripts\v9xctl.ps1" }
$guest = Join-Path $PSScriptRoot "qemu-guest.ps1"
$survey = Join-Path $PSScriptRoot "run-survey.ps1"
$reference = Join-Path $PSScriptRoot "run-glsmp-reference.ps1"

# QEMU's MP table lists one processor per socket. With ACPI off, only a layout
# with one core per socket shows every processor to code that reads the table.
$layouts = @(
    @{ Name = "1cpu"; Cpu = "pentium2"; Smp = "1"; Cores = 0; Modes = @("") }
    @{ Name = "4cores"; Cpu = "pentium2"; Smp = "4"; Modes = @("", "run", "switch") }
    @{ Name = "4sockets"; Cpu = "pentium2"; Smp = "4,sockets=4,cores=1,threads=1"; Modes = @("", "run", "switch") }
    @{ Name = "atom-n270-1c2t"; Cpu = "n270"; Smp = "2,sockets=1,cores=1,threads=2"; Cores = 0; Threads = $true; Modes = @("", "run", "ht-run") }
    @{ Name = "core2duo-2c"; Cpu = "core2duo"; Smp = "2,sockets=1,cores=2,threads=1"; Modes = @("", "run", "switch") }
    @{ Name = "nehalem-2c4t"; Cpu = "Nehalem"; Smp = "4,sockets=1,cores=2,threads=2"; Threads = $true; Modes = @("", "run", "ht-run") }
    @{ Name = "4cores-acpi"; Cpu = "pentium2"; Smp = "4"; Machine = "pc"; Modes = @("") }
    @{ Name = "amd-phenom-4c"; Cpu = "phenom"; Smp = "4,sockets=1,cores=4,threads=1"; Mwait = $true; Modes = @("", "run", "ht-run") }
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
        if ($Jobs) {
            & (Join-Path $PSScriptRoot "run-jobs.ps1")
            & $guest stop | Out-Null
            Start-Sleep -Seconds 3
            continue
        }
        if ($Cores) {
            $tests = @("", "/break", "/cycles $Cycles")
            if ($layout.Cores -eq 0) { $tests = @("") } # expected: nothing to start
            if ($layout.Mwait) { $tests += "/mwait", "/mwait /cycles $Cycles" }
            if ($layout.Threads) { $tests += "/all", "/all /cycles $Cycles" }
            & (Join-Path $PSScriptRoot "run-cores.ps1") -Tests $tests
            & $guest stop | Out-Null
            Start-Sleep -Seconds 3
            continue
        }
        & $survey -Output (Join-Path $folder "survey.txt")
        if (-not $SurveyOnly) {
            & $reference -Output $folder -Modes $layout.Modes |
                Where-Object { $_ -match '^(=====|START: (status|usable)|STATUS: alive|WATCH|DONE|FAULT: run|STOP|RESULT|CreateFile|no log)|"ExitCode":[^0]|"Success":false' }
        }
    } else {
        "guest did not reach the desktop in 240 seconds"
    }
    & $guest stop | Out-Null
    Start-Sleep -Seconds 3
}
