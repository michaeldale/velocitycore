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

## Current version: 0.1.0, in development

There is no driver to download yet. It runs jobs on the other cores in virtual
machines and on two real computers, an Intel Core i5-4570 and an Atom netbook. The design is in the
[plan](docs/plans/multi-core-driver.md). See [STATUS.md](docs/STATUS.md) for what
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

## What it will not do

- Make existing games or programs faster. Software has to be written or changed
  to use it.
- Run ordinary Windows threads on other cores, or let code there call Windows.

## Target systems

Windows 98 SE first, then 98, Me and 95. On a machine with one core it should
install normally and report that no extra cores are available.

## Documentation

| Document | Contents |
|---|---|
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

VelocityCore is new code. Both projects showed that the idea works, and
Glidulator's documentation of the problems it met shaped the design.

## Licence

Not decided yet. It will be settled before the first public release.
