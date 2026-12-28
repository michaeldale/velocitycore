# Velocity9x's trial findings: a wait that gives the hyperthread back, write-combined memory on a worker, and opening without the module

Status: accepted. `vcWaitFor` and `vcOpenEx` are new in version 1, which was [frozen](2026-12-29-interface-version-1-frozen.md) with them on 29 Dec 2026.
Date: 2026-12-18

## Context

Velocity9x tried VelocityCore 0.1.0-test (dafadac5) on the Atom netbook and the i5-4570, and sent five findings.
Its measurement is in Velocity9x's record of 18 Dec 2026, "a Gen3 build handed to the hyperthread costs 3,300
cycles of signal and wake" (commit 2e30f51a). Its caller spun on `vcRelax` until the worker set `done`, and the
build took 48,590 cycles on the worker against 37,800 on the calling thread.

Measured here on the netbook only (Atom N280, one core with two threads, 1,661 cycles a microsecond, Windows 98 SE,
hyperthreads set to "Use all"). Michael allowed it on 18 Dec 2026; the i5-4570 was in use.

New tool: `VCBENCH.EXE` gives a core thread a fixed piece of floating point work, about as long as Velocity9x's
build (35,800 to 37,800 cycles on the normal processor), and times each part of the round trip. It runs each way of
waiting with no gap between pieces (the worker is still awake) and with 150,000 cycles of the caller's own work
between them (the worker has gone to sleep, as in Velocity9x's case). 20,000 and 5,000 pieces, each run twice.

## 1. Waiting on a hyperthread costs the worker

Confirmed, smaller than Velocity9x's 28% for this work.

**Change:** `vcWaitFor(client, address, value, timeout_ms)`. Where a worker is core 0's own hyperthread and the
driver has `VC_FEATURE_WAIT_FOR`, it asks the driver (`VC_DIOC_WAIT_FOR`, 42), which sleeps core 0 in MONITOR and
MWAIT on the word until it is written or an interrupt comes, at most 1 ms a call. Otherwise it loops with `vcRelax`,
and with no workers at all it gives way with `Sleep(0)`, because the work then runs in a Windows thread.

MWAIT cannot be used from ring 3 on the N280: it faults outside ring 0 on every Intel processor of that time. Ring 3
has nothing that gives the core's resources up for a short wait. `Sleep` and `HLT` wait for the next timer interrupt,
which is milliseconds.

The driver offers it only where its workers use MWAIT too (the same processor test, and not on a machine set to
HLT), and checks that the word is in a page the program can read and is present.

| Cycles a piece, netbook | Work on the worker | Signal | Signal to start | Whole trip |
|---|---|---|---|---|
| The same work on the normal processor | 35,765 to 35,940 | | | |
| `vcRelax` loop, worker awake | 39,233 to 39,241 | 73 to 94 | 133 to 178 | 40,284 to 41,744 |
| `vcWaitFor`, worker awake | 37,058 to 37,062 | 164 to 222 | 238 to 247 | 40,025 to 40,776 |
| `vcRelax` loop, worker asleep | 39,244 to 39,251 | 571 to 580 | 2,150 to 2,166 | 41,784 to 44,769 |
| `vcWaitFor`, worker asleep | 36,975 to 37,009 | 700 to 729 | 2,217 to 2,238 | 41,496 to 42,391 |

Three runs of `VCBENCH` with the final library and driver, the last with 8,000 and 2,000 pieces.

- The spin made the work 9.7% slower; `vcWaitFor` made it 3.6% slower. It gets back about two thirds.
- The round trip gains little: from nothing to 5%, about as much as it varies from run to run. The call to ring 0
  and back costs about 3,000 cycles, paid after `done` is written, and that eats most of the gain. For work that the spin slows by 28%, as Velocity9x's does, the gain should be larger. Not
  measured with Velocity9x's build.
- The worker is not slowed while the caller is in the driver's MWAIT. The remaining 3.6% is the caller's way into and
  out of ring 0.

`VCTEST` checks it: 1,000 pieces waited for, and a wait that times out after 100 ms.

## 2. vcThreadSignal while the worker is still awake

**No change: it already does that.** `vcThreadSignal` raises the slot's counter and calls the driver only if the
worker has gone to sleep and sleeps with HLT. Where the workers use MWAIT, as on the N280, it never calls the driver:
the write wakes the worker by itself.

| Netbook | Signal | Signal to start |
|---|---|---|
| Worker awake (in `vcThreadWait`'s 400 looks) | 75 to 93 | 133 to 150 |
| Worker asleep in MWAIT, the netbook's usual setting | 571 to 580 | 2,157 to 2,166 |
| Worker asleep in HLT (`VCBENCH /halt`): the driver is called | 4,265 to 4,533 | 5,203 to 5,361 |

Velocity9x's 1,030 and 3,270 fit the MWAIT case, with its own timing around the call. The 570 cycles are the
locked write to the line the sleeping thread watches; the 2,200 are its wake and return to ring 3. Neither is a
driver call, so there is nothing to skip. The spin was not made longer.

## 3. Write-combined memory on a worker

**Works, and needs `vcMemoryTypesChanged`.** Registration copies the PAT, PCD and PWT bits of each page table entry
into the worker's table, and `vcMemoryTypesChanged` gives the workers core 0's PAT and MTRRs.

New test, `VCTEST /only types`, through `VCTESTD.VXD`: 16 fixed pages stand in for an aperture. They are typed the
way Velocity9x types the HD 4600's aperture: a PAT entry set to WC (here entry 7, which Windows 98 never selects) and
the page table entries selecting it. A 64 KB write is timed on core 0 and in a ring 0 job on the worker, the best
of three. An uncached write is a bus write for each store, so the time shows the type each processor has.

| 64 KB written, netbook | Cycles |
|---|---|
| Core 0, WB as allocated | 34,100 |
| Core 0, entry 7 still UC | 1,022,730 |
| Core 0, entry 7 set to WC | 36,930 |
| Worker, WB | 55,600 |
| Worker, registered as WC, before `vcMemoryTypesChanged` (its entry 7 still UC) | 1,022,150 |
| Worker, after it (its PAT high dword now 01070106) | 50,860 |

All 16,384 words the worker wrote were read back on core 0. The worker's times include core 0 polling the job's
slot on the other hyperthread. Without the call nothing fails: the worker's writes are 20 times slower. The test
checks the times only where uncached and write-combined differ by more than four times, because emulators do not
show memory types.

What a display driver must do, in `velcore.h` and the README:
- register the aperture after its page table entries select the type;
- call `vcMemoryTypesChanged` after writing the PAT or the MTRRs, at start and after a mode change that writes them;
- unregister and register again when the mapping is replaced.

Later the same day on the i5-4570: the worker took 1,864,948 cycles uncached before `vcMemoryTypesChanged` and 10,850
after, the same as core 0 (WB 6,851; full `VCTEST` passed, 5,976 checks). Its PAT high dword was 00070101: entry 5 is
WC there already, as Velocity9x's record of 28 Oct says.

Not tested: a real aperture (GMADR) and an MTRR set to WC; on the i5-4570, whose BIOS covers the aperture with an
uncached MTRR. On both, PAT WC over MTRR UC is WC (SDM vol. 3, table 11-7), and the worker reads the same MTRRs.

## 4. vcOpen registers the whole calling module

**`vcOpenEx` added, see below.** `vcOpen` registers every committed region of the module that contains the
library: code, data and statics, because a worker may only touch registered memory and a program cannot be expected
to name its own sections. For a 1.8 MB HAL that is about 460 pages. Each process's `vcOpen` brings them into memory
and locks them, and they cannot be paged out while any client is open. The physical pages of a DLL are shared, so
this is about 1.8 MB once, not once per process, plus the worker's page tables for each client. Velocity9x saw no
fault. The cost of a `vcOpen` with a module that large has not been measured.

**Added the same day, at Michael's request:** `vcOpenEx(api_version, flags)`. With `VC_OPEN_NO_MODULE` it registers
only the library's own code (about 4.7 KB), and the program registers what its jobs and core threads use with
`vcRegister`. Unknown flags are refused. `vcOpen` is `vcOpenEx` with no flags. Only the library changed; the driver
did not.

**Found while testing it: Open Watcom ends one function in another's code.** When two functions in one object end
the same way, it compiles one to jump into the other's epilogue. `wdis` shows it in the library (`job_code` and the
usual path of `vcLock` return through code before `job_code`) and in `VCTEST` (a core thread function returns through
the end of an unrelated one). So a program must register whole code sections, not the pages of the functions it
hands over, and the library registers all of its own code, not only the part that runs on workers. With only the
function's own pages registered, the core thread faulted at the other function's `ret` when it was stopped (twice
on the netbook, every time). `velcore.h` says so.

`VCTEST /only module` checks it: an unknown flag is refused; a job in code not yet registered faults at that code;
after the program registers its code section from the module's start, it runs; a static still faults; a core
thread that uses `vcLock` runs and stops cleanly. Netbook: passed 3 of 3, and in the full test. The time of `vcOpen`
for `VCTEST` (60 KB of code) is 0 to 3 ms either way, too small to compare; for the 1.8 MB HAL it is not measured.

## 5. Documentation for display drivers

Done: a section in the README. One client per process; the client block and its `vcAlloc` memory go with the
process; what the driver does when a process ends without `vcClose`; write-combined memory; `vcWaitFor`.

## Not VelocityCore's

Not looked into, as Velocity9x asked: the VMware guest's clock with 2 vCPUs, and the netbook `reset` that did not
come back.

## Also checked

- QEMU jobs matrix (`run-qemu-matrix.ps1 -Jobs`): passed in six layouts (5,341 to 5,354 checks, 5,357 to 5,370 with the module test, and 1,017 without
  workers), with `vcWaitFor` spinning there because QEMU gives MONITOR no line size. QEMU shows no memory types in its
  times, so the write-combining times are not checked there. The `4cores-acpi` guest did not reach the desktop, twice,
  and did the same with the build before these changes (dafadac5), so that is the guest, not this change.
- The full `VCTEST` on the netbook: 5,343 checks, none failed, and 5,359 with the module test added.

- The interface numbers (`VC_DIOC_WAIT_FOR` 42, `VC_FEATURE_WAIT_FOR` 2) are in `tests/host/test_interface.c`.
- `VC_API_VERSION` is unchanged. A program built before this works with the new driver, and a program that calls
  `vcWaitFor` with an older driver spins.
