# A program built for interface version 1 keeps working with later drivers, and with none

Status: accepted. Version 1 was [frozen](2026-12-29-interface-version-1-frozen.md) on 29 Dec 2026, as 0.1.0 has it.
Date: 2026-12-17

## Context

Michael wants Velocity9x to support VelocityCore once and not need an update when the driver changes. It
must also work normally where the driver is not installed. The first interface did the second but not the
first: the driver took only its own exact version and exact structure sizes, so any change would have
left older programs on core 0.

`velcore.lib` is linked into the program. What the library and the driver say to each other is therefore
as permanent as the public header.

## Decision

- **Version** is major and minor. The driver takes every program with the same major version, also one
  built for a later minor version. A driver that brings a version 2 must go on taking version 1.
- **Structures grow at the end.** The driver reads shorter ones as if the rest were zero, takes longer ones
  if what it does not know is zero, and refuses them otherwise. Answers are filled as far as they fit.
- **Features have bits.** A program asks with `vcHas`, not by comparing versions.
- **Unknown requests, flags and calls are refused**, and then the library does without.
- The driver tells the library where its shared memory is and how far apart the slots are.
- `tests/host/test_interface.c` has every number of version 1 written out, and fails the build if one
  moves. `VCTEST /only interface` talks to the driver with those numbers, as an older and a newer program
  would.

Without a driver the library runs everything on core 0. It needs no file of ours to start.

**Freeze version 1 after a trial in Velocity9x and the first real machines**, not before. Until then a
change is allowed, on purpose. At the freeze, keep the library and a test program built that day, and run
them against every later driver.

## Added at the same time

- **`vcMemoryTypesChanged`.** A display driver that changes core 0's MTRRs or PAT calls it, and the workers
  take the same settings, between jobs or in a core thread's wait. Before, they had those of the moment
  they started. Tested by changing an unused PAT entry 40 times and reading it on a worker.
- **Sleep.** `VPOWERD` tells the driver. It stops the cores before, and starts them again afterwards if a
  program is connected. Work of that moment ends with `VC_LOST`; a program starts it again. A forced sleep
  on 98 SE begins with `PF_SUSPEND_PHASE2`, so both phases are handled.
- **Other multi-core drivers.** With `GLSMP`, `SMP` or `APBRIDGE` loaded no core is started, and the reason is
  given. If one is loaded while ours run, ours are lost and not started again.
- **Setup** no longer takes the driver away from a program that uses it. It asks for a restart, which is fine
  (Michael).

## Tested

Windows 98 SE. The full test passes in VMware (4,326 checks, 2 CPUs) and in QEMU with 4 cores, with
`pentium2` (4,331) and before the sleep work with `core2duo` (4,339). Sleep was tried in VMware only, by a program,
four times on the final handling. `GLSMP.VXD` loaded first was tried in QEMU.

## Not tested

- **Sleep on a real machine.** The VMware guest went through Windows' steps, but the virtual machine itself did
  not stop, so whether cores really lost their state is not known.
- `SMP.VXD` and `APBRIDGE.VXD` themselves, and any of the three loaded after our cores have started.
- A change of memory types that matters, such as write-combining video memory.
- A program built with a real later or earlier library. There is only one so far.

## Consequences

A MinGW version of the library must use the same numbers. Velocity9x's use decides what is still missing.
