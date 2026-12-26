# Extra cores start in QEMU and VMware, but the MP table can leave cores out

Status: accepted
Date: 2026-12-17

## Context

Phase 0 had to show that extra cores start under Windows 98 SE in a VM, using existing code.
Glidulator's `GLSMP.VXD` (`53210fd`) was built with Open Watcom by `scripts/build-glsmp-reference.py`.
Its driver source is unchanged. Its test program is edited to compile, so this is not its own build.
Logs are in `build/results/`, which git ignores.

*Added 26 Dec 2026:* that script and `run-glsmp-reference.ps1` were removed before the source is
published, because the first quoted lines of Glidulator's GPL code. Our own driver's tests,
`run-qemu-matrix.ps1 -Cores` and `-Jobs`, replaced them after Phase 0.

VM results only. Speed and timing here say nothing about real machines.

## What was seen

"Jobs" means the memory, x87 and deliberate-fault test passed on every core used.

| Guest | Extra cores | Jobs | With RAM being filled | MP table | ACPI table |
|---|---|---|---|---|---|
| QEMU 11.1, 4 CPUs, one package, ACPI off | 3 | passed | passed | 1 CPU | none |
| QEMU, 4 packages, ACPI off | 3 | passed | passed | 4 CPUs | none |
| QEMU, 4 CPUs, one package, ACPI on | 3 | passed | not run | 1 CPU | 4 CPUs |
| QEMU, core2duo, 2 cores | 1 | passed | passed | not read | none |
| QEMU, n270 (Atom), 1 core, 2 threads | 1 | passed with hyperthreads asked for | not run | 1 CPU | none |
| QEMU, Nehalem, 2 cores, 4 threads | 3 | passed on 1, on 3 with hyperthreads | not run | 1 CPU | none |
| QEMU, phenom, 4 cores | 3 | passed only with hyperthreads asked for | not valid | 1 CPU | none |
| VMware 26 on a Ryzen 7 7700, 2 CPUs | 1 | passed | not valid | 2 CPUs | 2 CPUs |

## Findings

- **QEMU's MP table has one entry per package.** A driver that reads only that table finds no extra
  cores in a one-package guest. This probably explains the report that smp.vxd finds none in QEMU.
  GLSMP works because it signals every core without reading a table.
- **GLSMP takes the phenom model's cores for hyperthreads**, because AMD leaves CPUID leaf 4 empty.
  `src/common/topology.c` does not use leaf 4 on AMD. Real AMD chips are not tested.
- **SSE is enabled on core 0 by 98 SE** where the CPU has it (CR4 bit 9), and SSE exceptions are not
  (bit 10). Whether the state survives thread switches is not tested.
- **AVX is not enabled** by 98 SE on the Ryzen, which has AVX and AVX2.
- Windows left the local APIC on with both AMD CPUs and off with the Intel models.
- GLSMP's "heartbeat stuck" line in some QEMU runs is probably not a fault. The counter moves once in
  about a million wait loops and is sampled over 200 ms. The same cores then ran jobs correctly.

## Traps in the guests

- **VMware with 2 CPUs stalls the guest's clock** while the second CPU waits to be started: 4 seconds
  counted as about 20 ms. With 1 CPU the clock is right. Use 1 CPU for work that needs no cores, and
  do not trust times from the 2-CPU guest.
- **The VMware guest breaks with paging on**, with or without our driver: DLLs fail to load from the
  second start. It was set up with `Paging=off`; keep that. Paging tests run in QEMU.
- Its Safe Mode hangs in HIMEM's memory test when chosen from the start-up menu. `WIN /D:M` works.
- QEMU with ACPI on stops at New Hardware wizards before the desktop. Cancel them once.

## Decision

Read the ACPI table first, then the MP table. If neither lists more than one processor but CPUID leaf 1
says the package holds more, try the remaining APIC IDs up to that count, one at a time. Phase 1 tests
this in the one-package QEMU guest.

## Consequences

- QEMU is usable for daily work, with ACPI on or with one core per package.
- The [plan](../plans/multi-core-driver.md), section 4.1, has the extra discovery step.
