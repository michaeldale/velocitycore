# Decision records

Choices, and measured facts about CPUs, BIOSes, VMs and Windows, with the evidence.
Newest first. Include what the evidence ruled out.

Start a record like this:

```
# <The decision or finding, in one line>

Status: accepted
Date: YYYY-MM-DD

## Context
## Options
## Decision
## Consequences
```

- [2026-12-29 The panel can send a report, and shows all of it first](2026-12-29-send-report.md)
- [2026-12-29 The library builds with MinGW and passes every test](2026-12-29-mingw-library.md)
- [2026-12-29 It works on the first AMD computer, an HP t630: four cores draw 3.9 times as fast](2026-12-29-hp-t630-first-amd.md)
- [2026-12-29 The panel can check for updates, and installs only what is signed](2026-12-29-update-check.md)
- [2026-12-29 Interface version 1 is frozen as 0.1.0 published it](2026-12-29-interface-version-1-frozen.md)
- [2026-12-18 VelocityCore is licensed under MIT](2026-12-18-mit-licence.md)
- [2026-12-18 What Glidulator does for speed that VelocityCore does not](2026-12-18-glidulator-performance-review.md)
- [2026-12-18 Velocity9x's trial findings: a wait that gives the hyperthread back,
  write-combined memory on a worker, and opening without the module](2026-12-18-velocity9x-trial-findings.md)
- [2026-12-17 The Atom's hyperthread works and draws 1.66 times as fast, but shares its x87
  errors with Windows](2026-12-17-atom-netbook-hyperthread.md)
- [2026-12-17 It works on the first real machine, an i5-4570: four cores draw 3.7 times as
  fast](2026-12-17-first-real-machine-i5-4570.md)
- [2026-12-17 The tester package is ready, and a second code review found 13 more
  faults](2026-12-17-tester-package.md)
- [2026-12-17 A program built for interface version 1 keeps working with later drivers,
  and with none](2026-12-17-interface-version-1.md)
- [2026-12-17 Setup updates the driver without a restart, and a panel shows and controls
  the cores](2026-12-17-phase3-setup-and-panel.md)
- [2026-12-17 Programs and drivers can run jobs and core threads on other cores, and bad
  code is contained](2026-12-17-phase2-jobs.md)
- [2026-12-17 Our own driver starts, sleeps, wakes and stops cores, and parks them in
  the BIOS](2026-12-17-phase1-start-sleep-stop.md)
- [2026-12-17 Extra cores start in QEMU and VMware, but the MP table can leave cores
  out](2026-12-17-phase0-cores-in-vms.md)
- [2026-12-17 The driver installs as a root device on 98 SE, and can be installed
  silently through the registry](2026-12-17-phase0-install.md)
- [2026-12-17 APEMU runs device emulators on a spare core: use it as a test and a
  source of facts, not code](2026-12-17-apemu-review.md)
- [2026-12-17 Build from the ground up, and run only code written for it: not a fork
  of GLSMP.VXD, and not smp.vxd's moving of Windows threads](2026-12-17-ground-up-build.md)
