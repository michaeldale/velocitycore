# What is verified and what is open

Status: open, last updated 2026-12-29

## Verified

- **The zip for programmers** (0.1.3, not yet released): `test-sdk.ps1` unpacks it outside the repository and builds the
  samples and a C++ program with Open Watcom and with MinGW, and the driver sample with the DDK. The filter, the mixer and
  the driver sample from both then ran on Windows 98 SE in QEMU, with the driver from the zip and without it, and made
  the same files. `VCDEMO` was built there but not run.
- **The panel's "Send report"** (0.1.3, not yet released): in QEMU on Windows 98 SE, against a made-up server
  (`run-report.ps1`, 23 checks), and once from the HP t630 to the real one. [Record](decisions/2026-12-29-send-report.md)
- **The library for MinGW** (0.1.3, not yet released): `VCTEST` built with GCC 16.2 passed in QEMU in seven processor
  layouts, on the i5-4570 and on the HP t630 (5,976 checks each). Not run on the netbook. [Record](decisions/2026-12-29-mingw-library.md)
- **The driver of the 0.1.2 release** (build 84206e2d) passed `-Cores` and `-Jobs` in QEMU on 2026-12-29 in seven processor
  layouts, confirmed as the loaded driver before each run. `4cores-acpi` was not run. On real machines the same code ran in
  a build made just before it.
- **On an HP t630 (AMD GX-420GI)**, the third real machine and the first from AMD: full test passed (5,976 checks), also
  with the programs of 0.1.0, 1,000 start cycles with each way to sleep, install, restart and removal. Pictures are
  drawn 3.9 times as fast on four cores. [Record](decisions/2026-12-29-hp-t630-first-amd.md)
- **The driver knows core 0 by its APIC, not by CPUID**, which are not the same on the t630. The older driver would have
  reset core 0 there. The fixed one passed `-Cores`, `-Jobs`, `-Jobs -Released` and `run-w9xsmp.ps1` in QEMU in seven
  layouts, and a start and the quick test on the i5-4570. Not run on the netbook. [Issue](issues/2026-12-29-core-0-taken-for-a-worker-on-amd.md)
- **The panel's update check** (since 0.1.2): in QEMU on Windows 98 SE, against a made-up server, it refused
  releases that were changed, cut short, unsigned or not newer, and installed a good one (`run-update.ps1`, 21 checks). It is
  in use since 0.1.2: a build that says it is 0.1.1 updated to it from the real server in QEMU.
  [Record](decisions/2026-12-29-update-check.md)
- **The library's cheaper sharing of loops** (since 0.1.2): full test passed on 2026-12-29 on the i5-4570
  (5,976 checks), on the Atom netbook with the installed 0.1.0 driver (5,963) and in QEMU in seven processor layouts. On
  the i5-4570 loops of small pieces take a third of the time.
  [Record](decisions/2026-12-18-glidulator-performance-review.md), finding 3
- **The three small samples** give the same results with and without the driver in QEMU (`run-samples.ps1`), and on the
  netbook with it.
- **The driver of the 0.1.1 release** (build e89d1dbe) passed `-Cores` and `-Jobs` in QEMU on 2026-12-29 in seven
  processor layouts, confirmed as the loaded driver before each run. So did the published test programs of 0.1.0
  with it (`-Jobs -Released`), which shows that the
  [frozen interface](decisions/2026-12-29-interface-version-1-frozen.md) still holds. `4cores-acpi` did not reach the
  desktop, as before. Setup updated the published 0.1.0 to it, which took a restart as intended, and removed it. Not
  run on a real machine; earlier builds were.
- **The driver leaves the cores alone when w9xSMP has them:** in QEMU with a made-up block, no INIT reached them and a
  program's work ran on core 0. w9xSMP itself was not run. [Plan, item 1](plans/w9xsmp-review-improvements.md)
- **The driver of the 0.1.0 release** (build dd95c85d) passed `-Jobs` and `-Cores` in QEMU on 2026-12-27 in seven
  processor layouts, confirmed as the loaded driver before each run. `4cores-acpi` did not reach the desktop, as
  before. A first run that day did not count: the guest had an older driver installed, and the tests use an
  installed driver before the one beside them. Not run on a real machine; earlier builds were.

On Windows 98 SE, 2026-12-17, on two real machines, the i5-4570 and the Atom netbook. The rest is
from VMs.

- **On the i5-4570**, a core thread fed every 47 us stays awake and starts 2,000 cycles sooner (5% of the
  hand-over) without slowing core 0, and workers write write-combined memory as such. Full test passed (5,976
  checks). [Record](decisions/2026-12-18-glidulator-performance-review.md)
- **On the Atom N280 netbook**, `vcWaitFor` lets the hyperthread do the same work in 5.6% less time than
  beside a `vcRelax` loop, a worker writes write-combined memory as such after `vcMemoryTypesChanged`, and `vcThreadSignal` does not
  call the driver while the workers use MWAIT. `vcOpenEx` opens without the module. Full test passed (5,359 checks).
  [Record](decisions/2026-12-18-velocity9x-trial-findings.md)
- **On the Atom N280 netbook** the hyperthread of the only core works as a worker, if switched on: full
  test passed (4,332 checks), pictures 1.66 times as fast, no cost while it sleeps.
  [Record](decisions/2026-12-17-atom-netbook-hyperthread.md)
- **On an i5-4570** the driver starts, stops and recovers the three other cores, passes the full test
  (4,340 checks), installs, restarts with the cores busy, and removes. Velocity9x works beside it.
  Pictures are drawn 3.7 times as fast on four cores, and sleeping cores do not slow core 0.
  [Record](decisions/2026-12-17-first-real-machine-i5-4570.md)

- A package for testers installs, tests and removes as its readme says. A sample draws the
  same pictures on one core and on several. [Record](decisions/2026-12-17-tester-package.md)
- The interface can grow without breaking older programs, display drivers can pass on new
  memory types, the cores survive sleep in VMware, and they are left alone when another
  multi-core driver is loaded. [Record](decisions/2026-12-17-interface-version-1.md)
- `VCSETUP.EXE` installs, updates, refuses to go back to an older version, and removes. Over a
  loaded driver an update takes effect at the next restart, and `VCSETUP /list` names the build
  loaded and the size, CRC32, SHA-256 and build on disk (QEMU, netbook;
  [issue](issues/2026-12-19-3dmark03-timer-hardware-not-found.md)). `VCPANEL.EXE` shows the cores and their load, with a taskbar icon, settings, a test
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
- The CPU table and topology code passes 75 host checks, the queue and memory rules 82,
  the calls and numbers of the interface 132, the search for w9xSMP's block 35, and the survey tool reads the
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
| Do cores come back after a real sleep? Tried only in VMware. | Hardware gate, with somebody at the PC |
| Is anything missing in the interface for Velocity9x? Its trial asked for five things, see the plan, and five more on 18 Dec: [record](decisions/2026-12-18-velocity9x-trial-findings.md). `vcOpenEx` lets a program register only parts of its module. Version 1 is [frozen](decisions/2026-12-29-interface-version-1-frozen.md), so what is missing has to be an addition. | Velocity9x trial |
| Does a worker write a real aperture write-combined? Tested with a stand-in on the netbook and the i5-4570. | Velocity9x on the i5-4570 |
| Does looking slow core 0 through turbo? Not seen on the i5-4570, whose turbo under Windows 98 is not known. [Review of Glidulator](decisions/2026-12-18-glidulator-performance-review.md) has three more findings. | A machine with turbo known on |
| Does `vcWaitFor` help Velocity9x's own build, which a spin slowed by 28%? | Velocity9x trial |
| Does the Velocity9x trial pass with the [deadlock](issues/2026-12-17-first-use-deadlock.md) fixed? | Velocity9x trial |
| Does it all hold with KernelEx installed? | Next: 0.1.2 is public without it, and says so |
| Can a driver hear of a finished job sooner than 20 ms? | When a driver needs it |
| Do MWAIT and the BIOS parking loop work on other machines? Yes on the i5-4570 and the t630. | Hardware gate |
| Does 98 SE keep SSE state on core 0 across thread switches? | Hardware gate |
| Costs on other machines. i5-4570: a job 7 to 9 us, a core thread 5 us. | Hardware gate |
| Do sleeping cores slow core 0 where memory or the shared cache is the limit? | Hardware gate |
| Does it work on other AMD processors? Yes on a GX-420GI. | Hardware gate |
| Is there a real gain in Velocity9x's software Direct3D? | Phase 4 |
| Is the Atom's hyperthread worth using in a real program? Yes in `VCDEMO`. | Phase 5 |
