# 3DMark03 stops at "Timer hardware not found" when Windows has no 1 ms timer periods left

Status: open. The message is reproduced with and without VelocityCore; what used up the periods on the
i5-4570 is not known.
Filed: 2026-12-19. Found in: 0.1.0, i5-4570 (W9QI5A83), by the Velocity9x trial. Reported against
`VELCORE.VXD`.

## What happened

From the Velocity9x trial's report (Windows 98 SE, i5-4570, HD 4600, Velocity9x driver):

- 3DMark03 3.6.2 Free stopped at its own "Timer hardware not found" before its menu on boots 527, 530,
  531 and 532. On 532 `HKLM\Software\VelocityCore` `Off=1` was set. On 528 it never reached its menu and
  the 4570 dropped off the network until it was power-cycled.
- After `VCSETUP /remove` and a reset it ran (774). After installing b8c79c3's package and a reset it ran
  (777), and again on the next boot straight after 3DMark 2000 (774).
- The trial concluded that the failures follow the installed driver, in particular the one this
  project's session left on the 4570, updated in place.

The 4570 had shown the same message on boot 425 (8 Dec 2026, a Radeon, Velocity9x 1.4.0 release checks),
nine days before VelocityCore existed. A reset cleared it then too. Velocity9x records both:
`docs/decisions/2026-12-08-1.4.0-release-checks.md` and `docs/decisions/2026-12-18-ps9-gather-cache.md`
in that repository.

## What was installed on the 4570 that evening

The 4570's `C:\V9XREMOTE\EVENTS.LOG`, read on boot 535, dates every agent start. Its clock was 55
minutes behind this PC's: the session's note "new VELCORE build and benchmarks from C:\VCTEST2" was sent
at 21:13:46 (AEDT) and logged at 20:18:48. Counting back from boot 535, in the 4570's time:

| Boot | Agent started | What came before it |
|---|---|---|
| 527 | 19:00:22 | hard reset by the trial |
| 528 | 19:31:55 | hard reset by the trial |
| 529 | 19:39:27 | no reset asked for: the power cycle after 528 |
| 530 | 20:47:58 | hard reset by the trial |
| 531 | 20:57:46 | hard reset by the trial |
| 532 | 21:00:56 | `Off` set to 1 at 21:00:06, then a hard reset |
| 533 | 21:04:32 | hard reset by the trial |
| 534 | 21:17:28 | `Off` set to 1 again at 21:16:36 (the key had gone), then a hard reset |
| 535 | 21:30:16 | hard reset by the trial |

- **Boots 527 and 528 came before this project touched the 4570 that day.** The session's first
  command there was at 20:18 on the 4570's clock, on boot 529, 39 minutes after that boot began. The
  `VELCORE.VXD` in `C:\WINDOWS\SYSTEM` then was 31,499 bytes: the size of the driver in the tester zip of
  17 Dec (`VelocityCore-0.1.0-test.zip`, dafadac). Who installed it was not traced.
- **What this session installed, on boot 529 only:** `build\package` from the working tree at 21:13 AEDT,
  pushed to `C:\VCTEST2`, then `VCSETUP /install`. That tree was 88683b2 with the files later committed as
  b8c79c3 not yet committed. b8c79c3 changed no driver source (`src\vxd`, `src\worker`, `src\common`,
  `build.h` or `build.ps1`), so the driver's code was the same as in b8c79c3's package, the one that ran
  at 777. Its build text read "VelocityCore 0.1.0 88683b2?-dirty"; the eighth character of the ID was not
  recorded. VCSETUP logged "Installed 0.1.0, this is 0.1.0", "It is another build of the same version",
  "Stop the old driver: ok (0)", "Put it in place: ok", "Start it: ok".
- **The old driver did not stay in memory that time.** Straight after, VCBENCH printed "vcWaitFor can
  give the core up", which needs `VC_FEATURE_WAIT_FOR`. The 31,499-byte driver of 17 Dec does not have
  it, so the new one was running. The session ran VCTESTW (5,976 checks passed), VCBENCH and the guide's
  examples, and asked for no reset.
- **It could have, in general.** Until this change VCSETUP stopped a loaded driver, put the new file in
  place and started it again, and checked only the version number. Two builds of 0.1.0 share it, so a
  driver that did not unload would have gone unnoticed. If a program held the driver, only the file was
  changed. Boots 530 to 532 all began with a reset, so on those boots Windows had loaded the file on disk.

## What VELCORE.VXD does to timers (every build)

Read from the source of every commit since 17 Dec:

- When Windows loads it, it registers as the devnode's driver with CONFIGMG and does nothing else.
  Cores start only when a program or VxD opens the driver as a client (or a test tool asks), never
  while Windows starts. With `Off=1` they do not start at all. The panel's status call starts none, but
  its first use reads the processors and measures the clock once (`measure_clock`, below).
- It never touches the PIT (ports 40h to 43h) or the RTC, never programs the local APIC timer (it uses
  only the interrupt command register, 300h and 310h, to send INIT, STARTUP and NMI, and reads the
  version register), never writes the TSC (it reads it with RDTSC), and calls no VTD or VTDAPI service.
  No VelocityCore code calls `timeBeginPeriod`, `timeSetEvent` or any WINMM function.
- `Set_Global_Time_Out` runs only while jobs are waiting on workers. The longest hold of core 0 is
  `measure_clock`, about 20 ms with interrupts on, once, when the cores are first started. Spins with
  interrupts off last microseconds (sending one IPI, the job locks).

So a loaded VELCORE.VXD with no client, or with `Off=1`, runs none of its own code after it registers.

## What 3DMark03 checks

From a disassembly of `3DMark03.exe` 3.6.x (2,286,928 bytes, the netbook's copy, the same installer as the
4570's):

- The message comes from `MO::Exception_NoTimerHardware` (text at 005C7884, made at 004C5DB0).
- `MO::Timer`'s constructor (004C6310) raises it in two places: in mode 2 when `QueryPerformanceFrequency`
  returns FALSE, and in mode 1 when the first mode-1 timer's `timeBeginPeriod(1)` does not return 0.
  17 of the 18 places that make a `Timer` ask for mode 1. The destructor calls `timeEndPeriod(1)` when the
  last mode-1 timer goes, so a clean exit gives the period back and a killed 3DMark03 may not.
- Velocity9x read `QueryPerformanceFrequency` as 1,193,180 Hz on failing boot 425. That leaves
  `timeBeginPeriod(1)`.

## Windows 98 SE grants 255 periods and does not take back a program's

Measured with `VCPERIOD.EXE` (`tools/diag/vcperiod.c`; its first form was a scratch program), which
begins 1 ms periods until one is refused:

| Machine | Done before | Granted |
|---|---|---|
| QEMU guest, no VelocityCore | fresh boot | 255, then 97 (`TIMERR_NOCANDO`) |
| QEMU guest | a program left 255 open and exited | 0 |
| QEMU guest | 300 programs each left 1 open and exited | 0 |
| Atom netbook, boot 477 | fresh boot | 255 |
| Atom netbook, boot 477 | a program holding 10 was killed (agent `kill`) | 245 |
| Atom netbook, boot 477 | another holding 10 was killed by the agent's `exec` timeout | 235 |
| Atom netbook, boot 479 | ten agent screenshots and window lists | 255 |
| Atom netbook, boot 479 | 3DMark 2000 open at its menu, then killed | 255, 255 |
| Atom netbook, boot 477 | 3DMark03 at its menu, then killed | 255 |

A period that is not ended, because the program forgot or was killed, stays taken until Windows restarts.
3DMark03 and 3DMark 2000 hold none at their menus.

## Reproduced on the netbook, with and without VelocityCore

Atom N280 netbook (W9QI2BE2), 3DMark03 3.6.2, started by the agent with `exec -Detach`:

| Boot | VelocityCore | Periods left | 3DMark03 |
|---|---|---|---|
| 476 | installed (the 18 Dec in-place build) | 255 | reached its menu |
| 476 | installed (the 18 Dec in-place build) | 0 (`VCPERIOD /leak`) | "Timer hardware not found." 2 s after start ([screen](2026-12-19-3dmark03-timer/netbook-boot476-with-velocitycore.png)) |
| 477 | installed, after a reset | 255 | reached its menu in 7 s |
| 478 | removed (`VCSETUP /remove`, file gone), after a reset | 0 (`VCPERIOD /leak`) | "Timer hardware not found." 2 s after start ([screen](2026-12-19-3dmark03-timer/netbook-boot478-without-velocitycore.png)) |

The agent's `exec` without `-Detach` waits 60 s and then kills the program. Two 3DMark03 starts this
morning were killed that way before their windows were read.

## What is not known

- **What used up the periods on the 4570.** Boot 531's failure was the first program after a reset and
  532's came within four minutes of one, so something on those boots began about 255 periods quickly, or
  `timeBeginPeriod(1)` fails there for another reason not found here. Not measured on the 4570: this
  project did not run anything there for this record. The trial's programs (V9XD9, the 3DMark 2000
  benchmark runs, its display driver and HAL builds) were not tried here.
- Boot 528's loss of the network was not reproduced, and nothing here explains it.
- Whether the in-place update of boot 529 left anything behind that a reset did not clear. Nothing found
  in the driver could: it keeps no state across a restart, and its registry entries are the devnode's.

## What changed in VelocityCore

The installed state can now be checked, and setup no longer swaps a loaded driver:

- Every build's driver carries a build text in its state block: "VelocityCore 0.1.0 <commit>", and for a
  build from changed files "-dirty-<UTC date and time>", so no two builds share one.
- `VCSETUP /list` (and the end of `/install` and `/driver`) says which build Windows has loaded, and the
  size, CRC32, SHA-256 and build text of `VELCORE.VXD` on disk, the same CRC32 and SHA-256 as the agent's
  `hash` and `Get-FileHash`. It also says what VCSETUP last put there, and whether the file has changed
  since. If the loaded build is not the one on disk it says so and exits with 3.
- `VCSETUP /install` over a loaded driver puts the new file in place, leaves the loaded one running,
  says "The loaded driver is not changed while Windows runs it", and exits with 3: Windows must restart.
- `VCPERIOD.EXE` is in the package.

Checked in the QEMU guest: install from nothing (loaded matches disk; hashes equal the host's), a second
build over it (exit 3, loaded and disk named apart), and after a clean shutdown and start the second build
loaded. A program built with the old 48-byte state reads the new driver. On the netbook (boot 480) the new
build installed from nothing and passed VCTEST, 5,963 checks with one worker.

## Next step

On the 4570, when 3DMark03 shows the message, run `VCPERIOD.EXE` from the package before restarting:
"0 of 1000 granted" confirms this cause. Then run it between the steps of a session to find what takes the
periods. Run `VCSETUP /list` to name the driver loaded and on disk.
