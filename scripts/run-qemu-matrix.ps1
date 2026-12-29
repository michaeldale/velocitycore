# Boots the QEMU guest once per processor layout and runs the survey, or our tests.
[CmdletBinding()]
param(
    [string[]]$Only = @(),
    # Run the driver's start and stop tests instead of the survey.
    [switch]$Cores,
    # Run the job and core thread tests instead.
    [switch]$Jobs,
    # With -Jobs: the test programs of 0.1.0, to check that interface version 1 still holds.
    [switch]$Released,
    # With -Jobs: the VCTEST built with GCC by build-mingw.ps1.
    [switch]$MinGW,
    [int]$Cycles = 1000,
    # 1 to 7: on another guest, so that runs with different -Only can go side by side.
    # Give each no more than its share of the processor, or timed tests may fail.
    [int]$Instance = 0
)

$ErrorActionPreference = "Stop"
if (($Released -or $MinGW) -and -not $Jobs) { throw "-Released and -MinGW go with -Jobs" }
$repoRoot = Split-Path -Parent $PSScriptRoot
$control = $env:V9X_AGENT_CTL
if (-not $control) { $control = "C:\everything\v9x-remote-agent\scripts\v9xctl.ps1" }
$guest = Join-Path $PSScriptRoot "qemu-guest.ps1"
$port = 9895 + $Instance
$survey = Join-Path $PSScriptRoot "run-survey.ps1"

# QEMU's MP table lists one processor per socket. With ACPI off, only a layout
# with one core per socket shows every processor to code that reads the table.
$layouts = @(
    @{ Name = "1cpu"; Cpu = "pentium2"; Smp = "1"; Cores = 0 }
    @{ Name = "4cores"; Cpu = "pentium2"; Smp = "4" }
    @{ Name = "4sockets"; Cpu = "pentium2"; Smp = "4,sockets=4,cores=1,threads=1" }
    @{ Name = "atom-n270-1c2t"; Cpu = "n270"; Smp = "2,sockets=1,cores=1,threads=2"; Cores = 0; Threads = $true }
    @{ Name = "core2duo-2c"; Cpu = "core2duo"; Smp = "2,sockets=1,cores=2,threads=1" }
    @{ Name = "nehalem-2c4t"; Cpu = "Nehalem"; Smp = "4,sockets=1,cores=2,threads=2"; Threads = $true }
    @{ Name = "4cores-acpi"; Cpu = "pentium2"; Smp = "4"; Machine = "pc" }
    @{ Name = "amd-phenom-4c"; Cpu = "phenom"; Smp = "4,sockets=1,cores=4,threads=1"; Mwait = $true }
)
foreach ($layout in $layouts) {
    if ($Only.Count -and $Only -notcontains $layout.Name) { continue }
    "######## $($layout.Name): -cpu $($layout.Cpu) -smp $($layout.Smp)"
    $machine = $layout.Machine; if (-not $machine) { $machine = "pc,acpi=off" }
    & $guest start -Cpu $layout.Cpu -Smp $layout.Smp -Machine $machine -Instance $Instance | Out-Null
    $deadline = (Get-Date).AddSeconds(240)
    $ready = $false
    while (-not $ready -and (Get-Date) -lt $deadline) {
        Start-Sleep -Seconds 6
        $answer = & $control info -Host 127.0.0.1 -Port $port -Json -ConnectTimeoutSeconds 5 2>$null
        $ready = "$answer" -match '"DesktopReady":true'
    }
    if ($ready) {
        Start-Sleep -Seconds 4
        $folder = Join-Path $repoRoot "build\results\qemu-$($layout.Name)"
        if ($Jobs) {
            # A wrong driver throws: every layout has the same disk, so stop there.
            try { & (Join-Path $PSScriptRoot "run-jobs.ps1") -Port $port -Released:$Released -MinGW:$MinGW } finally { & $guest stop -Instance $Instance | Out-Null }
            Start-Sleep -Seconds 3
            continue
        }
        if ($Cores) {
            $tests = @("", "/break", "/cycles $Cycles")
            if ($layout.Cores -eq 0) { $tests = @("") } # expected: nothing to start
            if ($layout.Mwait) { $tests += "/mwait", "/mwait /cycles $Cycles" }
            if ($layout.Threads) { $tests += "/all", "/all /cycles $Cycles" }
            try { & (Join-Path $PSScriptRoot "run-cores.ps1") -Port $port -Tests $tests } finally { & $guest stop -Instance $Instance | Out-Null }
            Start-Sleep -Seconds 3
            continue
        }
        & $survey -Port $port -Output (Join-Path $folder "survey.txt")
    } else {
        "guest did not reach the desktop in 240 seconds"
    }
    & $guest stop -Instance $Instance | Out-Null
    Start-Sleep -Seconds 3
}
