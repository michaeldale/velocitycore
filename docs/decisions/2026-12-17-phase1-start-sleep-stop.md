# Our own driver starts, sleeps, wakes and stops cores, and parks them in the BIOS

Status: accepted
Date: 2026-12-17

## Context

Phase 1 had to start, sleep and stop cores with our own code: 1,000 cycles, then a clean restart,
shutdown and MS-DOS mode. All runs are Windows 98 SE in VMs. Nothing has run on a real machine, and
the times below describe the VMs only.

## How it works

- `src/common/select.c` finds and chooses the cores. Plain C, with host tests.
- `src/vxd/cores.c` runs on core 0 and does the rest. Core 0's local APIC is on only while one IPI is
  sent, with interrupts off, and is then put back as Windows had it.
- `src/worker/` is the code the other cores run. It is copied into the driver's own locked block, so a
  worker uses nothing that Windows can move or unload. Its page directory maps that block and the
  startup page, for ring 0, and nothing else.
- A worker sleeps in MWAIT where the CPU gives a usable line size, otherwise in HLT, woken by an NMI.
  An NMI that arrives just before HLT would be lost, so its handler sends the worker back to look again.
- To stop, a worker returns to real mode and halts in a HLT loop found in the BIOS ROM. No memory of
  ours is in use after that. The idea is from Glidulator; the code is ours.
- A core that faulted, hangs or answered too late is restarted straight into that ROM loop.

## What was seen

Each run starts all workers, wakes each one three times, and stops them. Every start, wake and stop
is checked. No wake was missed, none was stopped by force and no memory was kept in any of them.

| Guest | Workers | Found by | 1,000 cycles | Fault and hang |
|---|---|---|---|---|
| QEMU 11.1, pentium2, 1 CPU | 0 | MP table | refused: one core | - |
| QEMU, 4 CPUs, one package, ACPI off | 3 | trying unlisted IDs | passed | recovered |
| QEMU, 4 packages, ACPI off | 3 | MP table | passed | recovered |
| QEMU, 4 CPUs, ACPI on | 3 | ACPI table | passed | recovered |
| QEMU, core2duo, 2 cores | 1 | trying unlisted IDs | passed | recovered |
| QEMU, n270, 1 core, 2 threads | 0, or 1 with `/all` | trying unlisted IDs | passed with `/all` | not run |
| QEMU, Nehalem, 2 cores, 4 threads | 1, or 3 with `/all` | trying unlisted IDs | passed, both ways | recovered |
| QEMU, phenom, 4 cores | 3 | trying unlisted IDs | passed, with HLT and with MWAIT forced | recovered |
| VMware 26, Ryzen 7 7700, 2 CPUs | 1 | ACPI table | passed | recovered |

The ACPI, MWAIT and VMware rows ran on the final build. The other 1,000-cycle runs were made just before
it; the later changes were the "found by" label, which then said "MP table" for unlisted IDs, and the
option that forces MWAIT.

With a core left running:

| Event | Guest | Result |
|---|---|---|
| Restart Windows, three times | VMware | Clean. Cores start again afterwards. |
| Remove the driver | VMware | Cores stopped, driver unloaded |
| Shut down | VMware | Powered off |
| Close the last program using a driver loaded by name | QEMU | Cores halted in the BIOS, seen in the CPU registers |
| Restart in MS-DOS mode, use it, return to Windows | QEMU | The same, before and after using DOS. Cores start again in Windows. |

The slowest start seen was 4.7 ms, in VMware. The limit stays at 100 ms until real machines are
measured.

## Found on the way

- **Windows 98 SE does not load a VxD with an object that is not marked executable.** `CreateFile`
  gives error 2. Open Watcom leaves the mark off data, so `build.ps1` sets it.
- `LGDT` and `LIDT` in 16-bit code load only 24 bits of the address without an operand-size prefix.
- Windows leaves `VELCORE.VXD` in the system folder when the device is removed, and a program that
  opens the driver by name then gets that old copy. `VCSETUP /remove` deletes it.
- QEMU's cores start with 13 or 14 memory type settings different from core 0, and have them again
  after every INIT. VMware's had one, after a restart only. The worker corrects them and checks.
- QEMU reports MWAIT with a line size of zero. That is treated as no MWAIT.

## Not tested

- Any real machine: timing, caches, SMIs, and whether the ROM loop is found.
- MWAIT that really sleeps. QEMU accepts the instructions but does not sleep in them.
- Suspend and resume. The driver does nothing about them yet, so a worker would be lost.
- A BIOS without the HLT loop. The driver then keeps the startup page and halts cores there, which is
  not safe in MS-DOS mode.
- An update through Device Manager while cores run.
- Windows 98, Me and 95.

## Consequences

Phase 2 builds jobs on this. The pages a client registers are added to the workers' page directory.
Suspend must be handled before the first release.
