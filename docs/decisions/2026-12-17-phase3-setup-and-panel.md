# Setup updates the driver without a restart, and a panel shows and controls the cores

Status: accepted
Date: 2026-12-17

## Context

Phase 3 makes VelocityCore something a tester can install, check, report on and remove. Everything here
ran on Windows 98 SE in VMware (2 CPUs) and QEMU (4 cores). No real machine, and no tester yet.

## Setup

`VCSETUP.EXE` with no option asks the user. With `/install`, `/driver` or `/remove` it shows nothing, so
other products can carry it. `/driver` leaves out the panel and tools.

| Action | Result |
|---|---|
| Install 0.1.0 | Driver started, panel in the Start menu, entry in Add/Remove Programs |
| The same version again | Driver left alone, tools copied again |
| 0.1.1 over 0.1.0 | New driver running, no restart |
| 0.1.1 over 0.1.0 while a program's endless jobs held the core | The same. Later changed on purpose: the driver stays until a restart ([record](2026-12-17-interface-version-1.md)). |
| 0.1.0 over 0.1.1 | Refused for the driver and the panel, exit code 0 |
| Update with the panel open | Panel closed, replaced and opened again in the taskbar |
| Remove | Driver, files, settings and entries gone |
| Remove, started from the installed copy | The same, but `VCSETUP.EXE` and its log stay until the next start deletes the program. The folder stays. |

How an update works: `CM_Query_Remove_SubTree` and `CM_Remove_SubTree` unload the driver, the file is
replaced, and `CM_Reenumerate_DevNode` starts the new one. `CM_Query_And_Remove_SubTree` does not exist
in 98 SE. If a program uses the driver, or Windows keeps it, setup says so
and asks for a restart (exit code 3).

Versions are read from the files themselves, so this works with the driver stopped.

## Panel

`VCPANEL.EXE` shows each core with its load, what the driver found, why nothing runs, and the settings:
use of the extra cores, the most workers, and hyperthreads. It runs the test and saves `VCREPORT.TXT`
with the last test and the processor survey. The report has no names or addresses.

- **The taskbar icon** has a bar for each core, up to eight. It is off until chosen.
- **Cost:** it looks once a second and redraws only what changed. Windows showed 0 to 1% on core 0 with
  the window open in QEMU. The plan had the load in shared memory, to save a driver call. One small call a
  second costs nothing that can be seen, so it asks the driver.
- **It starts no cores by looking.** It also holds the driver open only while it asks, so it does not stop
  an update or a removal.
- Core 0's load comes from Windows' own counter.
- New settings count at once if no program uses the driver, otherwise when the cores next start.

## Not done or not tested

- The limit on workers and the hyperthread setting were saved and shown, but a run with other values than
  the defaults was not made. Switching off and on was.
- The questions setup asks a person, and Add/Remove Programs, were not clicked through.
- Device Manager does not show a driver version. The file has no version resource.
- Detection of GLSMP.VXD, smp.vxd and APEMU, and suspend, from the plan's risk list. Done since.
- Windows 98, Me and 95.
- VMware's guest clock still stalls while its second CPU is stopped, so the panel reacts slowly there.
  QEMU does not do this.
