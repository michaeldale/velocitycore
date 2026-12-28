# What Glidulator does for speed that VelocityCore does not

Status: in progress. Findings 1 and 3 done, 4 measured and not needed, all on the netbook and the i5-4570; 2 open; 5 and 6 are for programs.
Date: 2026-12-18

## Context

Michael asked for a second look at Glidulator (`C:\everything\Glidulator` at `53210fd`, GPL 2 or later) for
performance ideas VelocityCore is missing. Read, not copied: `platform/win98/vxd/glsmp.asm` (the Windows 9x
driver), `core/render_mt.c` (how its renderer hands work to the cores), `docs/technical-reference.md` section 5,
`CHANGES.md` and `docs/compatibility.md`. Its figures below are its own, from an i7-4790 and an i7-4770T; ours are
from the Atom netbook, the only real machine free today.

How GLSMP runs its workers (`glsmp.asm`, `ap_pm32` to `ap_park`): each worker takes one job that lasts the whole
game, in ring 0 and in a copy of the game's own page directory. Between jobs it polls its slot with PAUSE and never
sleeps (`AP_SPIN` only paces a heartbeat). The renderer (`render_mt.c`) feeds it triangles through a ring of 256
entries in shared memory. Every worker reads every entry and draws only its own scanlines. Nothing calls the driver
while the game runs.

## Findings, most useful first

### 1. Our spin windows count PAUSE instructions, not time, and are short

`vcThreadWait` looks 400 times (`THREAD_SPIN`, `src/lib/velcore.c`) and an idle worker 4,000 times (`FIRST_SPIN`,
`src/vxd/cores.c`, commented "about 50 us") before sleeping. A PAUSE takes very different times on different
processors, so the window does too.

Measured with `VCBENCH /gap`, the netbook. The caller does its own work for the given time between pieces:

| Caller's gap, cycles | Signal | Signal to start | Worker |
|---|---|---|---|
| 1,000 to 8,000 | 74 to 80 | 124 to 146 | still awake |
| 16,000 | 92 | 2,155 | asleep |
| 32,000 | 581 | 2,157 | asleep |

So the window is between 8,000 and 16,000 cycles on the N280, 5 to 10 us. Every piece of work that comes later pays
about 2,700 cycles of signal and wake (MWAIT; about 9,700 with HLT, see the
[trial record](2026-12-18-velocity9x-trial-findings.md)). Velocity9x's batches come 150,000 cycles apart, so all of
them pay it. GLSMP's workers never pay it.

Not measured: the i5-4570. If its PAUSE takes about 10 cycles, as usually given for that generation, its window is
about 4,000 cycles, 1.3 us. On later Intel cores a PAUSE takes over 100 cycles and the window would be ten times
longer. That is an estimate from other sources, not measured.

**Proposal:** count the windows in time from the time-stamp counter, which the driver already measures. And let a
program set a core thread's window, for example `vcThreadSpin(thread, us)`: on a real core a program like Glidulator
or Velocity9x's renderer could keep it awake for a whole frame. On core 0's hyperthread a long spin costs core 0,
so the default there stays short. It adds a call to the interface, so it needs Michael's decision. Then measure on
the i5-4570.

**Done, at Michael's request, the same day.**

- An idle worker on a real core looks for jobs for 50 us, timed with RDTSC (`FIRST_SPIN_US`, `src/vxd/cores.c`;
  `worker32.asm`). A worker on a hyperthread still sleeps at once.
- `vcThreadWait` looks for a signal for a time, not a count. New `vcThreadSpin(thread, us)` sets it for each core
  thread, at most 1 second; `VC_SPIN_DEFAULT` is 200 us, or 5 us if any of the client's workers is a hyperthread.
  The library cannot tell which worker a thread will get, so a mix of cores and hyperthreads gets the short one.
- While looking, the thread still stops when asked and goes to its safe point when the driver needs it.
  `VCTEST` checks both with a 1-second window, and 600 pieces with 1 second, 0 and the default.

`VCBENCH /spin` sets the window, and now counts the caller's own steps in each gap: fewer steps mean core 0 was
slowed. Netbook, 1,000 pieces each, two runs:

| Caller's gap, window | Signal to start | Whole trip | Caller's steps a gap |
|---|---|---|---|
| 16,000 cycles, default (5 us) | 2,138 to 2,150 | 41,574 to 46,491 | 367 to 368 |
| 16,000 cycles, 0 | 2,145 to 2,160 | 41,952 to 49,859 | 407 |
| 16,000 cycles, 200 us | 153 to 166 | 39,968 to 40,876 | 354 to 355 |
| 150,000 cycles, default | 2,159 to 2,161 | 41,723 to 41,795 | 3,952 to 3,961 |
| 150,000 cycles, 200 us | 173 to 177 | 39,610 to 39,884 | 3,302 to 3,304 |

(The `vcRelax` rows; `vcWaitFor` gives the same picture.) On the Atom's hyperthread a long window keeps the worker
awake and the trip 5% shorter, but core 0 does 17% less of its own work. Even 5 us costs core 0 about 10% against
sleeping at once when pieces come 16,000 cycles apart. So the short default stays for hyperthreads, and a program
there should leave it, or set 0 if its pieces come far apart.

Gates: the full `VCTEST` on the netbook (5,963 checks). QEMU `-Cores` and `-Jobs` passed in seven layouts (5,961 to
5,974 checks, 1,017 without workers); `4cores-acpi` did not boot, as before these changes.

**Real cores, measured the same day on the i5-4570** (three workers, 3,191 cycles a microsecond), when it was free.
`VCBENCH`, 1,000 pieces each, two runs, `vcRelax` rows (`vcWaitFor` spins on this machine and gives the same):

| Caller's gap | Window | Signal to start | Work on the worker | Whole trip | Caller's steps a gap |
|---|---|---|---|---|---|
| 16,000 cycles (5 us) | default (200 us) | 323 | 35,865 | 36,521 to 36,606 | 705 |
| 16,000 cycles | 0 | 2,309 to 2,310 | 36,045 | 38,632 to 39,517 | 704 to 705 |
| 150,000 cycles (47 us) | default | 356 to 357 | 35,868 to 35,869 | 36,729 (one run 70,326, see below) | 6,592 to 6,595 |
| 150,000 cycles | 0 | 2,269 to 2,270 | 36,046 | 38,981 to 40,017 | 6,609 to 6,619 |
| 1,000,000 cycles (313 us) | default | 2,253 to 2,256 | 35,922 to 35,924 | 39,241 to 39,277 | 43,587 to 43,725 |
| 1,000,000 cycles | 0 | 2,255 | 36,043 to 36,044 | 38,877 to 39,627 | 43,628 to 43,822 |

- Work that comes within 200 us now finds the worker awake: it starts about 2,000 cycles sooner and the trip is
  about 5% shorter. Work that comes later finds it asleep, as before.
- Core 0 did as much of its own work with the other cores looking as with them asleep, so no slowdown from
  looking was measured. Whether this machine runs with turbo under Windows 98 is not known, so that part of the
  question is not closed.
- After a wake the work takes about 180 cycles longer (36,045 against 35,865): the TLB and caches filling again,
  finding 2. Small here.
- One run of 1,000 pieces averaged 70,326 for the trip with the same start and work times as the others, so
  something on core 0 held up the caller once or a few times (an interrupt or Windows). Its `vcWaitFor` twin was
  normal.

The same build passed the full `VCTEST` there (5,976 checks, three workers), including the write-combining check:
a worker's 64 KB write took 1,864,948 cycles before `vcMemoryTypesChanged` and 10,850 after, the same as core 0's
10,850.

### 2. Two TLB flushes on each sleep and wake of a core thread

`wait_service` in `src/worker/worker32.asm` loads the base CR3 before sleeping, and the way back loads the job's
CR3 again. Global pages are off on workers, so each load empties the TLB. GLSMP reloads CR3 once per job, not per
piece.

On the netbook the work took the same time after a wake as without one (39,245 against 39,240 cycles). That work
touches a few pages, so whatever the flushes cost is inside the 2,000-cycle wake. Work that touches many pages,
such as a large vertex batch, would refill more entries. Not measured.

**Proposal, low priority:** keep the job's CR3 while sleeping, and reload it only if the client's page tables
changed meanwhile (a counter the driver raises on unmapping). Do it after finding 1, and measure both.

### 3. vcParallelFor takes one locked add for each index

`job_code` (`src/lib/velcore.c`) takes indexes one at a time with `lock xadd` on one shared counter. With many small
items on several real cores, that line moves between cores at every index. Glidulator hands out its scanlines in
bands of four, and found a 2 to 7% gain from letting workers skip triangles outside their bands (`CHANGES.md`).

**Proposal:** take indexes in runs, for example `count / (8 * drawers)`, at least one. Same calls, same result, so
no interface change. Measure on the i5-4570 with small items.

**Done 29 Dec 2026** (`plan_runs` and `take_runs`, `src/lib/velcore.c`). A run is a 64th of one core's fair share, at
least 1 and at most 16, and `next` has a cache line to itself. `VCBENCH /share` timed whole loops with each version of
the library in turn, 101 of each loop. Middle values, thousands of cycles:

| Loop | i5-4570, one core | 4 cores, before | after | Netbook, one core | with its hyperthread, before | after |
|---|---|---|---|---|---|---|
| 20,000 tiny pieces (20 cycles) | 433 | 2,119 | 227 | 1,160 | 1,146 | 1,197 |
| 10,000 small pieces (140) | 1,394 | 1,243 | 417 | 4,368 | 2,784 | 2,739 |
| The same, some of them slow | 2,511 | 1,525 | 697 | 6,744 | 4,083 | 4,091 |
| 2,000 pieces (1,800) | 3,673 | 1,045 | 952 | 8,072 | 4,661 | 4,657 |
| 240 rows (19,000) | 4,506 | 1,163 | 1,163 | 9,619 | 5,484 | 5,476 |
| 768 rows, a screen | 14,421 | 3,662 | 3,642 | 30,859 | 17,583 | 17,705 |

- On four real cores, tiny pieces were five times slower shared than on one core. Now they are twice as fast. Pieces of
  many thousand cycles gain nothing, as expected. On the netbook, whose two threads share one cache, the change is
  between 2% faster and 4% slower; the 4% is on the tiny pieces.
- Whole screens of 768 and 1,200 rows with some slow rows differ by 1% or less on both machines.
- **The cache line alone** made the small loops 5 to 7% faster on the i5-4570. With the runs it still makes tiny pieces
  13% faster (226 against 260), and changes nothing else.
- **Longer runs are harmful.** With an 8th for a share in place of a 64th, 240 uneven rows took 15.9 million cycles
  on the i5-4570, not 1.8 million: twice as long as on one core. The caller ran out of work while another core still
  had a long run, and `vcWait` looks for 2,000 PAUSEs, then gives way, then sleeps. `Sleep(1)` takes about 5 ms on
  Windows 98. So the end of a loop must stay short, more than its own length suggests. The proposal above,
  `count / (8 * drawers)`, was that version.
- Working out the run anew at each take, shorter towards the end, was tried first. The division made tiny pieces slower
  on the netbook.

### 4. Core threads' records share cache lines

`struct VC_THREAD` is 40 bytes and lies in an array in the shared page. A worker writes its `seen` field at every
wake, so two core threads on two cores write the same line. Glidulator pads each worker's counter to 64 bytes
(`g_busy`, `render_mt.c`).

**Proposal:** pad `VC_THREAD` to 64 bytes. It is private to the library and the page has room (16 threads, 1 KB of
the 2 KB scratch area). No interface change. The gain is probably small; not measured.

**Measured 29 Dec 2026, and not kept.** On the i5-4570, two core threads that answered at the same time took 621 to
1,210 cycles a round without the padding and 641 to 778 with it, with no steady difference. The netbook has one worker,
so it cannot show this.

### 5. The caller should work while it waits

Glidulator's game core draws its own share of the scanlines whenever it would otherwise wait for a worker. Its
figures: Nature 75 to 98 fps on two cores and 125 to 143 on four; GLQuake under Windows 98 56.6 to 68.9 fps
(`CHANGES.md`). `vcParallelFor` already does this. A core thread does not: the program decides.

**For Velocity9x, not VelocityCore:** its trial hands one batch to the worker and then waits for it. Splitting
the batch, or building the next one while the worker builds this one, is where Glidulator found its largest gain.
Worth saying in the README section for display drivers.

### 6. Shares by measured speed

Glidulator times each worker and moves scanlines from slow to fast ones after each frame. With workers on
hyperthreads that took Nature from 100 to 124 fps. This is for the program; VelocityCore already gives each worker's
busy time in `VC_INFO`, and `vcParallelFor` shares dynamically. Nothing to change.

## Already the same, or done

- Memory types for video memory: Glidulator's write-combining took Pył from 30 to 61 fps. The workers now get
  core 0's PAT and MTRRs, and the trial record shows it on the netbook.
- Hyperthreads: GLSMP parks them unless asked, and found no gain (4 cores + HT: slower, 114 to 88 fps, before its
  balancing). Our `Auto` uses real cores first.
- One worker held back from core threads, fresh x87 and SSE settings per job, faults recovered: as GLSMP, or more.

## Done on purpose, and kept

GLSMP runs jobs in ring 0 in the game's own page directory, so it needs no registration and no ring change. We keep
ring 3 and our own tables, so that a mistake faults and is reported instead of running Windows code on two cores.
The cost is in finding 2, and small next to finding 1.

## Also changed

`VCBENCH /gap CYCLES` sets the caller's work between pieces, for the measurement above.
