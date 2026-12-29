# VelocityCore roadmap

Status: in progress. Phases 0 to 2 passed in VMs on 2026-12-17, and on two real machines the same day.

The design, risks and full exit tests are in
[docs/plans/multi-core-driver.md](docs/plans/multi-core-driver.md). This page
tracks progress only.

| Phase | Goal | Where | State |
|---|---|---|---|
| 0 | Start extra cores with existing code; install an empty driver as a device | VMs | Done 2026-12-17: [cores](docs/decisions/2026-12-17-phase0-cores-in-vms.md), [install](docs/decisions/2026-12-17-phase0-install.md) |
| 1 | Start, sleep and stop cores | VMs | Done 2026-12-17: [record](docs/decisions/2026-12-17-phase1-start-sleep-stop.md). |
| 2 | Jobs, core threads, memory, faults, library, self-test | VMs | Done 2026-12-17: [record](docs/decisions/2026-12-17-phase2-jobs.md). Not run with KernelEx. MinGW library 2026-12-29: [record](docs/decisions/2026-12-29-mingw-library.md). |
| Gate | Repeat 1 and 2 on real machines and measure the cost of handing over work | Real machines, each needs Michael's OK | i5-4570 passed 2026-12-17: [record](docs/decisions/2026-12-17-first-real-machine-i5-4570.md). Netbook passed 2026-12-17: [record](docs/decisions/2026-12-17-atom-netbook-hyperthread.md). HP t630, AMD, passed 2026-12-29: [record](docs/decisions/2026-12-29-hp-t630-first-amd.md). Still to do: sleep, AVX, the Pentium III. |
| 3 | Installer, control panel, tester report | 98 SE | Built and passed in VMs 2026-12-17: [record](docs/decisions/2026-12-17-phase3-setup-and-panel.md). [Package](docs/decisions/2026-12-17-tester-package.md) ready. Not tried by a tester. Update check in use since 0.1.2, 2026-12-29: [record](docs/decisions/2026-12-29-update-check.md). Report button built 2026-12-29, for 0.1.3: [record](docs/decisions/2026-12-29-send-report.md). |
| 4 | Velocity9x software Direct3D as the first client. Stop here if there is no clear gain. | Real machines | Parked until after the next Velocity9x release |
| 5 | Hyperthreading on the Atom netbook | Real machines | It works, 1.66 times as fast in the demo. Not measured in a real program. |
| 6 | Release with SDK and samples | | Pre-releases on GitHub, source and test zip: 0.1.0 on 2026-12-27, 0.1.1 and 0.1.2 on 2026-12-29. 0.1.2 is the first that is signed. A zip for programmers is ready for 0.1.3. What it takes for others to use it: [adoption plan](docs/plans/adoption.md) |

## Making it useful to other people

[docs/plans/adoption.md](docs/plans/adoption.md), most useful first: a MinGW library ([done](docs/decisions/2026-12-29-mingw-library.md)
2026-12-29, but for the netbook), freezing interface version 1
([done](docs/decisions/2026-12-29-interface-version-1-frozen.md) 2026-12-29),
small samples, one well-known program made faster, a results table from testers, more hardware, other Windows
versions, a public release, a demonstration, and the rest of the speed review. The samples and the first part of the
speed review are done too, and the public release is started.

## Still to decide

- Whether to contact the smp.vxd and Glidulator authors, due for review now that Phase 0 is done
- Final name
