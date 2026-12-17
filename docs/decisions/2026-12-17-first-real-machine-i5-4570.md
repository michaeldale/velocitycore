# It works on the first real machine, an i5-4570: four cores draw 3.7 times as fast

Status: accepted
Date: 2026-12-17

## Context

Everything so far had passed in VMs only, which hide timing, APIC and cache faults. Michael allowed the
i5-4570 on 17 December 2026, and no other real machine yet.

The machine: Dell desktop, i5-4570 (4 cores, no hyperthreading), 2 GB visible to Windows 98 SE, Intel HD
Graphics 4600 with Velocity9x, a USB network adapter. It was driven over the network. Its registry and INI
files were copied first.

## Result

The driver of the tester package (build ee0dbf39) passed everything it was asked at the first try. Nothing
locked up, and no power cycle was needed. The fixes below were then tested there as well.

| Test | Result |
|---|---|
| Survey | 4 processors in both tables, APIC IDs 0, 2, 4, 6. Core 0's local APIC is off, as in the VMs. MWAIT can sleep. |
| Start, wake, stop | 3 workers. First start 465 us with one setting corrected on each, later starts 4 us. |
| 1,000 cycles, MWAIT and then HLT | Passed. Slowest start 61 us, slowest wake 51 us, none stopped by force. |
| A core that faults, and one that hangs | Recovered, with both ways to sleep |
| Windows' clock over 2,000 cycles | Agreed with another computer within 0.1 s in 68 s |
| `VCTEST`, all tests | 4,339 checks passed. With the fixes 4,340, three times in a row. |
| Worker drawing on the real screen | 0 bytes wrong |
| Changing the PAT while Velocity9x uses it | Passed on to the workers 40 times |
| Install, panel, its test, report, remove | As `README.TXT` says, no restart |
| Windows restart with every worker busy | Clean, about 60 s |
| Velocity9x's Direct3D test, with the workers busy and idle | Same results |
| BIOS parking loop | There, at F4296 |

## What it costs and gives

| Measured | i5-4570 |
|---|---|
| Empty job, there and back, worker awake | 7.4 us |
| The same, worker asleep | 9 us, with single readings of 16 and 203 |
| Work through a core thread, awake or asleep | 5 us |
| Callback to a VxD after its job ended | 1.8 ms on average, at most 5.9 ms |
| `VCDEMO`, one core | 38 pictures a second |
| `VCDEMO`, jobs on 3 workers and core 0 | 140, 3.7 times |
| `VCDEMO`, core threads on 2 workers and core 0 | 115, 3.0 times |

- A core thread is not much cheaper than a job here. Work of 100 us and more can be a job.
- Core threads used one core fewer, because one worker stays free for jobs. For that they scale as well as jobs.
- **Sleeping workers do not slow core 0.** `VCDEMO` on one core gave 37 pictures a second with no driver, with
  the cores started and asleep, and after removal. It calculates and hardly uses memory, so this says nothing
  about work that needs the shared cache or memory.

## What it found

| Where | Fault | Now |
|---|---|---|
| Driver | It took any physical address from 2 GB up for a card's. This PC gives Windows memory at D2xxxxxx. A program could then register system memory, or memory that could not be locked and might be paged out under a worker. | The MTRRs decide: memory is cached, a card's is not. A host test has this PC's values. |
| `VCDEMO` | The title counted over one second, but some pictures take far longer than others. One core showed anything from 18 to 50. | It counts whole rounds of 64 pictures |
| Setup | With the same version number, another build was "up to date" and the old driver stayed. A second test zip would have changed nothing. | It compares the files. If the old driver could not be stopped, it asks for a restart. |

The first was shown to fail on this PC with the old driver, and to pass with the new one. The new driver also
passes in QEMU (4 cores, 4,339 checks) and VMware (2 processors, 4,326), both before the last check was added.
Setup was tested in QEMU: replacing an idle driver, a driver in use, the same build again, and its question.

## Not tested

- Sleep. `/standby` really suspends the PC, and somebody has to wake it.
- AVX, SSE state on core 0 across thread switches, a full-screen DOS box, and games beside working cores.
- Hours of use. The longest run was some minutes.
- Any AMD processor, any hyperthreading, the Pentium III and every other real machine.

The machine was left as it was found, without the driver. The test files are in `C:\VCTEST`.
