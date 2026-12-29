# Builds libvelcore.a, the library for programs made with MinGW, and tests it: the host
# tests of the interface and of loops, VCTEST and the two sample programs, all with GCC.
# Run build.ps1 first. The results are in build\mingw, with the driver VCTEST needs, for
#   run-jobs.ps1 -MinGW, and run-qemu-matrix.ps1 -Jobs -MinGW.
# Needs a 32-bit MinGW GCC (i686) that uses MSVCRT.DLL: Windows 98 has no UCRT. It is looked
# for in -MinGWRoot, then $env:MINGW32, then C:\mingw32.
[CmdletBinding()]
param([string]$MinGWRoot)

$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent $PSScriptRoot
if (-not $MinGWRoot) { $MinGWRoot = $env:MINGW32 }
if (-not $MinGWRoot) { $MinGWRoot = "C:\mingw32" }
$bin = Join-Path $MinGWRoot "bin"
$package = Join-Path $repoRoot "build\package"
$output = Join-Path $repoRoot "build\mingw"
$work = Join-Path $output "work"
if (-not (Test-Path -LiteralPath (Join-Path $bin "gcc.exe"))) { throw "No GCC in $bin. Give -MinGWRoot." }
if (-not (Test-Path -LiteralPath (Join-Path $package "VELCORE.VXD"))) { throw "Run build.ps1 first" }
New-Item -ItemType Directory -Force -Path $work | Out-Null
$before = $env:Path
$env:Path = "$bin;$env:Path" # gcc finds its own programs and libraries by it

function Invoke-Gcc([string]$What, [string]$Program, [string[]]$Arguments) {
    # Through cmd: Windows PowerShell takes a compiler's warnings for errors of its own.
    $line = ($Arguments | ForEach-Object { if ($_ -match '\s') { "`"$_`"" } else { $_ } }) -join " "
    $text = & cmd.exe /c "`"$(Join-Path $bin $Program)`" $line 2>&1"
    if ($LASTEXITCODE) { $text | Out-Host; throw "$What failed with exit code $LASTEXITCODE" }
    $text
}

try {
    $target = "$(Invoke-Gcc 'Asking GCC' 'gcc.exe' @('-dumpmachine'))".Trim()
    if ($target -notmatch '^i[3-6]86-.*mingw') { throw "This GCC makes $target programs. An i686 MinGW is needed." }
    $gcc = "$(Invoke-Gcc 'Asking GCC' 'gcc.exe' @('-dumpfullversion'))".Trim()
    $common = @("-std=gnu89", "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter", "-I$repoRoot\include",
        "-fno-strict-aliasing", "-fno-ident")

    # The library: no C runtime, and its functions in the order of the source with nothing
    # moved out, because register_library locks its code from `clear` to `vcRelax`.
    $object = Join-Path $work "velcore.o"
    Invoke-Gcc "Compiling the library" "gcc.exe" ($common + @("-c", "-march=i486", "-mno-sse", "-Os",
            "-fno-builtin", "-fno-tree-loop-distribute-patterns", "-fno-toplevel-reorder", "-fno-reorder-functions",
            "-fno-reorder-blocks-and-partition", "-fno-asynchronous-unwind-tables", "-fno-stack-protector",
            "-o", $object, "$repoRoot\src\lib\velcore.c"))
    $symbols = @(Invoke-Gcc "Listing the library" "nm.exe" @("-n", $object))
    $code = @($symbols | Where-Object { $_ -match '^[0-9a-f]+ [tT] _' } | ForEach-Object { ($_ -split ' ')[2] })
    if ($code[0] -ne "_clear" -or $code[-1] -ne "_vcRelax" -or $code.Count -lt 40) {
        throw "GCC did not keep the library's functions in order: from $($code[0]) to $($code[-1])"
    }
    $sections = @(Invoke-Gcc "Listing the library" "objdump.exe" @("-h", $object) |
        Where-Object { $_ -match '^\s*\d+\s+(\.text\S*)\s+([0-9a-f]+)' -and $Matches[2] -ne "00000000" })
    if ($sections.Count -ne 1) { throw "The library's code is not in one piece" }
    # Everything it calls must be KERNEL32's, and in Windows 95 as well.
    $known = "CloseHandle", "CreateEventA", "CreateFileA", "CreateThread", "DeviceIoControl", "GetLastError",
        "GetModuleFileNameA", "GetTickCount", "lstrlenA", "SetEvent", "SetLastError", "Sleep", "TerminateThread",
        "VirtualAlloc", "VirtualFree", "VirtualQuery", "WaitForSingleObject"
    foreach ($symbol in $symbols | Where-Object { $_ -match '\sU\s' }) {
        if ($symbol -notmatch 'U __imp__(\w+)@\d+$' -or $known -cnotcontains $Matches[1]) {
            throw "The library needs something it should not:$symbol"
        }
    }
    $library = Join-Path $output "libvelcore.a"
    if (Test-Path -LiteralPath $library) { Remove-Item -LiteralPath $library }
    Invoke-Gcc "Making libvelcore.a" "ar.exe" @("rcs", $library, $object)

    # The structures and calls as GCC sees them, and the loops with real threads.
    foreach ($test in "test_interface", "test_share") {
        $program = Join-Path $work "$test.exe"
        Invoke-Gcc "Compiling $test" "gcc.exe" ($common + @("-O2", "-march=i586", "-Wno-unused-function", "-o", $program,
                "$repoRoot\tests\host\$test.c"))
        $global:LASTEXITCODE = 1
        & $program
        if ($LASTEXITCODE) { throw "Host tests failed" }
    }

    # -fno-tree-loop-distribute-patterns: as docs\integration.md tells programs to.
    # -fno-optimize-sibling-calls: the stack overflow test must overflow, not loop.
    $programs = @("-O2", "-march=i586", "-fno-tree-loop-distribute-patterns", "-fno-optimize-sibling-calls", "-s", "-static-libgcc")
    Invoke-Gcc "Compiling VCTEST" "gcc.exe" ($common + $programs + @("-Wno-infinite-recursion", "-o",
            (Join-Path $output "VCTEST.EXE"), "$repoRoot\tools\diag\vctest.c", $library, "-lgdi32"))
    foreach ($sample in "blur", "mixer") {
        Invoke-Gcc "Compiling $sample" "gcc.exe" ($common + $programs + @("-o",
                (Join-Path $output "$($sample.ToUpper()).EXE"), "$repoRoot\samples\$sample.c", $library))
    }
    Invoke-Gcc "Compiling vcdemo" "gcc.exe" ($common + $programs + @("-mwindows", "-o",
            (Join-Path $output "VCDEMO.EXE"), "$repoRoot\samples\vcdemo.c", $library))
} finally {
    $env:Path = $before
}
foreach ($name in "VELCORE.VXD", "VCTESTD.VXD", "VCSETUP.EXE") {
    Copy-Item -LiteralPath (Join-Path $package $name) -Destination $output
}
"libvelcore.a and test programs, with GCC $gcc"
Get-ChildItem -LiteralPath $output -File | Select-Object Name, Length | Format-Table -AutoSize
