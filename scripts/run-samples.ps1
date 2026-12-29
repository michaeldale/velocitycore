# Runs the small samples in the QEMU guest, on a throwaway disk: with the driver
# and other cores, then with the driver removed. What they make must be the same
# both ways, and with the driver they must have used another core. Takes about two
# minutes.
[CmdletBinding()]
param(
    [string]$Cpu = "core2duo",
    [string]$Smp = "4,sockets=1,cores=4,threads=1",
    [ValidateRange(1, 7)][int]$Instance = 1,
    [switch]$MinGW, # BLUR and MIXER as build-mingw.ps1 made them
    # For test-sdk.ps1: other folders for the samples, and for the driver with its setup.
    [string]$Samples,
    [string]$Package
)

$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent $PSScriptRoot
if (-not $Package) { $Package = Join-Path $repoRoot "build\package" }
if (-not $Samples) { $Samples = Join-Path $repoRoot "build\samples" }
$control = $env:V9X_AGENT_CTL
if (-not $control) { $control = "C:\everything\v9x-remote-agent\scripts\v9xctl.ps1" }
$guest = Join-Path $PSScriptRoot "qemu-guest.ps1"
$to = @{ Host = "127.0.0.1"; Port = 9895 + $Instance }
$script:failed = 0

function Test-That([bool]$Condition, [string]$What) {
    if ($Condition) { "  ok: $What" } else { "  FAILED: $What"; $script:failed++ }
}

function Wait-Desktop {
    $deadline = (Get-Date).AddSeconds(240)
    while ((Get-Date) -lt $deadline) {
        Start-Sleep -Seconds 3
        $answer = & $control info @to -Json -ConnectTimeoutSeconds 5 2>$null
        if ("$answer" -match '"DesktopReady":true') { Start-Sleep -Seconds 4; return }
    }
    throw "The guest did not reach the desktop in 240 seconds"
}

function Send-File([string]$Source, [string]$Destination) {
    & $control put @to -Source $Source -Destination $Destination | Out-Null
    if ($LASTEXITCODE) { throw "Could not copy $Source to the guest" }
}

function Invoke-Guest([string]$Folder, [string]$Program, [string]$Arguments) {
    $answer = & $control exec @to -Application "$Folder\$Program" -Arguments $Arguments `
        -WorkingDirectory $Folder -TimeoutSeconds 120 -Json
    if (-not $answer) { throw "No answer from the guest to $Program" }
    "$answer" | ConvertFrom-Json
}

function Get-GuestHash([string]$Path) {
    $answer = & $control hash @to -Path $Path -Json
    if ("$answer" -notmatch '[0-9A-Fa-f]{64}') { throw "Could not hash $Path in the guest" }
    $Matches[0].ToUpper()
}

& $guest start -Cpu $Cpu -Smp $Smp -Instance $Instance
try {
    Wait-Desktop
    foreach ($folder in 'C:\VCTEST', 'C:\SAMPLES') { & $control mkdir @to -RemotePath $folder | Out-Null }
    foreach ($name in "VCSETUP.EXE", "VELCORE.VXD", "VELCORE.INF") {
        Send-File (Join-Path $package $name) "C:\VCTEST\$name"
    }
    foreach ($name in "BLUR.EXE", "MIXER.EXE", "DRVJOB.EXE", "DRVJOB.VXD") {
        $from = if ($MinGW -and $name -match "^(BLUR|MIXER)") { Join-Path $repoRoot "build\mingw" } else { $samples }
        Send-File (Join-Path $from $name) "C:\SAMPLES\$name"
    }
    $result = Invoke-Guest 'C:\VCTEST' "VCSETUP.EXE" "/driver"
    if (0, 3 -notcontains $result.ExitCode) { throw "VCSETUP /driver failed: $($result.ExitCode)" }
    if ($result.ExitCode -eq 3) { # another build was loaded
        $answer = & $control reboot @to -WaitSeconds 120 -Json
        if ("$answer" -notmatch '"Success":true') { throw "The guest did not restart. Is a window in its way?" }
        Wait-Desktop
    }
    & (Join-Path $PSScriptRoot "check-driver.ps1") -Guest $to.Host -Port $to.Port -Package $package

    $made = @{}
    foreach ($with in $true, $false) {
        if ($with) { "===== with the driver" } else {
            "===== without it"
            $result = Invoke-Guest 'C:\VCTEST' "VCSETUP.EXE" "/remove"
            Test-That ($result.ExitCode -eq 0) "the driver is removed"
        }
        $made[$with] = foreach ($sample in @(
                @{ Name = "BLUR"; Makes = "BLUR.BMP"; Shared = '[1-9]\d* other cores' },
                @{ Name = "MIXER"; Makes = "MIXER.WAV"; Shared = ' 0 mixed by the program itself, the rest on another core' },
                @{ Name = "DRVJOB"; Shared = 'on another core' })) {
            $result = Invoke-Guest 'C:\SAMPLES' "$($sample.Name).EXE" ""
            $text = "$($result.Stdout)".Trim()
            Write-Host "  | $text"
            if ($sample.Makes) { Get-GuestHash "C:\SAMPLES\$($sample.Makes)" }
            else { if ($text -match 'sum is ([0-9A-F]{8})') { $Matches[1] } else { "no sum" } }
            Write-Host ((Test-That ($result.ExitCode -eq 0) "$($sample.Name) found its own result right") -join "`n")
            Write-Host ((Test-That (($text -match $sample.Shared) -eq $with) "$($sample.Name) $(if ($with) { 'used' } else { 'did without' }) another core") -join "`n")
        }
    }
    "===== compared"
    for ($i = 0; $i -lt 3; $i++) {
        Test-That ($made[$true][$i] -and $made[$true][$i] -eq $made[$false][$i]) `
            "$(("BLUR.BMP", "MIXER.WAV", "DRVJOB's sum")[$i]) is the same both ways: $($made[$true][$i])"
    }
} finally {
    & $guest stop -Instance $Instance
}
if ($script:failed) { "FAILED: $($script:failed)" } else { "PASSED" }
exit $script:failed
