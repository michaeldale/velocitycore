# Builds everything: host tests (and runs them), the driver, and the tools.
# -Version overrides the version stamped in the driver and INF, for upgrade tests.
[CmdletBinding()]
param(
    [string]$Version,
    [string]$Output,
    [string]$DdkRoot = "C:\98DDK"
)

$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent $PSScriptRoot
if (-not $Output) { $Output = Join-Path $repoRoot "build\package" }
$work = Join-Path $repoRoot "build\work"
New-Item -ItemType Directory -Force -Path $Output, $work | Out-Null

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

if (-not $Version) {
    $header = Get-Content -Raw -LiteralPath (Join-Path $repoRoot "include\velocitycore\build.h")
    if ($header -notmatch 'VC_VERSION_STRING\s+"(\d+\.\d+\.\d+)"') { throw "No version in build.h" }
    $Version = $Matches[1]
}
$number = [version]$Version
$buildId = (& git -C $repoRoot rev-parse --short=8 HEAD)
if (& git -C $repoRoot status --porcelain) { $buildId += "-dirty" }

function Invoke-Tool([string]$Name, [string]$Path, [string[]]$Arguments) {
    Push-Location $work
    try { $text = & $Path @Arguments } finally { Pop-Location }
    if ($LASTEXITCODE -ne 0) {
        $text | Out-Host
        throw "$Name failed with exit code $LASTEXITCODE"
    }
}

function Build-Vxd([string]$Name, [string]$Source) {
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
        "/OUT:$(Join-Path $Output "$Name.VXD")", "/MAP:$(Join-Path $work "$Name.map")", "/DEF:$definition",
        "/IMPLIB:$(Join-Path $work "$Name.lib")"
    )
}

function Build-Program([string]$Name, [string]$System, [string]$Folder, [string[]]$Sources) {
    $arguments = @("-zq", "-wx", "-we", "-bt=nt", "-l=$System", "-5r",
        "-i=$(Join-Path $repoRoot 'include')", "-dVC_BUILD_ID=`"$buildId`"",
        "-fe=$(Join-Path $Folder "$Name.EXE")")
    $arguments += $Sources | ForEach-Object { Join-Path $repoRoot $_ }
    Invoke-Tool "Compiling $Name" "$watcom\binnt64\wcl386.exe" $arguments
}

Build-Program "test_topology" "nt" $work @("tests\host\test_topology.c", "src\common\topology.c")
& (Join-Path $work "test_topology.EXE")
if ($LASTEXITCODE -ne 0) { throw "Host tests failed" }

Set-Content -LiteralPath (Join-Path $work "VCBUILD.INC") -Encoding Ascii -Value @(
    "velcore_build_text db `"VelocityCore $Version $buildId`", 0"
    "    align 4"
    "VELCORE_VERSION equ $(($number.Major -shl 16) + ($number.Minor -shl 8) + $number.Build)"
)
Build-Vxd "VELCORE" "src\vxd\velcore.asm"
Build-Vxd "VCSURVEY" "tools\diag\vcsurvey.asm"
# nt_win: no console window, which some display drivers handle badly. VCSTAT
# prints, so it is a console program.
Build-Program "VCSURVEY" "nt_win" $Output @("tools\diag\vcsurvey.c", "src\common\topology.c")
Build-Program "VCSTAT" "nt" $Output @("tools\diag\vcstat.c")
Build-Program "VCSETUP" "nt_win" $Output @("tools\setup\vcsetup.c")

$inf = Get-Content -Raw -LiteralPath (Join-Path $repoRoot "packaging\VELCORE.INF")
$inf = $inf.Replace("@DATE@", (Get-Date -Format "MM/dd/yyyy").Replace("-", "/")).Replace("@VERSION@", "$Version.0")
$inf = ($inf -replace "\r?\n", "`r`n")
[IO.File]::WriteAllText((Join-Path $Output "VELCORE.INF"), $inf, [Text.Encoding]::ASCII)

"VelocityCore $Version $buildId"
Get-ChildItem -LiteralPath $Output | Select-Object Name, Length | Format-Table -AutoSize
