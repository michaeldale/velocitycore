# Interface version 1 is frozen as 0.1.0 published it

Status: accepted
Date: 2026-12-29

## Context

The plan was to freeze version 1 after the Velocity9x trial and the MinGW library
([interface record](2026-12-17-interface-version-1.md), [adoption plan](../plans/adoption.md)). Neither is done, but
0.1.0 has been public on GitHub since 27 Dec 2026, so programs can be built for it.

## Decision

**Version 1 is frozen as it is in 0.1.0, commit `dd95c85` (Michael, 29 Dec 2026).** Version 0.1.1 records it, and
nothing in 0.1.1 changes the interface. The order in the plans no longer holds.

Frozen, and what holds each part:

| Part | Where | Checked by |
|---|---|---|
| The 28 calls of `velcore.h`, `vcWaitFor`, `vcOpenEx` and `vcThreadSpin` among them | `include/velocitycore/velcore.h` | `tests/host/test_interface.c` does not compile if one differs |
| Results, flags, features, `VC_JOB`, `VC_INFO` and the numbers of `VC_INFO.reason` | the same, and `phase1.h` for the reasons | the same test, by number and offset |
| Requests, structures, the shared slots and the table for VxDs | `include/velocitycore/driver.h` | the same test |
| What the driver answers to a program built for 0.1.0 | the driver | `run-jobs.ps1 -Released` |

`-Released` runs the published `VCTEST.EXE` and `VCTESTD.VXD` of 0.1.0 with the new driver. The first has the library
of that day linked into it, the second is a VxD that uses the table. The script takes them from
`VelocityCore-0.1.0-test.zip` and checks its SHA-256. The zip is on the GitHub release page and is not in Git, which
holds no built files.

Not part of it: what `VCPANEL`, `VCCORES` and the other tools ask the driver (`panel.h`, `phase0.h` and the rest of
`phase1.h`), because they come with the driver, and the wording of the texts `vcReason` gives.

## Consequences

- Nothing in version 1 may move, change its meaning or go away. When `test_interface.c` fails, the change is wrong,
  not the test.
- It can still grow: a new field at the end of a structure that starts with its size, a new request, flag or call with
  a `VC_FEATURE_` bit. The rules are at the top of `driver.h`. `VC_JOB` has no size field, so it cannot grow.
- What the Velocity9x trial or the MinGW library still ask for has to be an addition, or wait for a version 2 beside
  version 1. The open wishes are in the [design](../plans/multi-core-driver.md), Phase 4.
- 0.1.0's own readme and `velcore.h` say that the interface may change. That is no longer so.
