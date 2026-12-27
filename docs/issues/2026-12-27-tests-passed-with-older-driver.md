# The guest tests passed while an older driver was loaded

Status: done, 2026-12-27
Filed: 2026-12-27. Found in: 0.1.0 dd95c85d, QEMU.

## What happened

`run-qemu-matrix.ps1 -Jobs` and `-Cores` passed for the 0.1.0 release, and the release notes and
`docs/STATUS.md` said so. The QEMU guest had an older VelocityCore installed, so the released
driver had not been tested. Both records were corrected the same day, and the tests were repeated
with dd95c85d confirmed as the loaded driver.

## Cause

`VCTEST /load` and `VCCORES /load` use a driver that is loaded already before the one beside them.
They print a line about it, but the run scripts did not look at it.

## Fix

`scripts/check-driver.ps1` runs before the first test in `run-jobs.ps1`, `run-cores.ps1` and
`run-soak.ps1`. It asks `VCSETUP /list` in the guest which build is loaded and compares that with the
build text in the package's `VELCORE.VXD`. Another build stops the run, and the matrix stops at the
first layout. With no driver loaded, it compares the SHA-256 of the copy beside the tools, which
can be old with `-NoCopy`. It prints the driver under test, so every log names it.

Two builds from changed files have different build texts, because the text has the time in it.

## Checked

In QEMU (Nehalem, 2 cores with 2 threads each), 2026-12-27:

| Loaded in the guest | Build to test | Result |
|---|---|---|
| 0.1.0 dd95c85d | the same | jobs passed (5,961 checks), cores passed |
| 0.1.0 dd95c85d | 0.1.1, uncommitted | jobs and soak refused |
| none | 0.1.1, uncommitted | jobs passed (5,961 checks) |
| none, older copy in the guest, `-NoCopy` | 0.1.1, uncommitted | jobs refused |
| 0.1.0 72c84007, which gives no build text | 0.1.1, uncommitted | jobs refused |

`run-qemu-matrix.ps1` itself: `-Cores` passed in `core2duo-2c` with the same build (50 cycles). With another
build, `-Jobs` for two layouts stopped at the first one with exit code 1 and shut the guest down.

The soak test itself was not run, only its refusal.

## Not covered

The check is for the driver only. With `-NoCopy`, the test programs in the guest can still be old.
