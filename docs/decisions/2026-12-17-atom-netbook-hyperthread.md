# The Atom's hyperthread works and draws 1.66 times as fast, but shares its x87 errors with Windows

Status: accepted
Date: 2026-12-17

## Context

The second real machine, allowed by Michael on 17 December 2026: the netbook (Atom N280, 1 core with 2 threads,
1 GB, GMA 950 with Velocity9x, Windows 98 SE). Its only worker is the hyperthread of the core Windows runs on.

`VCTEST` and `VCCORES` were run as window programs that write a log, because a DOS window can lock this machine.

## Result

| Test | Result |
|---|---|
| Survey | The ACPI table lists both threads, the MP table only the first. The driver uses ACPI. |
| Default setting | No workers, "there is only one processor core", and every call runs on the normal processor |
| Start, wake, stop, with hyperthreads on | 149 us the first time, then 5 us |
| 1,000 cycles, HLT and MWAIT | Passed, slowest wake 65 us, none stopped by force |
| A worker that faults, and one that hangs | Recovered |
| `VCTEST`, all tests | Stopped by the fault below. After the fix 4,332 checks passed, three times in a row. |
| Install, update, panel setting, remove | Passed |
| Velocity9x's Direct3D test, worker busy and idle | Same results |
| Restart by the test agent's hard reset | Worked again afterwards |

| Measured | Atom N280 |
|---|---|
| Empty job, worker awake | 20 us |
| Empty job, worker asleep | 24 to 32 us |
| Work through a core thread | 7 us, once 16 |
| `VCDEMO`, one core, no driver | 223 ms a picture |
| `VCDEMO`, one core, hyperthread asleep | 223 ms |
| `VCDEMO`, jobs or core thread | 134 and 133 ms, 1.66 times as fast |

A sleeping hyperthread costs nothing here. The gain is for whole-number work that hardly touches memory. Work
that waits on memory, and a game's whole frame time, can differ. `Automatic` therefore stays as it is until
Phase 5 measures a real program.

## The x87 fault

The full test crashed with "exception 10H" at an instruction that cannot cause one. Just before, a job had
divided by zero with x87 errors unmasked, as the test intends.

A probe ran 20 jobs of each kind, while core 0 only counted in whole numbers:

| Job | Exceptions in the program on core 0 |
|---|---|
| No floating point | 0 |
| Divides by zero, errors masked | 0 |
| Divides by zero, errors unmasked | 10 |

Explanation, from how the hardware is documented and not measured: an x87 error also raises the old FERR# signal,
which the chipset turns into IRQ 13. Both threads share the signal. Windows 98 still uses it (CR0.NE is 0), and
blames the program that runs on core 0. That can be any program. It was not seen in any test on the i5-4570, and
emulators do not show it.

Jobs took over the caller's x87 settings, and some compilers unmask these errors. So one program's job could end
another program.

**Decision:** a job starts with x87 errors masked, and keeps the caller's precision and rounding. A division by
zero then gives infinity. `velcore.h` says that a job must not unmask them. The driver cannot prevent it. The test
that does it on purpose now runs only with `VCTEST /x87`.

The new check failed with the old driver on this machine and passes with the new one. The same driver passed
the full test on the i5-4570 and in QEMU (4,345 checks each, 3 workers), and in VMware (4,332, 1 worker).

## Also changed

`VCDEMO` shows tenths, because whole pictures a second are too coarse here.

## Not tested

- Windows' own restart. It hangs on this machine without our driver too (Velocity9x's records), so it says nothing.
- The panel's Test button. It opens a hidden console window, which this machine is not trusted with.
- The second hard reset, after removal, took about three minutes and not under two. Whether somebody helped is not
  recorded.
- Sleep, and hyperthreads on a processor with several cores.

The machine was left without the driver. The test files are in `C:\VCTEST`.
