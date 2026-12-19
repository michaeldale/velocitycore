# 3DMark03 stops at "Timer hardware not found" when Windows has no 1 ms timer periods left

Status: done. Not caused by VelocityCore. The message comes when Windows' 1 ms timer periods are used
up, reproduced with and without VelocityCore; and on the i5-4570, after about one agent reset in ten,
when Windows' multimedia timer does not answer, reproduced with VELCORE.VXD not loaded (see "Third round
on the 4570"). Why the 4570 boots that way is not known and is not this project's to find.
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

(Corrected by the retest below: "0 of 1000 granted" alone does not confirm it. Used-up periods give
refusal 97 and periods 1 to 65535 ms; the 4570 gave other values. `VCPERIOD` now prints a verdict.)

## Retest on the 4570, 19 Dec 2026

By the Velocity9x trial session, from a clean package of 8e9ca8d (build text "VelocityCore 0.1.0
8e9ca8d7", `VELCORE.VXD` 31,555 bytes, SHA-256 FADC7CB8...7771; `VCSETUP /list` "The loaded driver is
the build on disk" on every boot it was installed). `VCPERIOD /log` ran after boot and between every
step; every program was started with `exec -Detach` or `-WaitForExit` and closed with WCLOSE, never
killed. Its record: Velocity9x branch `velocitycore-trial`, 48a7e18e,
`docs/decisions/2026-12-19-4570-timer-breaks-after-reset-with-velocitycore.md`, logs in
`docs/probe/velocitycore-4570-2026-12-19-timer/`.

| Boot | Came from | VelocityCore | VCPERIOD |
|---|---|---|---|
| 535 | agent reset | b8c79c3, on | 255 granted, refusal 97, periods 1 to 65535 |
| 537 | agent reset after `/install` of 8e9ca8d over the loaded b8c79c3 | on | broken from the first reading; the 4570 stopped answering when 3DMark 2000 started |
| 538 | power cycle | on | 255 at every step; 3DMark 2000 4246, 3DMark03 777 |
| 539 | agent reset after 538's session (which ran `/list` and the Velocity9x HAL with VelocityCore=1) | `Off=1` | broken from the first reading; 3DMark03 alone showed "Timer hardware not found." |
| 540 | agent reset after `VCSETUP /remove` | removed | 255 at every step; 3DMark 2000 4231, 3DMark03 778 |
| 541 | agent reset after 540's session | removed | 255 |

"Broken" was the same line every time: "0 of 1000 granted, refusal 4199896; periods 8 to 4200149 ms".
4199896 is 4015D8h and 4200149 is 4016D5h, addresses inside VCPERIOD's own image: `timeBeginPeriod`
returned what was left in EAX and `timeGetDevCaps` wrote junk into the zeroed structure. So WINMM's
timer was not answering at all. This is not the used-up state, and periods were never used up on these
boots.

With the 18 Dec boots, where only 3DMark03's result is known, the trial reads the pattern as:

- Agent reset, VelocityCore installed: 530, 531, 532, 537, 539 broken; 534, 535 good.
- Agent reset, VelocityCore removed: 533, 540, 541 good.
- Power cycle, installed: 538 good.
- `Off=1` did not prevent it (532, 539). Further resets did not clear it (530 to 532); `/remove` and a
  reset did (533), and so did a power cycle (538).

Not separated by the retest: whether a loaded driver at boot is enough, or whether something run before
the reset matters (the cores, the Velocity9x HAL as a VelocityCore client, an install over a loaded
driver).

The agent's `reset` is a CF9h full reset (`OUT CF9h, 0Ah` then `0Eh`), which the chipset treats as a
power cycle (v9x-remote-agent `docs/decisions/2026-10-12-reset-without-real-mode.md`).

### Not reproduced on the netbook

Atom netbook (W9QI2BE2), the dirty build of d7a05c8 installed on boot 480 (the same driver code as
8e9ca8d), one worker on core 0's hyperthread. The driver leaves the cores running when a program closes,
so at each reset a worker was up and idle.

| Boot | Before it | VCPERIOD after boot |
|---|---|---|
| 480 | (12 h up, VCTESTW and VCBENCH earlier) | 255, refusal 97 |
| 480 | VCBENCH `/fresh`: cores stopped, started, left running | |
| 481 | agent reset | 255, refusal 97 |
| 481 | VCBENCH: cores started and left running; `VCPERIOD /count 300 /leak` | 0, refusal 97: "used up: none left" |
| 482 | agent reset | 255, refusal 97, multimedia clock moving: "timer works" |

The Velocity9x HAL, its display driver and the 4570's other programs were not run on the netbook.

### What VELCORE.VXD does at load, again

`VELCORE_Dynamic_Init` creates a mutex. `VELCORE_New_Devnode` registers with CONFIGMG. `CONFIG_START`
sets two flags. Nothing at load reads a setting, touches a port or MSR, or calls another VxD. `Off` is
read only when a client or the panel's status call first uses the driver (`velcore_cores_read_settings`).
No way was found for the driver alone to stop WINMM's timer from answering on the next boot. Not ruled
out: another component that behaves differently when VELCORE.VXD is present, such as the Velocity9x HAL
(whether it opens VELCORE at boot was not checked here).

The trial session then checked its branch: on the 4570 the Velocity9x HAL never opens VELCORE. Its
`vcOpen` calls are in the Intel Gen3 build worker, the soft engine and an export only `V9XVCP.EXE` uses,
none of which ran there; the HAL loads only when a DirectDraw or Direct3D program starts. SYSTEM.INI had
VelocityCore=1 on good and broken boots alike. So the 4570's only VELCORE clients were this project's
tools. Before broken boot 539, boot 538 ran only `VCSETUP /list`, whose one call (`VELCORE_DIOC_STATE`)
copies a fixed block and runs no core code, no `discover` and no `measure_clock`. 538 (power cycle) and
539 (agent reset) both loaded the same driver at boot and ran none of its code, yet only 539 broke.

### Exit codes

The retest read exit code 0 for `VCSETUP /install` over a loaded driver (its log said the loaded driver
was not the build on disk, which returns 3) and for every `VCPERIOD` run (which returns 1 when refused).
Through the agent's plain `exec` on the netbook `VCPERIOD` returned 1. So the code is lost on the way
through `-WaitForExit`, not in the programs; not checked further. `VCPERIOD`'s header now says to read the
line.

### Next step

On the 4570 (needs Michael's go-ahead):

1. VelocityCore installed, no VelocityCore program run: agent reset several times, and a power cycle
   between, `VCPERIOD` after each boot. Does the reset kind alone decide it?
2. On a broken boot, before anything else: Device Manager's state of "System timer" and the other
   System devices, the SYSTEM.INI `[drivers]` and `[mci]` lines, and whether `MMSYSTEM.DLL` and
   `TIMER.DRV` are loaded. These say where WINMM's timer stops.
3. The same resets with `VELCORE.VXD` installed but its devnode disabled in Device Manager, to tell the
   loaded driver from the devnode.

The HAL test proposed before is not needed: the HAL never opens VELCORE on the 4570.

## Third round on the 4570

By the trial session, with Michael's go-ahead: agent resets (CF9h), the new `VCPERIOD` (444aded) the
only program run first on each boot. Driver 8e9ca8d7 (SHA-256 FADC7CB8...7771), installed from the removed
state, loaded and on disk the same. Its record: Velocity9x branch `velocitycore-trial`, 0b0380f1,
`docs/decisions/2026-12-19-4570-timer-breaks-after-reset-with-velocitycore.md`, logs and devnode dumps in
`docs/probe/velocitycore-4570-2026-12-19-timer/`.

| VelocityCore | Boots | VCPERIOD verdict |
|---|---|---|
| loaded, nothing of ours run | 542 to 546 | timer works |
| loaded, after boot 538's whole session repeated on 546 | 547 | timer works |
| loaded, Michael's power cycle | 547b | timer works |
| loaded, first reset after it | 548 | timer works |
| loaded | 549 to 551 | timer works |
| loaded | 552 | timer not answering |
| devnode disabled (`HKLM\Config\0001\Enum\ROOT\SYSTEM\0000` `CSConfigFlags` 1) | 553 to 559 | timer works |
| devnode disabled, driver not loaded (problem 22, no `DN_STARTED`; `/list`: "Windows has not loaded the driver") | 560 | timer not answering |
| enabled and loaded, reset from 560 | 561 | timer works |

Broken line on 552 and 560: "0 of 1000 granted, refusal 4199992; timeGetDevCaps 0, periods 8 to 4200245
ms; timeGetTime moved 200 ms in 200 (214 on 560)". The multimedia clock moves; `timeBeginPeriod` and the
period range do not answer.

Every devnode under `HKEY_DYN_DATA\Config Manager\Enum` (hardware key, status, problem) was the same on
good boot 541 and broken boots 552 and 560, apart from VELCORE's own; the system timer `*PNP0100` was
started with no problem on all three. SYSTEM.INI was the same byte for byte; `[drivers]` has no `timer=`
line on any boot. Whether `MMSYSTEM.DLL` and `TIMER.DRV` were loaded was not checked: the agent cannot
list 16-bit modules.

So about one agent reset in ten on the 4570 brings up a boot whose multimedia timer does not answer,
with VELCORE.VXD loaded or not. Another reset or a power cycle clears it. That fits boot 425 on 8 Dec,
before VelocityCore existed. Every broken boot followed an agent reset, so the reset is the likely
trigger; not proven. The earlier pattern (530 to 532 broken while installed) was a run of bad boots.
The trial withdrew its first-round claim that the failures follow VelocityCore.

What stays from this record: `VCSETUP /list` and no live swap, the build text in every driver, and
`VCPERIOD` with its verdict.
