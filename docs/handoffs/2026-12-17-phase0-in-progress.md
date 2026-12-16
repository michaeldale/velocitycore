# Phase 0 started, stopped part way

Status: done. Picked up the same day; Phase 0 passed. See the [cores](../decisions/2026-12-17-phase0-cores-in-vms.md)
and [install](../decisions/2026-12-17-phase0-install.md) records, which replace the results here.
Date: 2026-12-17. Stopped at Michael's request; he had not meant this session to start Phase 0.

Logs are in `build/results/` (ignored by git).

## Done

Glidulator's GLSMP.VXD (`53210fd`), built with `scripts/build-glsmp-reference.py`, on Windows 98 SE.
"Jobs" means the memory, x87 and deliberate-fault test passed.

| Guest | Extra cores started | Jobs | Paging test |
|---|---|---|---|
| QEMU 11.1, pentium2, 2 CPUs | 1 | passed | passed |
| QEMU, pentium2, 4 CPUs | 3 | passed on all 3 | passed |
| QEMU, core2duo, 2 cores | 1 | passed | passed |
| QEMU, n270 (Atom), 1 core, 2 threads | 1 | passed only with hyperthreads asked for | not run |
| QEMU, Nehalem, 2 cores, 4 threads | 3 | passed on 1; on all 3 with hyperthreads | not run |
| QEMU, phenom, 4 cores | 3 | passed only with hyperthreads asked for | not valid |
| VMware 26 on a Ryzen 7 7700, 2 CPUs | 1 | passed | not valid: the child that fills RAM exited at once |

One CPU: refused cleanly (status 9). The x2APIC and not-boot-processor refusals, the stop-by-free test
and the second-thread test passed on QEMU with 2 CPUs.

## Found

- **GLSMP uses no extra cores on the AMD phenom model.** It reads CPUID leaf 4, which AMD leaves
  empty, and takes the cores for hyperthreads. Real AMD chips are not tested.
- **The MP table can leave cores out.** QEMU lists one entry per package, so 4 cores in one package
  show as 1. Its ACPI table lists all four. The driver needs a way to find cores no table lists.
- Windows 98 left the local APIC on with both AMD CPUs (phenom model, Ryzen) and off with the Intel models.
- The QEMU guest did not reach the desktop with ACPI on (240 seconds).
- VELCORE.VXD, which starts no cores, loads and answers when a program opens it (VMware).
- Windows 98 SE fails `SetupDiCreateDeviceInfo` with `DICD_GENERATE_ID` (error 13). The full name
  `ROOT\VELCORE\0000` works. `newdev.dll` does not have `UpdateDriverForPlugAndPlayDevices` there.

## Not done

- Silent install: `VCSETUP.EXE` has the fix above, but has not completed a run. The last try was cut
  off by a guest restart.
- Update, disable, remove, Safe Mode, and the Have Disk route.
- The survey tool does not report AVX or AVX2.
- Results are not in `docs/STATUS.md`, the plan or the changelog.

## State of the machines

- QEMU guest: stopped. `scripts/qemu-guest.ps1 start` runs it; its disk is a separate copy.
- VMware copy, `build/vmware/velcore.vmx`: still running, on NAT. It may have been interrupted during
  the install, so check it first. An "Unknown Device" wizard appears at start-up; not identified.
- `scripts/vmware-guest.ps1` is untested. It expects `ethernet0.connectionType = "hostonly"`, which
  is not set yet, to avoid the duplicate computer name.
- Velocity9x's VMware guest was shut down once for a disk copy and started again. It answered
  afterwards.

## Next step

Set the VMware copy to host-only, start it, and run `VCSETUP /install`, then `VCSTAT`.
