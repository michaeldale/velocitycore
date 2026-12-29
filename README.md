# VelocityCore

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="logo/velocitycore-dark.png">
  <img src="logo/velocitycore.png" alt="VelocityCore" width="480">
</picture>

A driver for Windows 9x that lets programs and other drivers use the CPU cores
Windows leaves idle.

Windows 95, 98 and Me run on one core, however many the machine has.
VelocityCore starts the others and runs code written for it on them. Windows
itself stays on its one core and is not changed.

![The VelocityCore panel with four cores at work, beside the demo](docs/images/panel-and-demo.png)

*The panel and the demo on Windows 98 SE, with 0.1.0. Core 0 runs Windows, and the three extra cores
help to draw the picture. Taken in a QEMU virtual machine with four cores, so its speed says nothing about a
real computer.*

## Current version: 0.1.3, in development. The download is 0.1.2, a pre-release for testing

**This is experimental. It can lock up Windows.** Use it only on a computer whose
contents you can lose, or make a backup first.

- **Tested on little.** It runs jobs on the other cores under Windows 98 SE in virtual
  machines (QEMU and VMware) and on three real computers: an Intel Core i5-4570, an Atom
  N280 netbook and an HP t630 with an AMD GX-420GI. Sleep on a real computer, KernelEx, and other versions of
  Windows are not tested.
- **The interface is frozen.** A program built for version 1, as 0.1.0 has it, keeps
  working with later drivers. [Record](docs/decisions/2026-12-29-interface-version-1-frozen.md)
- **Not together with w9xSMP.** Both want the same cores, so use one of them in a Windows
  session. If w9xSMP has taken the cores, VelocityCore leaves them alone and runs
  programs' work on core 0.
- **Download:** the zip on the [releases page](https://github.com/michaeldale/velocitycore/releases) has the driver,
  setup, panel, demo and tests. Read its `README.TXT` first. The panel can check for
  updates. Do not use 0.1.0 or 0.1.1: on some computers they can lock up Windows
  ([why](docs/issues/2026-12-29-core-0-taken-for-a-worker-on-amd.md)). For your own
  programs there is `VelocityCoreSDK-<version>.zip` from 0.1.3 on, with the library for Open Watcom and MinGW, the
  headers, the [guide](docs/integration.md) and samples. Until then, build the library from the source with
  Open Watcom and the Windows 98 DDK, using `./scripts/build.ps1`.
- **Reports are welcome**, good or bad, with "Send report" in the panel (from 0.1.3) or as [issues](https://github.com/michaeldale/velocitycore/issues).

The design is in the [plan](docs/plans/multi-core-driver.md). See [STATUS.md](docs/STATUS.md) for what
has been built and tested, and the [changelog](CHANGELOG.md) for changes.

## What it is meant to do

- **Work for any project.** A C header and small library for 32-bit programs and
  DLLs, and a call table for other VxDs. It does not need Velocity9x.
- **Offer two ways to use a core.** A *job* is a function that runs once and
  returns. A *core thread* keeps a core and is fed work through shared memory.
- **Run without spare cores.** The same calls run the work on core 0, so a
  program needs only one version of its code.
- **Install as a device.** Update, disable and remove it in Device Manager.
- **Handle hyperthreading separately** from real cores.

## The panel and the taskbar icon

The extra cores sleep until a program asks for them. The panel shows each core and its load, has the
settings, and can run a test or save a report.

![The panel with the extra cores asleep](docs/images/panel-asleep.png)

The load can also be shown beside the clock (enlarged here):

| Extra cores asleep | Extra cores at work, one column for each core |
|---|---|
| ![Taskbar with the VelocityCore logo](docs/images/tray-asleep.png) | ![Taskbar with four load columns](docs/images/tray-running.png) |

## What it will not do

- Make existing games or programs faster. Software has to be written or changed
  to use it.
- Run ordinary Windows threads on other cores, or let code there call Windows.

## Using it

[docs/integration.md](docs/integration.md) is the guide for programs and drivers: building with the library,
jobs and core threads, memory, failures, and shipping the driver with your product. Start from the
[samples](samples): an image filter, a sound mixer, a minimal driver, and the demo.

## For display drivers

A DirectDraw or Direct3D HAL is one DLL whose static data every process shares. A
VelocityCore client is not shared:

- **One client per process.** Call `vcOpen` in each process that draws, and keep the
  `VC_CLIENT` in a table by process ID. The block `vcOpen` returns is in that process's
  own memory, and the driver knows a client by its process and handle, so another
  process cannot use it.
- **Memory goes with its client.** `vcAlloc` memory has the same address in every
  process, but it is freed when the client that allocated it closes. Do not leave
  pointers to it in shared statics for other processes.
- **A process that ends without `vcClose`.** Windows closes its handle and the driver
  closes the client: waiting jobs are cancelled, a running job or core thread is
  stopped (an NMI; a worker that does not react is halted and started again later),
  its `vcAlloc` memory is freed and its registered memory unlocked. Other clients go
  on. `VCTEST`'s kill test ends ten programs that hold every worker.
- **Close it at the last context**, or when DirectDraw reports the process gone, so
  the client does not keep the module locked.
- **Write-combined memory.** Register an aperture after its page table entries select
  WC, and call `vcMemoryTypesChanged` after every change to the PAT or the MTRRs, for
  example at start and after a mode change that sets them again. Registration copies
  the page table bits, so a mapping that is replaced must be unregistered and
  registered again. Without the call a worker sees the memory as uncached: no fault,
  only slow. On the Atom N280 a 64 KB write took 1,022,000 cycles that way and 51,000
  after the call ([record](docs/decisions/2026-12-18-velocity9x-trial-findings.md)).
- **A large DLL.** `vcOpen` registers, and locks, the whole module. `vcOpenEx` with
  `VC_OPEN_NO_MODULE` leaves it out; then register the code sections and data the workers
  use. Whole sections, because a compiler may end one function in another's code.
- **Feeding a core thread often.** `vcThreadSpin` sets how long it stays awake after its
  work. Longer than the gap between pieces avoids a wake each time on a real core; on a
  hyperthread keep it short, because looking slows the normal processor.
- **Waiting for a hyperthread.** Where the worker is the other hyperthread of the
  normal processor, wait with `vcWaitFor`, not a loop of `vcRelax`.

## Target systems

Windows 98 SE first, then 98, Me and 95. On a machine with one core it should
install normally and report that no extra cores are available.

## Documentation

| Document | Contents |
|---|---|
| [docs/integration.md](docs/integration.md) | **Using VelocityCore in your program or driver** |
| [PLAN.md](PLAN.md) | The phases and where the project is |
| [docs/STATUS.md](docs/STATUS.md) | What is verified and what is open |
| [docs/plans/](docs/plans/README.md) | Plans, with the full design |
| [docs/decisions/](docs/decisions/README.md) | Decisions and measurements, with evidence |
| [docs/issues/](docs/issues/README.md) | Faults and investigations |
| [docs/handoffs/](docs/handoffs/README.md) | Notes for picking up unfinished work |
| [CHANGELOG.md](CHANGELOG.md) | Changes by version |
| [CLAUDE.md](CLAUDE.md) | Working rules for this repository |

## Related projects

- [Velocity9x](https://github.com/michaeldale/velocity9x), a Windows 9x display
  driver. Its software Direct3D is planned as the first user of VelocityCore.
- [smp.vxd](https://github.com/JHRobotics/smp.vxd) by Jaroslav Hensl, which moves
  Windows threads to other cores.
- [Glidulator](https://github.com/ElTentakel/Glidulator) by ElTentakel, whose
  `GLSMP.VXD` draws on other cores under Windows 9x.
- [w9xSMP](https://github.com/VasilijP/w9xSMP) by Peter Truchly, which starts the
  cores from DOS and draws three Need for Speed games on them.

VelocityCore is new code. smp.vxd and Glidulator showed that the idea works, and
Glidulator's documentation of the problems it met shaped the design.

## Licence

MIT, see [LICENSE](LICENSE). Programs and drivers under any licence may link the library and ship the driver, if
the notice goes with them. [Record](docs/decisions/2026-12-18-mit-licence.md)
