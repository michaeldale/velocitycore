# The tester package is ready, and a second code review found 13 more faults

Status: accepted
Date: 2026-12-17

## Context

Before the first real machine: a second review of the code written since the first, the settings nobody had
tried, a sample that uses the interface as a client would, and one zip to hand out.

## What the review found

All fixed. The tests had passed with every one of them.

| Where | Fault | Now |
|---|---|---|
| Setup | Overwrote another program's order in `WININIT.INI` to delete a file at the next start | Works on the text, and touches only its own line |
| Setup | A copy that failed during an update left the driver stopped, perhaps without a file. Files from a CD are read-only, and the next update then failed | The copy is complete before anything stops. The old driver is started again on failure. |
| Setup | Did nothing, without a word, from a read-only folder | The log goes to the temporary folder |
| Setup | Said "done" before Windows had started the driver (found by the sample) | Waits up to 5 seconds |
| Setup | A second run hid that a restart was still needed; no way to add the panel to a driver another product had installed; removal took its own retry away first | Corrected |
| Driver | If a program died while passing on memory types, the core threads of every other program stayed asleep | Let go when it closes, or after 6 seconds |
| Driver | If another multi-core driver was loaded after ours had started, ours still sent interrupts to the cores, and waiting jobs never ended | All work ends as lost, no interrupt is sent, and what the cores used is kept |
| Driver | An emergency sleep that is not announced would leave dead cores marked as running | Started again on waking |
| Driver | Large structures on the ring 0 stack | Static |
| Library | `vcThreadStart` failed for good once the cores had gone; `vcGetInfo` would have failed on the second call with an older driver | Uses a Windows thread; corrected before the freeze |
| Panel | Said the cores were unused while a program still used them | Corrected |

## The sample

`samples/vcdemo.c` draws pictures in three ways: one core, jobs and core threads. It shares rows between cores,
draws into memory of Windows (a DIB section), and does lost work again. `VCDEMO /check` compares every picture
byte for byte. All were equal, with the driver and without.

In QEMU with three extra cores one picture took 68 ms on one core, 23 ms with jobs and 19 ms with core
threads. VM times show that the work is shared, not how fast a real machine will be.

The interface did what it needed. One thing was missing, and was added: `vcRelax`, for loops that wait for
another core.

## The package

`scripts/package.ps1` makes `VelocityCore-<version>-test.zip`, from a committed tree only. `README.TXT` says that
it has run in virtual machines only, how to test and report, and how to get rid of it if Windows does not
start. The logo is in the programs, the panel and, while the cores sleep, the taskbar.

## Tested

Windows 98 SE, on the final driver. Full test in VMware (4,326 checks) and QEMU. Settings in QEMU with 2 cores and
4 threads: all threads 3 workers, at most two 2 workers, no hyperthreads 1 worker. Setup's questions, removal
from the Control Panel command, updating from read-only files, and another program's `WININIT.INI` lines.
`GLSMP.VXD` loaded while every core worked, in both. The package installed and used as `README.TXT` says.

## Not tested

- A real machine, and a tester.
- The way out through Safe mode in `README.TXT` with this version. Safe mode skipping the driver was seen in
  Phase 0.
- An update that fails half way, a full disk, and a real CD.
- A program dying while it passes on memory types, and an emergency sleep.
- GLSMP actually starting its cores after taking over. It was only loaded.
