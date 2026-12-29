# Tests VCUPDATE in the QEMU guest, on a throwaway disk, against update-server.py on this
# PC and never the real server. Builds this version and one that is a patch newer, both
# trusting the public test key, installs the first, and has it offered releases that are
# wrong in one way each, which it must refuse without changing a file. Then it must update
# to the newer one, and that must refuse to be given the same release again.
# -KeepRunning leaves the guest and server up, with the old version, before the update, to
# try the window by hand. Stop them with qemu-guest.ps1 stop and the process it names.
# Takes about five minutes. It leaves test builds in build\update, not build\package.
[CmdletBinding()]
param(
    [string]$Cpu = "core2duo",
    [string]$Smp = "2,sockets=1,cores=2,threads=1",
    [ValidateRange(1, 7)][int]$Instance = 1,
    [int]$ServerPort = 8098,
    [switch]$KeepRunning,
    # Uses the two builds of the last run.
    [switch]$NoBuild
)

$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent $PSScriptRoot
$work = Join-Path $repoRoot "build\update"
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

function Wait-Desktop {
    $deadline = (Get-Date).AddSeconds(240)
    while ((Get-Date) -lt $deadline) {
        Start-Sleep -Seconds 3
        $answer = & $control info @to -Json -ConnectTimeoutSeconds 5 2>$null
        if ("$answer" -match '"DesktopReady":true') { Start-Sleep -Seconds 4; return }
    }
    throw "The guest did not reach the desktop in 240 seconds"
}

function Invoke-Guest([string]$Folder, [string]$Program, [string]$Arguments) {
    $answer = & $control exec @to -Application "$Folder\$Program" -Arguments $Arguments `
        -WorkingDirectory $Folder -TimeoutSeconds 180 -Json
    if (-not $answer) { throw "No answer from the guest to $Program" }
    "$answer" | ConvertFrom-Json
}

function Read-Guest([string]$Path) {
    $answer = & $control cat @to -Path $Path -Json
    if ($answer) { ("$answer" | ConvertFrom-Json).Text } else { "" }
}

function Get-GuestHash([string]$Path) {
    $answer = & $control hash @to -Path $Path -Json
    if ("$answer" -notmatch '[0-9A-Fa-f]{64}') { throw "Could not hash $Path in the guest" }
    $Matches[0].ToUpper()
}

$files = "VCSETUP.EXE", "VELCORE.VXD", "VELCORE.INF", "VCPANEL.EXE", "VCUPDATE.EXE", "VCTEST.EXE"
$watched = @{ "C:\WINDOWS\SYSTEM\VELCORE.VXD" = "VELCORE.VXD"; "$installed\VCPANEL.EXE" = "VCPANEL.EXE"
    "$installed\VCUPDATE.EXE" = "VCUPDATE.EXE"; "$installed\VCSETUP.EXE" = "VCSETUP.EXE" }

# Whether every installed file is the one of that build.
function Test-Installed([string]$Build) {
    foreach ($path in $watched.Keys) {
        $wanted = (Get-FileHash -Algorithm SHA256 -LiteralPath (Join-Path $work "$Build\$($watched[$path])")).Hash
        if ((Get-GuestHash $path) -ne $wanted) { return $false }
    }
    $true
}

# What the server offers: the version it names, and the one the signed file is about.
function Set-Offer([string]$Status, [string]$Latest, [string]$Signed) {
    Get-ChildItem -LiteralPath $site -File | Where-Object { $_.Name -ne "requests.log" } | Remove-Item
    $zip = Join-Path $site "VelocityCore-$Signed-win32.zip"
    Copy-Item -LiteralPath (Join-Path $work "new.zip") -Destination $zip
    & (Join-Path $PSScriptRoot "sign-release.ps1") -Zip $zip -Version $Signed -Build "test" -TestKey | Out-Null
    Move-Item -LiteralPath $zip -Destination (Join-Path $site "package.zip")
    # The host in the addresses is one that does not exist: VCUPDATE must not use it.
    $reply = @("[update]", "status=$Status", "app=velocitycore", "channel=beta", "latest=$Latest",
        "notes=http://elsewhere.invalid/v9update/notes/velocitycore/$Latest",
        "signed=http://elsewhere.invalid/v9update/signed/velocitycore/$Latest", "", "[package]", "family=win32",
        "file=velocitycore-$Latest-win32.zip",
        "url=http://elsewhere.invalid/v9update/get/1/velocitycore-$Latest-win32.zip", "") -join "`r`n"
    [IO.File]::WriteAllText((Join-Path $site "check.txt"), $reply, [Text.Encoding]::ASCII)
    [IO.File]::WriteAllText((Join-Path $site "notes.txt"), "Notes for $Latest`r`n`r`n- One change`r`n", [Text.Encoding]::ASCII)
}

function Edit-Byte([string]$Name, [int]$At) {
    $path = Join-Path $site $Name
    $bytes = [IO.File]::ReadAllBytes($path)
    $bytes[$At] = $bytes[$At] -bxor 1
    [IO.File]::WriteAllBytes($path, $bytes)
}

function Test-Check([string]$What, [int]$Code, [string]$Says, [string]$Options = "", [int]$Port = $ServerPort) {
    $result = Invoke-Guest $installed "VCUPDATE.EXE" "/quiet /server=10.0.2.2:$Port $Options"
    $log = Read-Guest "$installed\VCUPDATE.LOG"
    Write-Host "  | $(($log -split "`r?`n")[1])"
    Test-That ($result.ExitCode -eq $Code -and $log -match $Says) $What
}

# ---- the two builds

$header = Get-Content -Raw -LiteralPath (Join-Path $repoRoot "include\velocitycore\build.h")
if ($header -notmatch 'VC_VERSION_STRING\s+"(\d+)\.(\d+)\.(\d+)"') { throw "No version in build.h" }
$old = "$($Matches[1]).$($Matches[2]).$($Matches[3])"
$new = "$($Matches[1]).$($Matches[2]).$([int]$Matches[3] + 1)"
if (-not $NoBuild) {
    if (Test-Path -LiteralPath $work) { Remove-Item -LiteralPath $work -Recurse -Force }
    New-Item -ItemType Directory -Force -Path $site | Out-Null
    "Building $old and $new"
    & (Join-Path $PSScriptRoot "build.ps1") -TestUpdates -Output (Join-Path $work "old") | Out-Null
    & (Join-Path $PSScriptRoot "build.ps1") -TestUpdates -Version $new -Output (Join-Path $work "new") | Out-Null
    $folder = Join-Path $work "zip\VelocityCore"
    New-Item -ItemType Directory -Force -Path $folder | Out-Null
    foreach ($name in $files) { Copy-Item -LiteralPath (Join-Path $work "new\$name") -Destination $folder }
    Compress-Archive -LiteralPath $folder -DestinationPath (Join-Path $work "new.zip")
}

$server = Start-Process python -WindowStyle Hidden -PassThru -ArgumentList @(
    "`"$(Join-Path $PSScriptRoot 'update-server.py')`"", $ServerPort, "`"$site`"")
$keep = $false
try {
    Set-Offer "current" $old $old
    $reply = Invoke-WebRequest -UseBasicParsing "http://127.0.0.1:$ServerPort/v9update/check"
    if ("$($reply.Content)" -notmatch "status=current") { throw "The test server does not answer" }
    & $guest start -Cpu $Cpu -Smp $Smp -Instance $Instance
    Wait-Desktop
    & $control mkdir @to -RemotePath 'C:\VCOLD' | Out-Null
    foreach ($name in $files) {
        & $control put @to -Source (Join-Path $work "old\$name") -Destination "C:\VCOLD\$name" | Out-Null
        if ($LASTEXITCODE) { throw "Could not copy $name to the guest" }
    }
    $result = Invoke-Guest 'C:\VCOLD' "VCSETUP.EXE" "/install"
    if (0, 3 -notcontains $result.ExitCode) { throw "VCSETUP /install failed: $($result.ExitCode)" }
    Test-That (Test-Installed "old") "$old is installed"

    if ($KeepRunning) {
        Set-Offer "update" $new $new
        "The guest is on port $($to.Port), the server is process $($server.Id). In the guest, run"
        "  $installed\VCUPDATE.EXE /server=10.0.2.2:$ServerPort"
        $keep = $true
        return
    }

    "===== nothing to do"
    Test-Check "no newer version, with WinInet" 0 "newest version"
    Test-Check "no newer version, with Winsock" 0 "newest version" "/winsock"
    Test-Check "no server there" 1 "could not be reached" "" ($ServerPort + 1)

    "===== releases to refuse"
    Set-Offer "update" $new $new
    Edit-Byte "SIGNED.TXT" 60
    Test-Check "the signed file was changed" 1 "signature of the new version is wrong"
    Set-Offer "update" $new $old
    Test-Check "a genuine file of the same version, said to be newer" 1 "not newer"
    foreach ($way in "", "/winsock") {
        Set-Offer "update" $new $new
        Edit-Byte "package.zip" 5000
        Test-Check "the package was changed $way" 1 "not the one that was signed" $way
        Set-Offer "update" $new $new
        Set-Content -LiteralPath (Join-Path $site "cut") -Value "cut"
        Test-Check "the download ended half way $way" 1 "did not finish|not the one that was signed" $way
    }
    Set-Offer "update" $new $new
    [IO.File]::AppendAllText((Join-Path $site "package.zip"), "more")
    Test-Check "the package is longer than signed" 1 "not the one that was signed"
    Set-Offer "update" $new $new
    Remove-Item -LiteralPath (Join-Path $site "SIGNED.TXT")
    Test-Check "there is no signed file" 1 "could not be downloaded"
    Test-That (Test-Installed "old") "no installed file has changed"

    "===== the update"
    Set-Offer "update" $new $new
    Test-Check "$new is downloaded and its setup started" 2 "Setup was started"
    & $control wait-process @to -Name VCSETUP.EXE -WaitSeconds 60 | Out-Null
    Start-Sleep -Seconds 2
    $setup = Read-Guest 'C:\WINDOWS\TEMP\VCUPDATE\VCSETUP.LOG'
    Test-That ($setup -match "Result: done") "its setup says it is done"
    Test-That (Test-Installed "new") "every installed file is the new one"
    $answer = & $control reboot @to -WaitSeconds 120 -Json
    if ("$answer" -notmatch '"Success":true') { throw "The guest did not restart. Is a window in its way?" }
    Wait-Desktop
    [void](Invoke-Guest $installed "VCSETUP.EXE" "/list")
    $listing = Read-Guest "$installed\VCSETUP.LOG"
    Test-That ($listing -match "Loaded driver: VelocityCore $([regex]::Escape($new)) " -and
        $listing -match "The loaded driver is the build on disk") "after a restart Windows runs the new driver"
    Test-Check "the new version refuses the same release" 1 "not newer"

    "===== removal"
    $result = Invoke-Guest 'C:\VCOLD' "VCSETUP.EXE" "/remove"
    Test-That ($result.ExitCode -eq 0) "VelocityCore is removed"
    $answer = & $control list @to -RemotePath 'C:\Program Files' -Json
    Test-That ("$answer" -match '"Name"' -and "$answer" -notmatch 'VelocityCore') "its folder is gone, with the update log"

    "===== what was sent"
    $sent = @(Get-Content -LiteralPath (Join-Path $site "requests.log") | Where-Object { $_ -match 'VCUPDATE|/check\?' } |
        Where-Object { $_ -match '/check' } | Select-Object -Unique)
    $sent | ForEach-Object { "  | $_" }
    $only = "^GET /v9update/check\?app=velocitycore&version=($([regex]::Escape($old))|$([regex]::Escape($new)))&family=win32&channel=(beta|stable) \| VCUPDATE/\S+ \(Win9x\)$"
    Test-That ($sent.Count -and -not ($sent | Where-Object { $_ -notmatch $only })) "only the version was sent"
} finally {
    if (-not $keep) {
        & $guest stop -Instance $Instance
        Stop-Process -Id $server.Id -ErrorAction SilentlyContinue
    }
}
if ($script:failed) { "FAILED: $($script:failed)" } else { "PASSED" }
exit $script:failed
