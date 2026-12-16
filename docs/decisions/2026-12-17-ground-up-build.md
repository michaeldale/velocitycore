# Build from the ground up, and run only code written for it

Status: accepted
Date: 2026-12-17. Decided by Michael.

## Context

Two drivers already use extra cores under Windows 9x. Both were read on 2026-12-17:
smp.vxd at `eeca7fa` (MIT) and Glidulator's `GLSMP.VXD` at `53210fd` (GPL 2 or
later). Neither was run by us.

| | smp.vxd | GLSMP.VXD |
|---|---|---|
| Idea | Moves a whole Windows thread to another core | Runs a function on another core |
| If the code calls Windows | Faults, returns to core 0, carries on | Job fails |
| Clients at once | Several | One |
| Runs that code at | Ring 3 | Ring 0 |
| Touches the Windows scheduler | Hooks every thread switch, page fault and int 3 | No |
| Finds cores using | MP table only | Broadcast to every core |
| Loaded | `SYSTEM.INI`, at boot | By the game, while it runs |
| Hyperthreads | Not distinguished | Skipped unless `GLIDULATOR_HT=1` |

- smp.vxd's README calls it a concept with large stability and performance issues. At
  boot it waits for each core with no timeout and with interrupts off
  (`smp_init.c`), so a core that does not answer hangs the boot.
- GLSMP.VXD has the simpler model and measured gains. It is built for one program at
  a time, a fault loses that core for the session, and waiting cores spin at full
  speed.

## Options

1. Use or extend smp.vxd.
2. Fork GLSMP.VXD. Fastest start, but the result must be GPL.
3. Write a new driver that follows GLSMP's model.

## Decision

Option 3.

- Code must be written for VelocityCore. Ordinary Windows threads are not moved.
- It may be a job that runs once or a core thread that keeps a core. Both are
  planned, and measurements decide which the first client uses.
- The first client is Velocity9x's software Direct3D.
- Windows 98 SE comes first.
- Testing stays in VMs until Michael allows real machines.

## Consequences

- No code is copied from either project. Facts learned from them are cited.
- The licence stays open and must be settled before the first public release.
- The problems Glidulator documented become requirements in the
  [plan](../plans/multi-core-driver.md).
- The start, stop and memory work both projects have done must be repeated and tested
  here.
