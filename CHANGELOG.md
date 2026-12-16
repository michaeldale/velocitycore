# Changelog

All notable VelocityCore changes are recorded here, newest first. Versions are
`major.minor.patch`. The version in `include/velocitycore/build.h` is the one
being worked on, and the top entry here must match it. Builds also carry a build
ID, so a tested file can be traced to its source.

Before 1.0.0, the programming interface may change in any minor version.

Each user-visible change says what was tested and on which machine, or says that
it was not tested.

## 0.1.0 - not yet released

- Repository set up: documentation layout, version header and
  `scripts/check-tree.ps1`.
- [Design and phases](docs/plans/multi-core-driver.md) written.
- `VELCORE.VXD` starts, sleeps, wakes and stops the other cores when the test tool
  `VCCORES.EXE` asks. It runs no jobs yet. Tested on Windows 98 SE in QEMU and
  VMware.
- `VELCORE.VXD` installs as a system device.
  `VCSETUP.EXE` installs and removes it silently. Tested on Windows 98 SE in VMware.
- `VCSURVEY.EXE` reports the processors, APIC, memory types, and SSE and AVX support
  of a machine. It changes nothing. Tested on Windows 98 SE in QEMU and VMware.
