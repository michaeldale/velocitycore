# Builds everything: host tests (and runs them), the driver, and the tools.
# -Version overrides the version stamped in the driver and INF, for upgrade tests.
# -TestUpdates makes a VCUPDATE that trusts the public test key and can use another
# server. For run-update.ps1 only: never give such a build to anybody.
[CmdletBinding()]
param(
    [string]$Version,
    [string]$Output,
    [switch]$TestUpdates,
    [string]$DdkRoot = "C:\98DDK"
)

$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent $PSScriptRoot
if (-not $Output) { $Output = Join-Path $repoRoot "build\package" }
$work = Join-Path $repoRoot "build\work"
New-Item -ItemType Directory -Force -Path $Output, $work | Out-Null
$Output = (Resolve-Path -LiteralPath $Output).Path # the tools run in another folder

$watcom = $env:WATCOM
if (-not $watcom) { $watcom = "C:\WATCOM" }
$env:WATCOM = $watcom
$env:Path = "$watcom\binnt64;$watcom\binnt;$env:Path"
$env:INCLUDE = "$watcom\h;$watcom\h\nt"
$assembler = Join-Path $DdkRoot "bin\win98\ML.EXE"
$linker = Join-Path $DdkRoot "bin\LINK.EXE"
$ddkInclude = Join-Path $DdkRoot "inc\win98"
foreach ($tool in $assembler, $linker, "$watcom\binnt64\wcl386.exe") {
    if (-not (Test-Path -LiteralPath $tool)) { throw "Missing build tool: $tool" }
}

$versionGiven = [bool]$Version
if (-not $Version) {
    $header = Get-Content -Raw -LiteralPath (Join-Path $repoRoot "include\velocitycore\build.h")
    if ($header -notmatch 'VC_VERSION_STRING\s+"(\d+\.\d+\.\d+)"') { throw "No version in build.h" }
    $Version = $Matches[1]
}
$number = [version]$Version
$buildId = (& git -C $repoRoot rev-parse --short=8 HEAD)
# A build from changed files is not the commit, and two of them can differ, so
# it carries the time it was made (UTC). VCSETUP /list shows it for the driver
# that is loaded and the one on disk (docs/issues/2026-12-19-3dmark03-timer-hardware-not-found.md).
if (& git -C $repoRoot status --porcelain) {
    $buildId += "-dirty-" + (Get-Date).ToUniversalTime().ToString("yyyyMMdd-HHmmss")
}

if ($TestUpdates) { $buildId += "-testkey" }

function Invoke-Tool([string]$Name, [string]$Path, [string[]]$Arguments) {
    Push-Location $work
    try { $text = & $Path @Arguments } finally { Pop-Location }
    if ($LASTEXITCODE -ne 0) {
        $text | Out-Host
        throw "$Name failed with exit code $LASTEXITCODE"
    }
}

# Code for the other cores is assembled to plain bytes and carried in the driver.
function Convert-Blob([string]$Name) {
    $object = Join-Path $work "$Name.obj"
    $binary = Join-Path $work "$Name.bin"
    Invoke-Tool "Assembling $Name" "$watcom\binnt64\wasm.exe" @("-zq", "-wx", "-fo=$object", (Join-Path $repoRoot "src\worker\$Name.asm"))
    Set-Content -LiteralPath (Join-Path $work "$Name.lnk") -Encoding Ascii -Value @(
        "format raw bin", "name $Name.bin", "file $Name.obj", "disable 1014,1023", "option quiet")
    Invoke-Tool "Linking $Name" "$watcom\binnt64\wlink.exe" @("@$Name.lnk")
    $bytes = [IO.File]::ReadAllBytes($binary)
    if ($bytes.Length -gt 4096) { throw "$Name is larger than its page" }
    "static const vc_u8 ${Name}_code[$($bytes.Length)] = {"
    for ($i = 0; $i -lt $bytes.Length; $i += 16) {
        "    " + (($bytes[$i..([Math]::Min($i + 15, $bytes.Length - 1))] | ForEach-Object { "$_," }) -join " ")
    }
    "};"
}

# C code for the driver: no C runtime and no stack checks.
function Build-DriverC([string]$Source) {
    $object = Join-Path $work ("drv_" + [IO.Path]::GetFileNameWithoutExtension($Source) + ".obj")
    Invoke-Tool "Compiling $Source" "$watcom\binnt64\wcc386.exe" @(
        "-zq", "-wx", "-we", "-s", "-zl", "-zls", "-5s", "-oxs", "-fpi87",
        "-fi=$(Join-Path $repoRoot 'src\vxd\locked.h')",
        "-i=$(Join-Path $repoRoot 'include')", "-i=$work", "-fo=$object", (Join-Path $repoRoot $Source)) | Out-Null
    $object
}

# The driver itself. Open Watcom writes only OMF objects and the DDK's linker
# reads only COFF, so this one is linked by Open Watcom.
function Build-Driver([string]$Name, [string]$Source, [string[]]$Objects) {
    $object = Join-Path $work "$Name.obj"
    Invoke-Tool "Assembling $Name" $assembler @(
        "-nologo", "-omf", "-DIS_32", "-W2", "-c", "-Cx", "-DMASM6", "-Sg",
        "-I$ddkInclude", "-I$work", "-Fo$object", (Join-Path $repoRoot $Source)
    )
    foreach ($mark in "begin", "end") {
        Invoke-Tool "Assembling $mark" $assembler @("-nologo", "-c", "-Cx",
            "-Fo$(Join-Path $work "$mark.obj")", (Join-Path $repoRoot "src\vxd\$mark.asm"))
    }
    $lines = @("format windows vxd dynamic", "name '$(Join-Path $Output "$Name.VXD")'",
        "option quiet", "option map='$(Join-Path $work "$Name.map")'", "option nodefaultlibs",
        "option description 'VelocityCore $Version $buildId'", "export ${Name}_DDB",
        "segment type code preload nondiscardable", "segment type data preload nondiscardable")
    $lines += @($object, (Join-Path $work "begin.obj")) + $Objects + (Join-Path $work "end.obj") | ForEach-Object { "file '$_'" }
    Set-Content -LiteralPath (Join-Path $work "$Name.lnk") -Encoding Ascii -Value $lines
    Invoke-Tool "Linking $Name" "$watcom\binnt64\wlink.exe" @("@$Name.lnk")

    # Windows 98 SE does not load a VxD with an object that is not executable
    # (CreateFile error 2), and Open Watcom leaves that flag off data.
    $file = Join-Path $Output "$Name.VXD"
    $bytes = [IO.File]::ReadAllBytes($file)
    $header = [BitConverter]::ToInt32($bytes, 0x3C)
    $table = $header + [BitConverter]::ToInt32($bytes, $header + 0x40)
    $count = [BitConverter]::ToInt32($bytes, $header + 0x44)
    for ($i = 0; $i -lt $count; $i++) {
        $flags = $table + $i * 24 + 8
        if (($bytes[$flags] -band 0x43) -lt 0x41) { throw "$Name has an object that is not readable and preloaded" }
        $bytes[$flags] = $bytes[$flags] -bor 4
    }
    [IO.File]::WriteAllBytes($file, $bytes)
}

function Build-Vxd([string]$Name, [string]$Source, [string]$Folder = $Output) {
    $object = Join-Path $work "$Name.obj"
    $definition = Join-Path $work "$Name.def"
    Set-Content -LiteralPath $definition -Encoding Ascii -Value @(
        "VXD $Name DYNAMIC", "DESCRIPTION 'VelocityCore $Version $buildId'", "SEGMENTS"
        "    _LTEXT CLASS 'LCODE' PRELOAD NONDISCARDABLE"
        "    _LDATA CLASS 'LCODE' PRELOAD NONDISCARDABLE"
        "    _TEXT CLASS 'LCODE' PRELOAD NONDISCARDABLE"
        "    _DATA CLASS 'LCODE' PRELOAD NONDISCARDABLE"
        "EXPORTS", "    ${Name}_DDB @1"
    )
    Invoke-Tool "Assembling $Name" $assembler @(
        "-nologo", "-coff", "-DBLD_COFF", "-DIS_32", "-W2", "-c", "-Cx", "-DMASM6", "-Sg",
        "-I$ddkInclude", "-I$work", "-Fo$object", (Join-Path $repoRoot $Source)
    )
    Invoke-Tool "Linking $Name" $linker @(
        "/NOLOGO", "/VXD", "/NOD", $object, "/IGNORE:4078", "/IGNORE:4039",
        "/OUT:$(Join-Path $Folder "$Name.VXD")", "/MAP:$(Join-Path $work "$Name.map")", "/DEF:$definition",
        "/IMPLIB:$(Join-Path $work "$Name.lib")"
    )
}

function Build-Program([string]$Name, [string]$System, [string]$Folder, [string[]]$Sources, [string[]]$Options = @(), [string]$Library, [string]$Resource) {
    $arguments = @("-zq", "-wx", "-we", "-bt=nt", "-l=$System", "-5r",
        "-i=$(Join-Path $repoRoot 'include')", "-dVC_BUILD_ID=`"$buildId`"",
        "-fe=$(Join-Path $Folder "$Name.EXE")")
    $arguments += $Options
    if ($versionGiven) { $arguments += "-dVC_VERSION_STRING=`"$Version`"" }
    $arguments += $Sources | ForEach-Object { Join-Path $repoRoot $_ }
    if ($Library) { $arguments += $Library -split ' ' }
    Invoke-Tool "Compiling $Name" "$watcom\binnt64\wcl386.exe" $arguments
    if ($Resource) { # the icon, and for the panel the logo
        $script = Join-Path $repoRoot $Resource
        Invoke-Tool "Adding resources to $Name" "$watcom\binnt64\wrc.exe" @("-q", "-bt=nt",
            "-i=$(Split-Path -Parent $script)", "-fo=$(Join-Path $work "$Name.res")", $script,
            (Join-Path $Folder "$Name.EXE"))
    }
}

Build-Program "test_topology" "nt" $work @("tests\host\test_topology.c", "src\common\topology.c")
& (Join-Path $work "test_topology.EXE")
if ($LASTEXITCODE -ne 0) { throw "Host tests failed" }
Build-Program "test_select" "nt" $work @("tests\host\test_select.c", "src\common\select.c", "src\common\topology.c")
& (Join-Path $work "test_select.EXE")
if ($LASTEXITCODE -ne 0) { throw "Host tests failed" }
Build-Program "test_interface" "nt" $work @("tests\host\test_interface.c")
& (Join-Path $work "test_interface.EXE")
if ($LASTEXITCODE -ne 0) { throw "Host tests failed" }
Build-Program "test_rules" "nt" $work @("tests\host\test_rules.c", "src\common\rules.c")
& (Join-Path $work "test_rules.EXE")
if ($LASTEXITCODE -ne 0) { throw "Host tests failed" }
Build-Program "test_w9xsmp" "nt" $work @("tests\host\test_w9xsmp.c", "src\common\w9xsmp.c")
& (Join-Path $work "test_w9xsmp.EXE")
if ($LASTEXITCODE -ne 0) { throw "Host tests failed" }
Build-Program "test_share" "nt" $work @("tests\host\test_share.c") @("-s")
& (Join-Path $work "test_share.EXE")
if ($LASTEXITCODE -ne 0) { throw "Host tests failed" }

# The update code reads a zip made as package.ps1 makes it, and compares the files.
$zipFiles = Join-Path $work "zip\VelocityCore"
New-Item -ItemType Directory -Force -Path $zipFiles | Out-Null
Copy-Item -LiteralPath (Join-Path $repoRoot "LICENSE") -Destination (Join-Path $zipFiles "LICENSE.TXT")
Copy-Item -LiteralPath (Join-Path $work "test_topology.EXE") -Destination (Join-Path $zipFiles "TEST.EXE")
Compress-Archive -LiteralPath $zipFiles -DestinationPath (Join-Path $work "test.zip") -Force
$updateSources = "update", "release", "ed25519", "sha512", "sha256", "zipread", "inflate", "crc32" |
    ForEach-Object { "src\common\$_.c" }
Build-Program "test_signed" "nt" $work (@("tests\host\test_signed.c") + $updateSources)
# Not named after updates: Windows takes such a program for an installer and runs it
# elsewhere with more rights, and the exit code here would be the last test's.
$global:LASTEXITCODE = 1
& (Join-Path $work "test_signed.EXE") (Join-Path $work "test.zip") $zipFiles
if ($LASTEXITCODE -ne 0) { throw "Host tests failed" }

Set-Content -LiteralPath (Join-Path $work "VCBUILD.INC") -Encoding Ascii -Value @(
    "VELCORE_VERSION equ $(($number.Major -shl 16) + ($number.Minor -shl 8) + $number.Build)"
)
# The driver's build text: 64 bytes in its state block (include\velocitycore\phase0.h).
$buildText = "VelocityCore $Version $buildId"
if ($buildText.Length -gt 63) { throw "The build text is longer than 63 characters: $buildText" }
$textLines = @("    db `"$buildText`", 0")
if ($buildText.Length -lt 63) { $textLines += "    db $(63 - $buildText.Length) dup (0)" }
Set-Content -LiteralPath (Join-Path $work "VCBTEXT.INC") -Encoding Ascii -Value $textLines
Set-Content -LiteralPath (Join-Path $work "blobs.h") -Encoding Ascii -Value (@(Convert-Blob "start16") + @(Convert-Blob "worker32"))
$driverObjects = "src\vxd\cores.c", "src\vxd\space.c", "src\vxd\jobs.c", "src\common\select.c", "src\common\topology.c",
    "src\common\rules.c", "src\common\w9xsmp.c" | ForEach-Object { Build-DriverC $_ }
Build-Driver "VELCORE" "src\vxd\velcore.asm" $driverObjects
$testObject = Build-DriverC "tools\diag\vctestd.c"
Build-Driver "VCTESTD" "tools\diag\vctestd.asm" @($testObject)
Build-Vxd "VCSURVEY" "tools\diag\vcsurvey.asm"
# For run-w9xsmp.ps1 only, so it stays out of the package.
Invoke-Tool "Assembling VCBLOCK" "$watcom\binnt64\wasm.exe" @("-zq", "-wx", "-fo=$(Join-Path $work 'vcblock.obj')",
    (Join-Path $repoRoot "tools\diag\vcblock.asm"))
Set-Content -LiteralPath (Join-Path $work "vcblock.lnk") -Encoding Ascii -Value @(
    "format dos com", "name VCBLOCK.COM", "file vcblock.obj", "option quiet")
Invoke-Tool "Linking VCBLOCK" "$watcom\binnt64\wlink.exe" @("@vcblock.lnk")
# nt_win: no console window, which some display drivers handle badly. VCSTAT
# prints, so it is a console program.
Build-Program "VCSURVEY" "nt_win" $Output @("tools\diag\vcsurvey.c", "src\common\topology.c")
# The library uses no C runtime and no stack checks, so any program can link it.
$libraryObject = Join-Path $work "lib_velcore.obj"
$library = Join-Path $Output "velcore.lib"
Invoke-Tool "Compiling the library" "$watcom\binnt64\wcc386.exe" @(
    "-zq", "-wx", "-we", "-bt=nt", "-s", "-zl", "-zls", "-5s", "-oxs",
    "-i=$(Join-Path $repoRoot 'include')", "-fo=$libraryObject", (Join-Path $repoRoot "src\lib\velcore.c"))
if (Test-Path -LiteralPath $library) { Remove-Item -LiteralPath $library }
Invoke-Tool "Making velcore.lib" "$watcom\binnt64\wlib.exe" @("-q", "-n", "-b", $library, "+$libraryObject")
# -s: a stack check reads FS, which a worker does not have.
Build-Program "VCTEST" "nt" $Output @("tools\diag\vctest.c") @("-s") $library
Build-Program "VCBENCH" "nt_win" $Output @("tools\diag\vcbench.c") @("-s", "-ox") $library
Build-Program "VCDEMO" "nt_win" $Output @("samples\vcdemo.c") @("-s", "-ox") $library "logo\icon.rc"
# The small samples. run-samples.ps1 runs them; the package for testers has only VCDEMO.
$samples = Join-Path $repoRoot "build\samples"
New-Item -ItemType Directory -Force -Path $samples | Out-Null
Build-Program "BLUR" "nt" $samples @("samples\blur.c") @("-s", "-ox") $library
Build-Program "MIXER" "nt" $samples @("samples\mixer.c") @("-s", "-ox") $library
Build-Program "DRVJOB" "nt" $samples @("samples\drvjob.c")
Build-Vxd "DRVJOB" "samples\drvjob.asm" $samples
Build-Program "VCPANEL" "nt_win" $Output @("tools\panel\vcpanel.c") -Resource "tools\panel\vcpanel.rc"
# -bm: it downloads in a second thread.
$updateOptions = @("-bm")
if ($TestUpdates) { $updateOptions += "-dVC_TEST_UPDATES" }
Build-Program "VCUPDATE" "nt_win" $Output (@("tools\update\vcupdate.c", "tools\update\vcreport.c", "tools\update\vcnet.c") + $updateSources) `
    $updateOptions -Resource "logo\icon.rc"
# Runs on this PC only, so it stays out of the package.
Build-Program "vcsign" "nt" $work @("tools\update\vcsign.c", "src\common\ed25519.c", "src\common\sha512.c")
Build-Program "VCSTAT" "nt" $Output @("tools\diag\vcstat.c")
Build-Program "VCPERIOD" "nt_win" $Output @("tools\diag\vcperiod.c") @("-s") "winmm.lib"
Build-Program "VCCORES" "nt" $Output @("tools\diag\vccores.c")
Build-Program "VCSETUP" "nt_win" $Output @("tools\setup\vcsetup.c") @() "ole32.lib uuid.lib" "logo\icon.rc"

$inf = Get-Content -Raw -LiteralPath (Join-Path $repoRoot "packaging\VELCORE.INF")
$inf = $inf.Replace("@DATE@", (Get-Date -Format "MM/dd/yyyy").Replace("-", "/")).Replace("@VERSION@", "$Version.0")
$inf = ($inf -replace "\r?\n", "`r`n")
[IO.File]::WriteAllText((Join-Path $Output "VELCORE.INF"), $inf, [Text.Encoding]::ASCII)

"VelocityCore $Version $buildId"
Get-ChildItem -LiteralPath $Output | Select-Object Name, Length | Format-Table -AutoSize
