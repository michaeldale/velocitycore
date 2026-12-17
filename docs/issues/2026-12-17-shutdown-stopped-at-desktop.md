# A shutdown with a core in use once stopped at the desktop

Status: unreproduced
Filed: 2026-12-17. Found in: 0.1.0, Phase 2 build, VMware guest.

## Seen

2026-12-17, Windows 98 SE in VMware with 2 CPUs, driver installed, final Phase 2 build. A program
(`VCTEST /victim`) held the worker with jobs that never end. The remote agent asked Windows to shut
down, with force. Two minutes later the desktop was still there and usable, every program including
the agent had closed, and the guest had not powered off. A second request, through VMware Tools,
powered it off.

The same boot had followed a restart with the same program running. That restart was clean.

## Tried

The same steps from a fresh boot, each once unless noted:

| Running | Powered off after |
|---|---|
| Nothing | 53 s |
| `PING.EXE` | 53 s |
| A worker, with no job | 36 s |
| `VCTEST /victim`, twice | 28 s, 18 s |

## Not known

Whether the driver had anything to do with it. Windows was working, so the cores had not upset it. If
it comes back, look at whether `System_Exit` reached the driver (`VCSTAT` counts only `CONFIG_SHUTDOWN`).
