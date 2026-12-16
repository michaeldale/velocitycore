# Helpers for VelocityCore's VMware guest, a copy of Velocity9x's. It sits on
# VMware's host-only network, because the copy has the same computer name.
# Prints the guest's address when it is ready.
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true, Position = 0)]
    [ValidateSet("start", "stop", "reboot", "address", "shot")]
    [string]$Action,
    [string]$Output
)

$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent $PSScriptRoot
$machine = Join-Path $repoRoot "build\vmware\velcore.vmx"
$vmrun = "C:\Program Files\VMware\VMware Workstation\vmrun.exe"
$control = $env:V9X_AGENT_CTL
if (-not $control) { $control = "C:\everything\v9x-remote-agent\scripts\v9xctl.ps1" }

function Get-GuestAddress {
    $text = Get-Content -Raw -LiteralPath $machine
    if ($text -notmatch 'generatedAddress = "(.+)"') { return $null }
    $hardware = $Matches[1].Replace(":", "-")
    (Get-NetNeighbor -AddressFamily IPv4 -ErrorAction SilentlyContinue |
        Where-Object { $_.LinkLayerAddress -eq $hardware -and $_.State -ne "Unreachable" } |
        Select-Object -First 1).IPAddress
}

function Wait-Guest {
    $network = (Get-NetIPAddress -AddressFamily IPv4 -InterfaceAlias "*VMnet1*").IPAddress -replace '\.\d+$', ''
    $deadline = (Get-Date).AddSeconds(240)
    while ((Get-Date) -lt $deadline) {
        # VMware's DHCP hands out .128 and up. A ping fills the neighbour table.
        128..130 | ForEach-Object { ping.exe -n 1 -w 300 "$network.$_" | Out-Null }
        $address = Get-GuestAddress
        if ($address) {
            $answer = & $control info -Host $address -Port 9869 -Json -ConnectTimeoutSeconds 4 2>$null
            if ("$answer" -match '"DesktopReady":true') { return $address }
        }
        Start-Sleep -Seconds 4
    }
    throw "The guest did not answer in 240 seconds"
}

switch ($Action) {
    "start" { & $vmrun -T ws start $machine nogui; Wait-Guest }
    "stop" { & $vmrun -T ws stop $machine soft }
    "reboot" {
        & $control reboot -Host (Get-GuestAddress) -Port 9869 -WaitSeconds 240 -Json
        Wait-Guest
    }
    "address" { Get-GuestAddress }
    "shot" { & python (Join-Path $PSScriptRoot "vnc.py") 5978 shot $Output }
}
