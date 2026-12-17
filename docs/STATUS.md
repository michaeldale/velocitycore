# What is verified and what is open

Status: open, last updated 2026-12-17

## Verified

In VMs only, on Windows 98 SE, 2026-12-17. Nothing has run on a real machine.

- A package for testers installs, tests and removes as its readme says. A sample draws the
  same pictures on one core and on several. [Record](decisions/2026-12-17-tester-package.md)
- The interface can grow without breaking older programs, display drivers can pass on new
  memory types, the cores survive sleep in VMware, and they are left alone when another
  multi-core driver is loaded. [Record](decisions/2026-12-17-interface-version-1.md)
- `VCSETUP.EXE` installs, updates without a restart, refuses to go back to an older version, and
  removes. `VCPANEL.EXE` shows the cores and their load, with a taskbar icon, settings, a test
  and a report. [Record](decisions/2026-12-17-phase3-setup-and-panel.md)
- Programs and other VxDs run jobs and core threads on the workers, with their own memory,
  time limits and features. Bad pointers, Windows calls, endless loops and a killed program
  are contained. A worker can draw on the DirectDraw screen.
  [Record](decisions/2026-12-17-phase2-jobs.md)
- `VELCORE.VXD` starts, wakes, stops and restarts cores: 1,000 cycles in eight processor
  layouts in QEMU and in VMware. Restart, shutdown, removal and MS-DOS mode are clean
  with cores running, and a faulted or hung core is recovered.
  [Record](decisions/2026-12-17-phase1-start-sleep-stop.md)
- `VELCORE.VXD` installs, updates, disables, enables and
  removes through Device Manager without a restart, and Safe Mode skips it (VMware).
  [Record](decisions/2026-12-17-phase0-install.md)
- Glidulator's driver starts extra cores and runs jobs on them in QEMU and VMware.
  [Record](decisions/2026-12-17-phase0-cores-in-vms.md)
- The CPU table and topology code passes 64 host checks, the queue and memory rules 70,
  the numbers of the interface 94, and the survey tool reads the
  ACPI and MP tables correctly in both VMs.

## Known from other projects, not repeated by us

From reading their source and documents on 2026-12-17:

- Glidulator's `GLSMP.VXD` runs drawing code on other cores under Windows 98 on an
  i7-4770T and an i7-4790. GLQuake went from 15.4 to 38.8 fps on four cores.
- smp.vxd is reported working by its author and users on several Intel machines and
  one AMD machine. One user's QEMU guest found no extra cores.
- APEMU's source starts a core from DOS and keeps it under Windows 9x. Its zip has no
  Windows results. See the [review](decisions/2026-12-17-apemu-review.md).

## Open

| Question | Answered in |
|---|---|
| Do cores come back after a real sleep? Tried only in VMware. | Hardware gate |
| Is anything missing in the interface for Velocity9x? Then freeze version 1. | Velocity9x trial |
| Does it all hold with KernelEx installed? | Before testers use it |
| A MinGW version of the library | Before release |
| Can a driver hear of a finished job sooner than 20 ms? | When a driver needs it |
| Does MWAIT work, and is the BIOS parking loop there, on real machines? | Hardware gate |
| Does 98 SE keep SSE state on core 0 across thread switches? | Hardware gate |
| What does it cost to hand over a job, and to feed a core thread? | Hardware gate |
| Do sleeping cores slow core 0? | Hardware gate |
| Does it work on AMD? | Hardware gate |
| Is there a real gain in Velocity9x's software Direct3D? | Phase 4 |
| Is the Atom's hyperthread worth using? | Phase 5 |
