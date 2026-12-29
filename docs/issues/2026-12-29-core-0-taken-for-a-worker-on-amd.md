# On some computers the driver would have reset the core Windows runs on

Status: done, fixed 2026-12-29
Filed: 2026-12-29. Found in: 0.1.2 4c92f339, before the first start on an HP t630 (AMD GX-420GI). 0.1.0 and 0.1.1 have it.

## What happened

Nothing: the fault was found in the survey and the source, before any core was started on that machine. `VCSURVEY`
changes nothing, and it showed two different numbers for the same processor:

| Source | APIC ID of core 0 |
|---|---|
| CPUID leaf 1, EBX bits 31 to 24 | 0 |
| The local APIC's ID register (20h) | 16 |
| ACPI table and MP table | 16, with 17, 18 and 19 for the others |

## Cause

The driver took core 0's ID from CPUID (`discover`, `src/vxd/cores.c`). CPUID gives the ID a processor had at reset, and
this computer's BIOS has changed it since. No processor in the tables is 0, so none was left out as core 0, and the
first worker would have been 16. The first program to use VelocityCore would have sent INIT to the core Windows was
running on. That was not tried. It should restart or lock up the computer.

A host test with this machine's values shows the choice: with CPUID's ID the first worker is 16.

It never showed before because CPUID and the APIC agree on the i5-4570, on the Atom N280, in QEMU and in VMware.

## Fix

- `vc_own_apic_id` (`src/common/select.c`): the ID in the local APIC counts, because interrupts are sent by that one.
  CPUID's is used only if the tables have it and not the APIC's.
- The driver reads it before it starts any core. If the tables do not have core 0's ID, it starts none and gives
  `VELCORE_NO_APIC`: one of those listed must then be core 0, and it cannot tell which.
- A computer with one processor is left alone, as before.

## Checked

- Host: 11 new checks in `tests/host/test_select.c`.
- HP t630: core 0 is 16, the workers are 17, 18 and 19, and everything passed
  ([record](../decisions/2026-12-29-hp-t630-first-amd.md)).
- i5-4570, whose APIC Windows leaves off: start and stop, and the quick test (5,765 checks), passed.
- QEMU, seven processor layouts: `-Cores`, `-Jobs` and `-Jobs -Released`. `run-w9xsmp.ps1`.
- Not run again on the Atom netbook, which did not answer that day.

## What it means for 0.1.0 and 0.1.1

Do not use them on a computer where the two IDs differ. `VCSURVEY.TXT` shows both: "This processor: APIC ID" is
CPUID's, and the first two digits of the ID in the "APIC:" line are the APIC's, in hexadecimal.
