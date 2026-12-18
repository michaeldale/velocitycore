# What Glidulator does for speed that VelocityCore does not

Status: in progress. Finding 1 done; 2 to 4 open; 5 and 6 are for programs.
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

**Not measured: real cores.** The 200 us default and the 50 us idle look are for them, and are untested on the
i5-4570. A core that looks stays awake, which may take turbo headroom from core 0 even though it shares nothing else.
`VCBENCH /gap 150000 /spin 200` against `/spin 0` there shows it in the caller's steps.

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

### 4. Core threads' records share cache lines

`struct VC_THREAD` is 40 bytes and lies in an array in the shared page. A worker writes its `seen` field at every
wake, so two core threads on two cores write the same line. Glidulator pads each worker's counter to 64 bytes
(`g_busy`, `render_mt.c`).

**Proposal:** pad `VC_THREAD` to 64 bytes. It is private to the library and the page has room (16 threads, 1 KB of
the 2 KB scratch area). No interface change. The gain is probably small; not measured.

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
