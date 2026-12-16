# The driver installs as a root device on 98 SE, and can be installed silently through the registry

Status: accepted
Date: 2026-12-17

## Context

Phase 0 had to show that a driver with no hardware behind it can be installed, updated, disabled and
removed through Device Manager. `VELCORE.VXD` here starts no cores. It counts what Configuration
Manager asks of it, and `VCSTAT.EXE` reads the counts.

Guest: VMware Workstation 26, Windows 98 SE 4.10.2222, one CPU, a copy of Velocity9x's guest.
Not tested on a real machine, Windows 98, Me or 95.

## What was seen

| Action | Result | Restart needed |
|---|---|---|
| Add New Hardware, System devices, Have Disk | Installed and started | No |
| Silent install with `VCSETUP /install` | Installed and started, no window shown | No |
| Silent install when already installed | Refused | - |
| Normal restart | Loaded and started again | - |
| Update Driver from 0.1.0 to 0.1.1 | 0.1.1 running | No |
| Disable | `CONFIG_STOP` received, driver stays loaded | No |
| Restart while disabled | Not loaded, Code 22 | - |
| Enable | Loaded and started | No |
| Remove, in Device Manager and with `VCSETUP /remove` | Unloaded | No |
| Safe Mode, entered with `WIN /D:M` | Not loaded. Loaded again at the next normal start. | - |

## Why the silent install writes the registry

SetupAPI cannot install a root device silently on 98 SE:

- `SetupDiCreateDeviceInfo` with `DICD_GENERATE_ID` fails with error 13.
- With a full name, `DIF_REGISTERDEVICE` creates the device as `<name>HTREE&ROOT&0`, then fails with
  `ERROR_NO_SUCH_DEVINST` because it looks for the original name. Windows opens the New Hardware
  wizard for the device.
- Choosing the driver before registering changes nothing.
- `CM_Create_DevNode` from a program refuses `DO_NOT_INSTALL` (`CR_INVALID_FLAG`).
- `newdev.dll` has no `UpdateDriverForPlugAndPlayDevices`.

Writing the entries that the wizard writes, under `Enum\ROOT\SYSTEM\NNNN` and
`Services\Class\System\NNNN`, and then calling `CM_Reenumerate_DevNode` on the root works.

## Decision

Use the INF for the normal route and for updates, and the registry route for silent installs.

## Consequences

- The fallbacks in the plan (INT 2Fh, `StaticVxD`, a device made by the VxD) are not needed on 98 SE.
- The silent route does not read the INF, so `VCSETUP` and `VELCORE.INF` must write the same values.
  It does not yet write the driver date, the INF name or a copy of the INF.
- CONFIGMG loads the driver dynamically at start-up too, so `Sys_Dynamic_Device_Init` does not mean
  that Windows was already running. `CONFIG_BEGIN_PNP_MODE` was the last message after each start-up.
- An update can arrive while the old driver is running. Once the driver starts cores, it must stop
  them when told to stop or unload.
