# VelocityCore roadmap

Status: open. Phase 0 has not started.

The design, risks and full exit tests are in
[docs/plans/multi-core-driver.md](docs/plans/multi-core-driver.md). This page
tracks progress only.

| Phase | Goal | Where | State |
|---|---|---|---|
| 0 | Start extra cores with existing code; install an empty driver as a device | VMs | Not started |
| 1 | Start, sleep and stop cores | VMs | Not started |
| 2 | Jobs, core threads, memory, faults, library, self-test | VMs | Not started |
| Gate | Repeat 1 and 2 on real machines and measure the cost of handing over work | Real machines, needs Michael's OK | Not started |
| 3 | Installer, control panel, tester report | 98 SE | Not started |
| 4 | Velocity9x software Direct3D as the first client. Stop here if there is no clear gain. | Real machines | Not started |
| 5 | Hyperthreading on the Atom netbook | Real machines | Not started |
| 6 | Release with SDK and samples | | Not started |

## Still to decide

- Licence, before the first public release
- Whether to contact the smp.vxd and Glidulator authors, reviewed after Phase 0
- Final name
