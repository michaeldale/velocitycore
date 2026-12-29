# The library builds with MinGW and passes every test

Status: accepted
Date: 2026-12-29

## Context

Item 1 of the [adoption plan](../plans/adoption.md). Most Windows 9x projects that are still worked on use MinGW, and
`velcore.lib` is for Open Watcom only.

## Decision

`scripts/build-mingw.ps1` builds `libvelcore.a` from the same `src/lib/velcore.c`, with the same calls and structures.

- **The instructions C has no words for are in `src/lib/cpu.h`,** once for each compiler. `velcore.lib` did not change: its
  code is the same, instruction for instruction.
- **GCC moves plain reads and writes past volatile ones; Open Watcom does not.** The library reads a job's fault details
  after it sees that the job has ended, and frees the slot after that, so barriers keep that order.
- **The library's code must be in one piece and in the order of the source,** because `vcOpenEx` locks it from its first
  function to its last. GCC is told to keep the order, and the build stops if it did not. Without that, one small function had
  landed in front of the first.
- **It calls only KERNEL32,** and only functions Windows 95 has. The build stops at any other.
- **An i686 GCC that uses `MSVCRT.DLL`** is needed. Windows 98 has no UCRT.

A stack on a multiple of 16 is not needed. On 32-bit Windows a GCC function that wants one makes it itself.

## For programs: GCC can put a call to MSVCRT.DLL into a plain loop

With `-O2` it turns a loop that clears or copies memory into `memset` or `memcpy`. MinGW has those in `MSVCRT.DLL`, which a
worker must not call, so the job ends with `VC_FAULT`. `-fno-tree-loop-distribute-patterns` stops it. The
[guide](../integration.md) says so. Open Watcom has its own copies in the program, where they work.

## Tested

With GCC 16.2.0 (mingw-builds, i686, win32 threads, dwarf, MSVCRT) and the driver of 15d6e4bb with changes to the test
program and library only:

| Where | `VCTEST` built with GCC |
|---|---|
| QEMU, seven processor layouts | Passed, with as many checks as the Open Watcom build in each |
| i5-4570 | 5,976 checks passed |
| HP t630 (AMD GX-420GI) | 5,976 checks passed |
| Host | The interface (132 checks) and shared loops (11) |

| Measured | i5-4570 | HP t630 |
|---|---|---|
| Empty job, worker awake | 10.6 us | 22 us |
| Work through a core thread, awake | 4.5 us | 6.8 us |
| `VCDEMO /check`, jobs against one core | 3.9 times as fast | 4.0 times as fast |

`blur.c`, `mixer.c` and `vcdemo.c` gave the right results on both machines, and the first two in QEMU with and without the
driver (`run-samples.ps1 -MinGW`).

The test programs were given `-fno-tree-loop-distribute-patterns` after the runs on the two real machines. With it, `VCTEST`
was run again in one QEMU layout, and the samples in one. The library was the same.

In one of the runs in QEMU the `4cores` guest did not reach the desktop, before any test began. It did in the runs before
and after.

## Not tested

- The Atom netbook, which did not answer. There the worker is a hyperthread.
- Another GCC, or Clang, and a DLL. C++ was only tried on Windows 11, without the driver (`test-sdk.ps1`).
- Windows other than 98 SE.
