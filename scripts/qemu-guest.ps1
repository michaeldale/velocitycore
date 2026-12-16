# Starts or stops VelocityCore's own Windows 98 SE guest in QEMU, hidden.
# The disk is build\qemu\test.qcow2, a layer over build\qemu\base.qcow2; -Fresh
# throws the layer away first. The V9x agent answers on 127.0.0.1:9895 and the
# QEMU monitor on 127.0.0.1:55595, so Velocity9x's guests are not disturbed.
#
# A warm restart of this guest hangs in IO.SYS under QEMU 11 (measured by
# Velocity9x), so QEMU exits on a restart and the loop starts it again cold.
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true, Position = 0)]
    [ValidateSet("start", "stop", "loop")]
    [string]$Action,
    # QEMU's -smp value, for example 2 or 2,sockets=1,cores=1,threads=2
    [string]$Smp = "2",
    [string]$Cpu = "pentium2",
    [string]$Machine = "pc,acpi=off",
    [switch]$Fresh
)

$ErrorActionPreference = "Stop"
$folder = Join-Path (Split-Path -Parent $PSScriptRoot) "build\qemu"
$disk = Join-Path $folder "test.qcow2"
$stopFile = Join-Path $folder "loop.stop"
$log = Join-Path $folder "loop.log"
$qemuFolder = "C:\Program Files\qemu"

if ($Action -eq "stop") {
    Set-Content -LiteralPath $stopFile -Value "stop"
    try {
        $client = New-Object Net.Sockets.TcpClient("127.0.0.1", 55595)
        Start-Sleep -Milliseconds 300
        $bytes = [Text.Encoding]::ASCII.GetBytes("quit`n")
        $client.GetStream().Write($bytes, 0, $bytes.Length)
        Start-Sleep -Milliseconds 700
        $client.Close()
        "stopped"
    } catch {
        "QEMU was not running"
    }
    return
}

if ($Action -eq "start") {
    if (Get-NetTCPConnection -State Listen -LocalPort 55595 -ErrorAction SilentlyContinue) {
        throw "The guest is already running. Stop it first."
    }
    if ($Fresh) {
        if (Test-Path -LiteralPath $disk) { Remove-Item -LiteralPath $disk }
        Push-Location $folder
        & (Join-Path $qemuFolder "qemu-img.exe") create -q -f qcow2 -b base.qcow2 -F qcow2 test.qcow2
        Pop-Location
    }
    if (Test-Path -LiteralPath $stopFile) { Remove-Item -LiteralPath $stopFile }
    $arguments = "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" loop " +
        "-Smp `"$Smp`" -Cpu `"$Cpu`" -Machine `"$Machine`""
    Start-Process powershell.exe -WindowStyle Hidden -ArgumentList $arguments
    "starting: -machine $Machine -cpu $Cpu -smp $Smp"
    return
}

$qemuArguments = @(
    "-machine", $Machine, "-cpu", $Cpu, "-smp", $Smp, "-m", "128",
    "-drive", "file=$disk,format=qcow2,if=ide,index=0,media=disk",
    "-vga", "std",
    "-netdev", "user,id=n0,ipv4=on,ipv6=off,hostfwd=tcp:127.0.0.1:9895-:9869",
    "-device", "rtl8139,netdev=n0,mac=52:54:00:98:13:39",
    "-monitor", "telnet:127.0.0.1:55595,server,nowait",
    "-rtc", "base=localtime", "-display", "none", "-no-reboot"
)
while (-not (Test-Path -LiteralPath $stopFile)) {
    Add-Content -LiteralPath $log -Value ("{0:s} start smp={1} cpu={2} machine={3}" -f (Get-Date), $Smp, $Cpu, $Machine)
    $process = Start-Process -FilePath (Join-Path $qemuFolder "qemu-system-i386.exe") `
        -ArgumentList $qemuArguments -WindowStyle Hidden -PassThru -Wait `
        -RedirectStandardError (Join-Path $folder "qemu-error.log")
    Add-Content -LiteralPath $log -Value ("{0:s} exit {1}" -f (Get-Date), $process.ExitCode)
    Start-Sleep -Seconds 2
}
