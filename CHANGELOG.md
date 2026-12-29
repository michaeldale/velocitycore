# Changelog

All notable VelocityCore changes are recorded here, newest first. Versions are
`major.minor.patch`. The version in `include/velocitycore/build.h` is the one
being worked on, and the top entry here must match it. Builds also carry a build
ID, so a tested file can be traced to its source.

Interface version 1 is frozen as 0.1.0 has it. Later versions can add to it, but do not change it.

Each user-visible change says what was tested and on which machine, or says that
it was not tested.

## 0.1.3 - 2026-12-29

A pre-release for testing. Not tested: KernelEx, sleep on a real computer, and any Windows other than 98 SE. The driver
is that of 0.1.2, but for its version number.

- **Send report**, a new button in the panel. It shows the whole report, asks what happened if you want to say, and sends
  it to michaeldale.com.au only when you press Send. You get a code to quote. The report has no names, files or addresses
  of yours. It now names the graphics card, with its PCI ID. Tested on Windows 98 SE in QEMU against a made-up server, and once from the HP t630 to the real one.
  [Record](docs/decisions/2026-12-29-send-report.md)
- **A zip for programmers**, `VelocityCoreSDK-<version>.zip`: the library for Open Watcom and for MinGW, the headers, the
  guide, the samples with a batch file for each compiler, and the driver to ship with your program. You no longer have to
  build VelocityCore to use it. The samples were built from the zip alone with both compilers and run on Windows 98 SE in
  QEMU, with and without the driver.
- **The library for MinGW**, `libvelcore.a`, from the same source and with the same calls. Build it with
  `scripts/build-mingw.ps1`. The full test built with GCC passed in QEMU, on the i5-4570 and on the HP t630. The Open
  Watcom library has not changed. [Record](docs/decisions/2026-12-29-mingw-library.md)

## 0.1.2 - 2026-12-29

A pre-release for testing. Not tested: KernelEx, sleep on a real computer, and any Windows other than 98 SE.

- **Fixed: on some computers the driver would have reset the core Windows runs on**, when the first program used it. It
  took that core's number from CPUID, and a BIOS can change it. Found on an HP t630 (AMD GX-420GI) before it
  could happen there. 0.1.0 and 0.1.1 have this fault, so please update.
  [Record](docs/issues/2026-12-29-core-0-taken-for-a-worker-on-amd.md)
- **Tested on an AMD computer for the first time**, the same HP t630. Everything passed, and the demo draws 3.9 times as
  fast on four cores. [Record](docs/decisions/2026-12-29-hp-t630-first-amd.md)
- **Check for updates**, a new button in the panel. It asks michaeldale.com.au for a newer version when you press it,
  never by itself, and sends only the version you have. A new version is installed only if its signature is right.
  Installing an update was tested on Windows 98 SE in QEMU against a made-up server. The real server was reached from
  QEMU and from a real computer. 0.1.1 and older do not have the button: run the new `VCSETUP.EXE` once.
  [Record](docs/decisions/2026-12-29-update-check.md)
- The zip is now called `VelocityCore-<version>-win32.zip`, as the update server needs.
- `vcParallelFor` shares loops of many small pieces much more cheaply: on the i5-4570, a loop of tiny pieces takes a
  ninth of the time and one of small pieces a third. Loops of large pieces, and the netbook, are as before. Only the
  library changed, so a program gets this when it is linked again. Full test passed in QEMU, on the i5-4570 and on the
  Atom N280 netbook. [Record](docs/decisions/2026-12-18-glidulator-performance-review.md)
- `VCBENCH /share` times shared loops, and `/load` uses the driver beside it when none is installed.
- Three small samples to start from, in `samples/`: an image filter, a sound mixer, and a driver that runs a job. They
  give the same result with and without VelocityCore. Tested on Windows 98 SE in QEMU and on the
  netbook with the driver, and on the i5-4570 without it.

## 0.1.1 - 2026-12-29

A pre-release for testing. Not tested, as for 0.1.0: AMD processors, KernelEx, sleep on a real computer, and any
Windows other than 98 SE. This version ran in QEMU only; earlier builds ran on two real computers. The files are not
signed.

- **The programming interface is frozen** as 0.1.0 published it. A program or driver built for 0.1.0 works with
  this version, and nothing in this version changes the interface. The build now checks every call as well as the
  numbers, and the test programs of 0.1.0 passed with this driver in QEMU.
  [Record](docs/decisions/2026-12-29-interface-version-1-frozen.md)
- The driver leaves the cores alone when [w9xSMP](https://github.com/VasilijP/w9xSMP) has them, and the panel says
  so. Before, the first program to use VelocityCore would have reset cores that w9xSMP was using. Use only one of
  the two in a Windows session. Tested in QEMU on Windows 98 SE with a made-up copy of w9xSMP's memory block, not
  with w9xSMP itself, and not on a real computer.

## 0.1.0 - 2026-12-27

First public version, a pre-release for testing. Not tested: AMD processors, KernelEx, sleep on a real
computer, and any Windows other than 98 SE. The interface may still change. The files are not signed.


- Repository set up: documentation layout, version header and
  `scripts/check-tree.ps1`.
- [Design and phases](docs/plans/multi-core-driver.md) written.
- `VELCORE.VXD` starts, sleeps, wakes and stops the other cores when the test tool
  `VCCORES.EXE` asks. Tested on Windows 98 SE in QEMU and
  VMware.
- Programs and VxDs can run jobs and core threads on the other cores, through
  `velcore.h` and `velcore.lib` (Open Watcom) or the driver's table. With no driver or
  no spare core the same calls run on core 0. `VCTEST.EXE` tests it all. Tested on
  Windows 98 SE in QEMU and VMware. The interface is not final.
- `VCDEMO.EXE` draws pictures with one core, with jobs and with core threads. Its source in
  `samples/` shows how to use the library. Tested on Windows 98 SE in VMware and QEMU.
- A zip for testers, with a readme. The programs have the logo.
- Later drivers will accept programs built for this interface, and programs can ask for
  features with `vcHas`. `vcMemoryTypesChanged` gives the cores a display driver's new
  memory types. The cores are stopped for sleep and started again afterwards, and are left
  alone if GLSMP.VXD, smp.vxd or APEMU is loaded. Tested on Windows 98 SE in VMware and
  QEMU; sleep in VMware only.
- `VELCORE.VXD` installs as a system device. `VCSETUP.EXE` installs, updates and removes
  it, with questions or silently, and never replaces a newer version. Tested on Windows
  98 SE in VMware and QEMU.
- `VCPANEL.EXE` shows the cores and their load, with an icon in the taskbar if wanted. It
  has the settings, a test and a report to send. Tested on Windows 98 SE in VMware and
  QEMU.
- First real machine: all of it passes on an i5-4570 (4 cores) under Windows 98 SE, except
  sleep, which was not tried there.
- On PCs whose memory reaches above 2 GB, system memory is no longer taken for a graphics
  card's. Tested on the i5-4570, in QEMU and in VMware.
- Setup replaces another build with the same version number. Tested on the i5-4570 and in QEMU.
- `VCDEMO.EXE` shows a steady figure. Tested on the i5-4570 and the netbook.
- Second real machine: an Atom N280 netbook, with its hyperthread switched on in the panel.
- Opening VelocityCore, or registering memory, could lock up Windows if another program was
  loading at that moment. Found by the Velocity9x trial. Fixed: 10 restarts in VMware without
  a lock-up, where most had locked before. [Record](docs/issues/2026-12-17-first-use-deadlock.md)
- x87 errors are always masked in jobs. On the Atom, Windows took an error in a job for one of
  whatever program was running, and ended that. Tested on the netbook, the i5-4570, in QEMU
  and in VMware.
- `vcWaitFor` waits until a word holds a value. Where the worker is the normal processor's own
  hyperthread, the driver sleeps there in MWAIT, so the wait no longer slows the worker as a
  loop of `vcRelax` does: on the Atom netbook the work went from 9.7% to 3.6% slower than on
  the normal processor. Elsewhere it loops as before. Asked for by the Velocity9x trial.
  [Record](docs/decisions/2026-12-18-velocity9x-trial-findings.md)
- `VCTEST` checks that a worker writes write-combined memory as such after
  `vcMemoryTypesChanged`, and uncached before it. Passed on the netbook and the i5-4570. The README has a
  section for display drivers.
- `vcOpenEx` with `VC_OPEN_NO_MODULE` opens without registering the whole calling module, for
  a large DLL that needs a small part of itself on the workers; the program registers that
  part. Asked for by the Velocity9x trial. Tested on the netbook.
- Core threads look for work for a time, not a number of tries, and `vcThreadSpin` sets how long:
  by default 200 us on real cores, so work that comes often no longer wakes a sleeping core each
  time, and 5 us on hyperthreads, where looking slows the other thread. An idle worker looks
  for 50 us. On the i5-4570 work that comes every 47 us now starts 2,000 cycles sooner, about 5%
  of each hand-over, and core 0 was not slowed. Also tested on the netbook.
  [Record](docs/decisions/2026-12-18-glidulator-performance-review.md)
- VelocityCore is under the MIT licence, in `LICENSE`, and the tester package carries it.
- A guide for people who use VelocityCore in their programs and drivers:
  [docs/integration.md](docs/integration.md). Its examples were built and run on the i5-4570.
- `VCBENCH.EXE` times the hand-over to a core thread, waiting in a loop or with `vcWaitFor`.
- Setup no longer swaps a driver Windows has loaded: the new file loads at the next restart, and
  `VCSETUP` says so and exits with 3. Before, two builds of the same version could not be told
  apart. Every driver now carries its build ("-dirty-" and the time for a build from changed
  files), and `VCSETUP /list` names the build loaded and the size, CRC32, SHA-256 and build of
  the file on disk. `VCSTAT` shows the build too. Tested in QEMU and on the netbook.
- `VCPERIOD.EXE` shows how many 1 ms timer periods Windows still grants. Windows 98 SE grants
  255 and does not take back those of a program that exits or is killed without ending them;
  then 3DMark03 stops at "Timer hardware not found"; this was reproduced on the netbook with and
  without VelocityCore. Its line ends in a verdict ("timer works", "used up: none left" or
  "timer not answering") and says whether the multimedia clock moves. On the i5-4570 about one
  agent reset in ten brings up a boot whose timer does not answer, also with VelocityCore not
  loaded; VelocityCore does not cause either.
  [Issue](docs/issues/2026-12-19-3dmark03-timer-hardware-not-found.md)
- `VCSURVEY.EXE` reports the processors, APIC, memory types, and SSE and AVX support
  of a machine. It changes nothing. Tested on Windows 98 SE in QEMU and VMware.
