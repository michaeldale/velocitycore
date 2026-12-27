# Stops a test run that would use another driver than the one in -Package. The
# test tools use a driver Windows has loaded before the one beside them, so with
# an older one installed they would pass without testing the new one. The run
# scripts call this after their copies and before the first test. It prints the
# driver the tests will use, or throws.
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$Guest,
    [Parameter(Mandatory = $true)][int]$Port,
    [Parameter(Mandatory = $true)][string]$Package
)

$ErrorActionPreference = "Stop"
$control = $env:V9X_AGENT_CTL
if (-not $control) { $control = "C:\everything\v9x-remote-agent\scripts\v9xctl.ps1" }

# The driver carries its build text, which no two builds share (build.ps1).
$file = Join-Path $Package "VELCORE.VXD"
$bytes = [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($file))
if ($bytes -notmatch 'VelocityCore \d+\.\d+\.\d+ [0-9a-f]{8}[0-9a-z-]*') { throw "No build text in $file" }
$wanted = $Matches[0]

# VCSETUP goes over even with -NoCopy, because the check needs one that can answer.
& $control put -Host $Guest -Port $Port -Source (Join-Path $Package "VCSETUP.EXE") `
    -Destination 'C:\VCTEST\VCSETUP.EXE' | Out-Null
if ($LASTEXITCODE) { throw "Could not copy VCSETUP.EXE to the guest" }
$answer = & $control exec -Host $Guest -Port $Port -Application 'C:\VCTEST\VCSETUP.EXE' -Arguments '/list' `
    -WorkingDirectory 'C:\VCTEST' -TimeoutSeconds 60 -Json
$result = $null
if ($answer) { $result = "$answer" | ConvertFrom-Json }
# 3: the loaded driver is not the one on disk, which is no matter here.
if (-not $result -or $result.TimedOut -or (0, 3) -notcontains $result.ExitCode) {
    throw "VCSETUP /list did not run in the guest, so the loaded driver is not known"
}
$answer = & $control cat -Host $Guest -Port $Port -Path 'C:\VCTEST\VCSETUP.LOG' -Json # it prints without -Json
$listing = ""
if ($answer) { $listing = ("$answer" | ConvertFrom-Json).Text }
if ($listing -notmatch '(?m)^\s*Loaded driver: (.+?)\s*$') {
    throw "VCSETUP.LOG does not name the loaded driver"
}
$loaded = $Matches[1]

if ($loaded -eq "none") {
    # The tools will load the copy beside them. With -NoCopy it may be an old one.
    $answer = & $control hash -Host $Guest -Port $Port -Path 'C:\VCTEST\VELCORE.VXD' -Json
    if ("$answer" -notmatch (Get-FileHash -Algorithm SHA256 -LiteralPath $file).Hash) {
        throw "WRONG DRIVER: C:\VCTEST\VELCORE.VXD in the guest is not $wanted. Run without -NoCopy."
    }
    "Driver under test: $wanted, loaded by the test"
} elseif ($loaded -ceq $wanted) {
    "Driver under test: $wanted, loaded already"
} else {
    throw ("WRONG DRIVER: the guest has loaded '$loaded', but the build to test is '$wanted'. " +
        "Install that build with VCSETUP /driver and restart the guest, or remove the driver.")
}
