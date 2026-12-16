# APEMU runs device emulators on a spare core: use it as a test and a source of facts, not code

Status: accepted
Date: 2026-12-17. Michael asked for the findings to be added to the plan.

## Context

`Fortesting.zip` (SHA-256 `8c3f5236...2b302`, loader build 1797249051) holds APEMU,
also called APCore. Its source was read on 2026-12-17. **Nothing in it was run**, so
everything below is what the code says, not what it was seen to do.

`APEMU.COM` starts a spare core from DOS, before Windows loads. The core runs one
emulated device full time: Voodoo 1, Voodoo 2, Voodoo 2 SLI or Gravis UltraSound.
`APBRIDGE.VXD` traps the device's ports and memory under Windows 9x and passes each
access to that core through shared memory. It is close to our core thread, but has no
jobs, no sharing between clients and no way to stop a core.

The zip has no results from Windows and no speed figures. The UltraSound README says
the link to real hardware is untested.

Licence: the UltraSound module says GPL 2 or later. The Voodoo code appears to come
from PCem, which is GPL. No licence text was found in the main source bundle.

## What was found

| Subject | What APEMU does | Where |
|---|---|---|
| Start timing | 20 ms after INIT, two startup IPIs 200 us apart, 500 ms wait, three attempts | `loader.asm`, `send_init_sipi_seq`, `wait_for_apok` |
| Core that does not answer | Sends INIT again so it cannot start later | `loader.asm`, `park_target_ap` |
| Two cores in one startup page | The first claims it with a locked compare; any other halts | `trampoline.asm`, `PARAM_OWNER` |
| Progress | The core writes a code at each startup stage, and the loader prints it on failure | `trampoline.asm`, `PARAM_STAGE` |
| GDT | The Voodoo modules move it out of the startup page, which DOS gets back | `v1test_mod.c`, `install_ap_gdt` |
| Loading the VxD | Returned from INT 2Fh AX=1605h, with no `SYSTEM.INI` entry | `loader.asm`, `.win9x_startup` |
| Device Manager | The VxD creates its device entries through Configuration Manager | `apbridge.asm`, `.init_complete` |

Faults to avoid:

- The VxD waits for the other core with no timeout. A dead core hangs Windows.
- `GUS.MOD` sends its interrupt to the DOS vector, 0Dh for IRQ 5. In protected mode
  that is the general protection fault.
- Its cores spin and never sleep.
- It does not tell hyperthreads apart, so it can pick core 0's sibling.
- It does not copy core 0's MTRRs to the other cores.

## Options

1. Reuse parts of the code.
2. Use the facts and run the programs as a test, but copy nothing.
3. Ignore it.

## Decision

Option 2. Code from APEMU is not copied, for the same reason as Glidulator: the
licence of this project stays open.

## Consequences

The [plan](../plans/multi-core-driver.md) changes:

- A core that misses its start limit is sent INIT, and the startup page has an owner
  and a progress code (4.1). The start limit must be measured, as 100 ms may be short.
- APEMU is detected and treated as a conflict (section 8). It answers INT 2Fh
  AX=C000h with AL=FFh and ES:BX pointing to `APRG`. Its VxD is named `APBRIDGE`.
- Phase 0 may run `APEMU.COM` with `GUS.MOD` as a second test of core startup. It
  needs DOS without EMM386 and a 64-bit CPU. The Voodoo modules also need AVX. The
  programs are unsigned and run in ring 0, so use only a VM that can be rolled back.
- The INT 2Fh and Configuration Manager routes are fallbacks for the Phase 0 install
  spike if the INF does not work.

Not settled: a core sent INIT waits for a startup IPI, and Glidulator measured slow
USB keyboard access under DOS from cores left that way. This is accepted only for
cores that failed to start, and needs a check on real hardware.
