# Tests "Send report" (VCUPDATE /report) in the QEMU guest, on a throwaway disk, against
# update-server.py on this PC and never the real server: what arrives, that a report is
# not sent twice, and what is said when the server refuses it or does not answer.
# -KeepRunning leaves the guest and server up with VelocityCore installed, to try the
# window by hand. Takes about two minutes. Its builds are for tests only (build\report).
[CmdletBinding()]
param(
    [string]$Cpu = "core2duo",
    [string]$Smp = "2,sockets=1,cores=2,threads=1",
    [ValidateRange(1, 7)][int]$Instance = 2,
    [int]$ServerPort = 8097,
    [switch]$KeepRunning,
    # Uses the build of the last run.
    [switch]$NoBuild
)

$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent $PSScriptRoot
$work = Join-Path $repoRoot "build\report"
$built = Join-Path $work "built"
$site = Join-Path $work "site"
$control = $env:V9X_AGENT_CTL
if (-not $control) { $control = "C:\everything\v9x-remote-agent\scripts\v9xctl.ps1" }
$guest = Join-Path $PSScriptRoot "qemu-guest.ps1"
$to = @{ Host = "127.0.0.1"; Port = 9895 + $Instance }
$installed = 'C:\Program Files\VelocityCore'
$script:failed = 0

function Test-That([bool]$Condition, [string]$What) {
    if ($Condition) { Write-Host "  ok: $What" } else { Write-Host "  FAILED: $What"; $script:failed++ }
}

function Invoke-Guest([string]$Folder, [string]$Program, [string]$Arguments) {
    $answer = & $control exec @to -Application "$Folder\$Program" -Arguments $Arguments `
        -WorkingDirectory $Folder -TimeoutSeconds 120 -Json
    if (-not $answer) { throw "No answer from the guest to $Program" }
    "$answer" | ConvertFrom-Json
}

function Clear-Site {
    Get-ChildItem -LiteralPath $site -File | Remove-Item
}

# Puts a report in the guest, sends it, and looks at the exit code and VCUPDATE.LOG.
function Test-Send([string]$What, [byte[]]$Report, [int]$Code, [string]$Says, [string]$Options = "", [int]$Port = $ServerPort) {
    $file = Join-Path $work "VCREPORT.TXT"
    [IO.File]::WriteAllBytes($file, $Report)
    & $control put @to -Source $file -Destination "$installed\VCREPORT.TXT" | Out-Null
    if ($LASTEXITCODE) { throw "Could not copy the report to the guest" }
    $result = Invoke-Guest $installed "VCUPDATE.EXE" "/report /quiet /server=10.0.2.2:$Port $Options"
    $log = ("$(& $control cat @to -Path "$installed\VCUPDATE.LOG" -Json)" | ConvertFrom-Json).Text
    Write-Host "  | $(($log -split "`r?`n")[1])"
    Test-That ($result.ExitCode -eq $Code -and $log -match $Says) $What
}

# What arrived must be the words, then the report with nothing changed but zero bytes.
function Test-Arrived([byte[]]$Report) {
    $words = "What happened, in the sender's words:`r`nA test & nothing more.`r`nSecond line`r`n`r`n"
    $wanted = [Text.Encoding]::ASCII.GetBytes($words) + @($Report | ForEach-Object { if ($_) { $_ } else { 63 } })
    $got = [IO.File]::ReadAllBytes((Join-Path $site "received.txt"))
    Test-That ([Convert]::ToBase64String($got) -eq [Convert]::ToBase64String([byte[]]$wanted)) `
        "exactly that arrived, $($got.Length) bytes"
    $posts = @(Get-Content -LiteralPath (Join-Path $site "requests.log") | Where-Object { $_ -match '^POST' })
    Test-That ($posts.Count -eq 1 -and $posts[0] -match '^POST /v9update/report\?app=velocitycore&file=VCREPORT\.TXT \|') `
        "once, and the address has nothing about anybody"
}

if (-not $NoBuild) {
    if (Test-Path -LiteralPath $work) { Remove-Item -LiteralPath $work -Recurse -Force }
    "Building"
    & (Join-Path $PSScriptRoot "build.ps1") -TestUpdates -Output $built | Out-Null
}
New-Item -ItemType Directory -Force -Path $site | Out-Null
$server = Start-Process python -WindowStyle Hidden -PassThru -ArgumentList @(
    "`"$(Join-Path $PSScriptRoot 'update-server.py')`"", $ServerPort, "`"$site`"")
$keep = $false
try {
    & $guest start -Cpu $Cpu -Smp $Smp -Instance $Instance
    $deadline = (Get-Date).AddSeconds(240)
    do {
        if ((Get-Date) -gt $deadline) { throw "The guest did not reach the desktop in 240 seconds" }
        Start-Sleep -Seconds 3
        $answer = & $control info @to -Json -ConnectTimeoutSeconds 5 2>$null
    } until ("$answer" -match '"DesktopReady":true')
    Start-Sleep -Seconds 4
    & $control mkdir @to -RemotePath 'C:\VCOLD' | Out-Null
    foreach ($name in "VCSETUP.EXE", "VELCORE.VXD", "VELCORE.INF", "VCPANEL.EXE", "VCUPDATE.EXE", "VCSURVEY.EXE", "VCSURVEY.VXD") {
        & $control put @to -Source (Join-Path $built $name) -Destination "C:\VCOLD\$name" | Out-Null
        if ($LASTEXITCODE) { throw "Could not copy $name to the guest" }
    }
    $result = Invoke-Guest 'C:\VCOLD' "VCSETUP.EXE" "/install"
    if (0, 3 -notcontains $result.ExitCode) { throw "VCSETUP /install failed: $($result.ExitCode)" }
    if ($KeepRunning) {
        Clear-Site
        "The guest is on port $($to.Port), the server is process $($server.Id). In the guest, run"
        "  $installed\VCUPDATE.EXE /report /server=10.0.2.2:$ServerPort"
        $keep = $true
        return
    }

    # The panel's own report, then one of 50 KB with a zero byte and letters above 127.
    $result = Invoke-Guest $installed "VCPANEL.EXE" "/report"
    & $control get @to -Source "$installed\VCREPORT.TXT" -Destination (Join-Path $work "panel.txt") | Out-Null
    $usual = [IO.File]::ReadAllBytes((Join-Path $work "panel.txt"))
    Test-That ($result.ExitCode -eq 0 -and $usual.Length -gt 1000) "the panel writes a report"
    $large = New-Object byte[] 50000
    for ($i = 0; $i -lt $large.Length; $i++) { $large[$i] = if ($i % 80 -eq 78) { 13 } elseif ($i % 80 -eq 79) { 10 } else { 33 + $i % 90 } }
    $large[100] = 0
    $large[200] = 0xE9

    foreach ($way in "", "/winsock") {
        "===== sent $(if ($way) { 'with Winsock' } else { 'with WinInet' })"
        Clear-Site
        Test-Send "the panel's report" $usual 0 "Report sent, code V9X-4F7K2Q" $way
        Test-Arrived $usual
        Clear-Site
        Test-Send "a large one" $large 0 "Report sent, code V9X-4F7K2Q" $way
        Test-Arrived $large
        # The report has arrived, so sending it again would make a second one.
        Clear-Site
        Set-Content -LiteralPath (Join-Path $site "silent") -Value "silent"
        Test-Send "no answer after it arrived" $usual 1 "did not confirm the report. It may have arrived" $way
        Test-Arrived $usual
    }

    "===== not taken"
    Clear-Site
    [IO.File]::WriteAllText((Join-Path $site "answer.txt"), "429`r`n[report]`r`nstatus=error`r`nmessage=Too many reports from this connection today. Try again tomorrow.`r`n")
    Test-Send "the server says why" $usual 1 "did not take the report. Too many reports from this connection today"
    [IO.File]::WriteAllText((Join-Path $site "answer.txt"), "200`r`n<html>Welcome to this hotel's network</html>`r`n")
    Test-Send "an answer from something else" $usual 1 "did not confirm the report"
    [IO.File]::WriteAllText((Join-Path $site "answer.txt"), "200`r`n[report]`r`nstatus=ok`r`nreport=<script>`r`n")
    Test-Send "a code that is not one" $usual 1 "gave no code"
    Test-Send "no server there" $usual 1 "could not be reached, so nothing was sent" "" ($ServerPort + 10)
} finally {
    if (-not $keep) {
        & $guest stop -Instance $Instance
        Stop-Process -Id $server.Id -ErrorAction SilentlyContinue
    }
}
if ($script:failed) { "FAILED: $($script:failed)" } else { "PASSED" }
exit $script:failed
