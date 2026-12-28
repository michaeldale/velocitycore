# Tests that the driver leaves the cores alone while w9xSMP has them. Boots the
# QEMU guest on a throwaway disk, installs the build there, and puts VCBLOCK.COM
# in AUTOEXEC.BAT. That leaves a made-up w9xSMP block in DOS memory: first one in
# use, then one that stopped. QEMU shows whether an interrupt reached the other
# cores: INIT resets their registers, so they must be the same before and after.
# This is not w9xSMP itself, which has not been run here. Takes about four minutes.
[CmdletBinding()]
param(
    [string]$Cpu = "pentium2",
    [string]$Smp = "4,sockets=4,cores=1,threads=1",
    [int]$Instance = 1
)

$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent $PSScriptRoot
$package = Join-Path $repoRoot "build\package"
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
        Start-Sleep -Seconds 6
        $answer = & $control info @to -Json -ConnectTimeoutSeconds 5 2>$null
        if ("$answer" -match '"DesktopReady":true') { Start-Sleep -Seconds 4; return }
    }
    throw "The guest did not reach the desktop in 240 seconds"
}

function Send-File([string]$Source, [string]$Destination) {
    & $control put @to -Source $Source -Destination $Destination | Out-Null
    if ($LASTEXITCODE) { throw "Could not copy $Source to the guest" }
}

function Invoke-Guest([string]$Program, [string]$Arguments) {
    $answer = & $control exec @to -Application "C:\VCTEST\$Program" -Arguments $Arguments `
        -WorkingDirectory 'C:\VCTEST' -TimeoutSeconds 120 -Json
    if (-not $answer) { throw "No answer from the guest to $Program" }
    "$answer" | ConvertFrom-Json
}

function Read-Guest([string]$Path) {
    $answer = & $control cat @to -Path $Path -Json
    if (-not $answer) { throw "Could not read $Path in the guest" }
    ("$answer" | ConvertFrom-Json).Text
}

# EIP, CS and the control registers of every processor but the first. Read from
# QEMU, so nothing in the guest has a part in it.
function Get-OtherCores {
    $client = New-Object Net.Sockets.TcpClient("127.0.0.1", (55595 + $Instance))
    try {
        $stream = $client.GetStream()
        $stream.ReadTimeout = 1500
        $bytes = [Text.Encoding]::ASCII.GetBytes("info registers -a`n")
        Start-Sleep -Milliseconds 300
        $stream.Write($bytes, 0, $bytes.Length)
        $text = New-Object Text.StringBuilder
        $buffer = New-Object byte[] 65536
        try {
            while (($count = $stream.Read($buffer, 0, $buffer.Length)) -gt 0) {
                [void]$text.Append([Text.Encoding]::ASCII.GetString($buffer, 0, $count))
            }
        } catch [IO.IOException] { } # nothing more came: that was all
    } finally { $client.Close() }
    $parts = $text.ToString() -split 'CPU#(?=\d)' | Where-Object { $_ -match '^[1-9]' }
    foreach ($part in $parts) {
        $eip = if ($part -match 'EIP=([0-9a-f]+)') { $Matches[1] }
        $segment = if ($part -match '(?m)^CS =([0-9a-f]+ [0-9a-f]+)') { $Matches[1] }
        $esp = if ($part -match 'ESP=([0-9a-f]+)') { $Matches[1] }
        $cr = if ($part -match 'CR0=([0-9a-f]+)') { $Matches[1] }
        "core $($part.Substring(0, 1)): CS $segment, EIP $eip, ESP $esp, CR0 $cr"
    }
}

$other = "GLSMP, smp.vxd, APEMU or w9xSMP"
& $guest start -Cpu $Cpu -Smp $Smp -Instance $Instance
try {
    Wait-Desktop
    & $control mkdir @to -RemotePath 'C:\VCTEST' | Out-Null
    foreach ($name in "VCCORES.EXE", "VCTEST.EXE", "VCTESTD.VXD", "VELCORE.VXD", "VELCORE.INF", "VCSETUP.EXE", "VCPANEL.EXE",
        "VCSURVEY.EXE", "VCSURVEY.VXD") {
        Send-File (Join-Path $package $name) "C:\VCTEST\$name"
    }
    Send-File (Join-Path $repoRoot "build\work\VCBLOCK.COM") 'C:\VCTEST\VCBLOCK.COM'
    $result = Invoke-Guest "VCSETUP.EXE" "/driver"
    if (0, 3 -notcontains $result.ExitCode) { throw "VCSETUP /driver failed: $($result.ExitCode)" }
    $old = ""
    try { $old = Read-Guest 'C:\AUTOEXEC.BAT' } catch { "The guest has no AUTOEXEC.BAT" }

    foreach ($case in @(
            @{ Name = "cores in use"; Arguments = ""; Free = $false },
            @{ Name = "cores stopped"; Arguments = " S"; Free = $true })) {
        "===== $($case.Name)"
        $batch = Join-Path $repoRoot "build\work\AUTOEXEC.BAT"
        $lines = $old.TrimEnd() + "`r`nC:\VCTEST\VCBLOCK.COM$($case.Arguments) > C:\VCTEST\BLOCK.TXT`r`n"
        [IO.File]::WriteAllText($batch, $lines.TrimStart(), [Text.Encoding]::ASCII)
        Send-File $batch 'C:\AUTOEXEC.BAT'
        $answer = & $control reboot @to -WaitSeconds 120 -Json
        if ("$answer" -notmatch '"Success":true') { throw "The guest did not restart. Is a window in its way?" }
        Wait-Desktop
        & (Join-Path $PSScriptRoot "check-driver.ps1") -Guest $to.Host -Port $to.Port -Package $package
        $block = (Read-Guest 'C:\VCTEST\BLOCK.TXT').Trim()
        "  $block"
        Test-That ($block -match 'block at [0-9A-F]{2}000$') "the block is in DOS memory"

        $before = @(Get-OtherCores)
        $result = Invoke-Guest "VCCORES.EXE" "/load"
        $after = @(Get-OtherCores)
        $result.Stdout.Trim() -split "`r?`n" | ForEach-Object { "  | $_" }
        $before | ForEach-Object { "  before: $_" }
        $after | ForEach-Object { "  after:  $_" }
        Test-That ($before.Count -ge 1) "QEMU shows the other cores"
        $same = ($before -join "`n") -eq ($after -join "`n")
        if ($case.Free) {
            Test-That ($result.ExitCode -eq 0) "the cores start"
            Test-That (-not $same) "QEMU sees the difference when they do"
        } else {
            Test-That ($result.ExitCode -eq 1 -and $result.Stdout -match "Start: $([regex]::Escape($other)) has the cores") "the start is refused, with the reason"
            Test-That $same "nothing reached the other cores"
            $result = Invoke-Guest "VCTEST.EXE" "/load"
            $result.Stdout.Trim() -split "`r?`n" | ForEach-Object { "  | $_" }
            Test-That ($result.ExitCode -eq 2 -and $result.Stdout -match 'another multi-core driver is loaded') "a program's work still runs, on core 0"
            [void](Invoke-Guest "VCPANEL.EXE" "/report")
            $line = (Read-Guest 'C:\VCTEST\VCREPORT.TXT') -split "`r?`n" | Where-Object { $_ -match '^Driver ' }
            "  | $line"
            Test-That ("$line" -match [regex]::Escape("in use by $other")) "the panel's report says why"
            Test-That (($before -join "`n") -eq (@(Get-OtherCores) -join "`n")) "and nothing reached the other cores"
        }
    }
} finally {
    & $guest stop -Instance $Instance
}
if ($script:failed) { "FAILED: $($script:failed)" } else { "PASSED" }
exit $script:failed
