# VelocityCore: working agreement

A Windows 9x VxD that starts the CPU cores Windows leaves idle and runs code
written for it on them, plus the library programs use to reach it. The working
practices follow Velocity9x (`C:\everything\velocity9x`).

Read `docs/plans/multi-core-driver.md` before changing the design.

## Current limits

- **VMs, the i5-4570, the Atom netbook and the HP t630 only.** Michael allowed the first two on
  17 Dec 2026 and the t630 on 29 Dec 2026. Restart the t630 with the agent's `reset`, not `reboot`. Do not run anything from this project on another real machine until he
  says so. A fault here
  can lock the machine hard.
- **Ground-up code.** Do not copy code from Glidulator (GPL), smp.vxd (MIT), Linux
  (GPL), APEMU or KernelEx (GPL). Reading them for how the hardware and Windows behave is fine; cite the file and
  commit. This project is MIT (`LICENSE`), so GPL code can never come in, not even lines
  quoted in a script that builds or patches it. The one exception is code that Michael alone wrote and has released
  here under MIT: Velocity9x's update code (`docs/decisions/2026-12-29-update-check.md`). Ask him before taking more.
- **Do not contact** the authors of those projects, or post about this one, unless
  Michael asks.

## Verify before you claim

- `./scripts/check-tree.ps1` checks the documents, links, indexes and version. Run
  it before every commit.
- `./scripts/build.ps1` runs the host tests, then builds the driver and tools. Run it
  after changing code. It needs Open Watcom and the Windows 98 DDK.
- `./scripts/run-qemu-matrix.ps1` runs the survey in QEMU in every processor layout.
  It takes several minutes.
- `./scripts/run-qemu-matrix.ps1 -Cores` runs our own start, wake and stop tests in
  every processor layout. Run it after changing `src/worker`, `src/vxd/cores.c` or
  `src/common`. `run-cores.ps1` runs them in a guest that is already up.
- `./scripts/run-qemu-matrix.ps1 -Jobs` does the same for jobs and core threads. Run it
  after changing the driver, the workers or `src/lib`. `run-jobs.ps1` runs them in a guest
  that is already up.
- `./scripts/run-qemu-matrix.ps1 -Jobs -Released` runs the published test programs of 0.1.0
  with the new driver. Run it after changing the driver.
- `./scripts/build-mingw.ps1` builds the library for MinGW, with GCC in `C:\mingw32`, and its host tests. Run it, and
  `./scripts/run-qemu-matrix.ps1 -Jobs -MinGW`, after changing `src/lib`, `velcore.h` or `VCTEST`.
- `./scripts/run-w9xsmp.ps1` tests in QEMU that the driver leaves the cores alone while a
  made-up w9xSMP block is in DOS memory. Run it after changing how cores are started.
- `./scripts/run-samples.ps1` runs the small samples in QEMU with and without the driver and
  compares what they make. Run it after changing `samples` or `src/lib`.
- `check-driver.ps1` is called by the run scripts and stops them when the guest has another
  driver loaded than the build to test. Install the build with `VCSETUP /driver` and restart
  the guest, or remove the driver.
- `./scripts/run-update.ps1` tests `VCUPDATE` in QEMU against a made-up server on this PC: bad releases are refused and
  a good one is installed. Run it after changing `tools/update`, `tools/setup`, or the signature, zip or protocol code
  in `src/common`. Its builds trust a public test key and must never be given to anybody.
- `./scripts/run-report.ps1` tests "Send report" the same way. Run it after changing `tools/update` or the panel's report.
- `package-sdk.ps1` makes the zip for programmers, and `./scripts/test-sdk.ps1` builds the samples from it alone with both
  compilers and runs them in QEMU. Run both after changing `samples`, the public headers, the guide or the libraries, and
  for a release.
- `package.ps1` makes the zip for testers, from a committed tree. `sign-release.ps1` signs it, with a key only Michael
  has.
- `run-soak.ps1` compares results for a long time while Windows pages. Not required for now
  (Michael, 17 Dec 2026). Run it only when asked. Add each
  new gate here as it is created.

Never report a change as working because the code looks right. Either a check
passed, or a guest or machine produced evidence, or say that it is untested.

A VM result is not a hardware result. VMs can hide timing, APIC and TLB faults,
and their speed figures do not count. Name the VM or machine every time.

## Where things are recorded

| Folder | Use | File name |
|---|---|---|
| `docs/plans/` | Work that takes more than one session | `<topic>.md` |
| `docs/decisions/` | A choice, or a measured fact about a CPU, BIOS, VM or Windows, with its evidence and the ideas it ruled out | `YYYY-MM-DD-<topic>.md` |
| `docs/issues/` | A fault that was seen. Add to the record, do not rewrite it. | `YYYY-MM-DD-<symptom>.md` |
| `docs/handoffs/` | State a later session needs to continue | `YYYY-MM-DD-<topic>.md` |

- The line under the title is always `Status:`, starting with `open`,
  `in progress`, `accepted`, `done`, `parked`, `unreproduced` or
  `superseded by <link>`.
- Add every record to its folder's `README.md` in the same commit.
- Update `docs/STATUS.md` when something becomes verified or stops being true, and
  `PLAN.md` when a phase changes state.
- Search these folders before investigating something again.

## Version and changelog

- `include/velocitycore/build.h` is the only source of the version. Scripts and
  packages read it from there.
- The top entry in `CHANGELOG.md` and the README's **Current version** match it.
- Raise the version straight after a release, and open a new
  `## X.Y.Z - not yet released` entry.
- Add user-visible changes to the changelog in the same commit.

## C and assembly

- C89 with Open Watcom, built against the Windows 98 DDK at `C:\98DDK`. DDK files
  are never copied into the repository.
- No `enum` in shared headers. Use fixed-width types, because the structures cross
  between the driver and its clients.
- Every shared structure starts with its size. Changing one is an interface change
  and needs a new API version.
- Interface version 1 is frozen as 0.1.0 has it
  (`docs/decisions/2026-12-29-interface-version-1-frozen.md`). Only add to it, by the rules
  in `driver.h`. If `tests/host/test_interface.c` fails, the change is wrong, not the test.
- Everything not exported is `static`.
- Public names start `vc` or `VC_`. Internal driver names start `velcore_`.
- Put decisions in plain C that can be tested on the host: table parsing, core
  selection, queue rules. Keep the VxD to the parts that need ring 0.
- Every wait on another core has a timeout.
- Comments explain what a block does and why. Register-level code cites the manual
  or record that supports it.

Where a fault can be reproduced in a host test, write the failing test first.

## Scope and commits

- Change what the task needs and no more.
- Work on `main`. Push to `origin` (GitLab). GitHub is the public copy: push there only
  when Michael asks for that push.
- Commit subjects are imperative, under about 80 characters, and say what was found
  or changed. The body says why, what was measured and where, and which checks ran.

## Writing

Plain engineering English, few words. Say when something is uncertain or was not
checked. No em dashes or en dashes.
