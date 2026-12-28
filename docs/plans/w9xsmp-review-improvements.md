# Improvements from the w9xSMP review

Status: in progress. Written 28 Dec 2026 at Michael's request. Item 1 is built and passed in QEMU, item 2 is done but for its last part, and the rest is not started.

w9xSMP (Peter Truchly, https://github.com/VasilijP/w9xSMP, read at `b697804`, 24 Dec 2026) starts the spare cores
from DOS, before Windows, and draws three Need for Speed games on them through its own `GLIDE2X.DLL`. This plan
lists what VelocityCore should change after reading it, in the order to do it. The review was by reading only: w9xSMP
was not built or run.

Its licence is GPL 3 or later. **No code from it may come into this project.** Numbers and layouts below are facts
cited by file. The Velocity9x side is that repository's `docs/plans/w9xsmp-review-improvements.md`.

## What does not need changing

Faults found in w9xSMP, checked against our source by reading:

| Fault in w9xSMP | Here |
|---|---|
| A second program stops the first one's cores (`glide/w9x_ap.c`) | Several clients share the workers |
| MSR 1A0h is read without checking the vendor (`worker/worker.c`) | Vendor is read in `src/common/topology.c`; PAT and MTRR access is behind CPUID bits (`note_settings`, `src/vxd/cores.c`) |
| A stuck core's memory is reused after 2 s | A hung or faulted worker is stopped and started again |
| Hyperthreads are not told from cores | `src/common/select.c` takes real cores first |
| Idle cores never sleep | MWAIT or HLT |

## 1. Notice that w9xSMP has the cores

**Built 29 Dec 2026, passed in QEMU.** `src/common/w9xsmp.c` finds the block, and `start_cores` asks for it
(`src/vxd/cores.c`). `scripts/run-w9xsmp.ps1` boots Windows 98 SE with four processors and a made-up block from
`tools/diag/vcblock.asm`:

- With the block in use the start is refused, `VCTEST` passes without workers (1,017 checks), and the panel's report
  names w9xSMP. The registers of the three other processors, read from QEMU, were the same before and after, so no
  INIT reached them.
- With a block whose cores have all stopped, the cores start, and QEMU shows other registers.

What differs from the plan below:

- The VxD `W9XSMP` counts only when cores are about to start, not while ours run. It sends no interrupts
  (`source/src/vxd/w9xsmp.asm`), so one that a game loads later has taken nothing, and giving up running cores for it
  would lose work for no reason.
- A block that was found is read again at each start, because w9xSMP can stop its cores while Windows runs.

Open:

- **w9xSMP itself has not been run beside it.** The layout is from its source at `b697804`; a later version may move it.
- **A block can outlive a warm restart** if nothing overwrote it, and it would still have its own right address. Then
  cores that are free are refused until the computer is switched off and on. Not seen, and w9xSMP's own check for it,
  a run number in a file, is not something this driver can use. It errs on the side that harms nobody.

The plan as it was:

**Fault, by reading.** `velcore_cores_other_driver` (`src/vxd/cores.c`) knows GLSMP, SMP and APBRIDGE. With w9xSMP
in use it finds none of them, so the first client would send INIT to cores that are drawing a game.

Asking for the VxD `W9XSMP` is not enough. The game's DLL loads it on demand, and the cores are taken before Windows
starts, by `HOST.COM`.

- Look for both the VxD and the block that `HOST.COM` leaves in DOS memory. From `common/mailbox.inc`: a region of
  7000h bytes on a page boundary below A0000h. At region + 4000h:

  | Offset | Holds |
  |---|---|
  | 00h | 50430098h |
  | 04h | the command; 3 is stop |
  | 10h | the number of cores it took, 1 to 4 |
  | 18h | the region's own physical address |
  | 200h x (n + 1) | the record of core n: heartbeat at +08h, status at +10h |

- Accept a block only if the magic, the region's own address and the core count all agree. A magic alone may be left
  over from before a warm restart.
- A valid block means conflict, unless its command is stop and every core's status is done. Do not wait for the
  heartbeat to move: it has not been checked that a core counts while it draws.
- Put the decision in plain C in `src/common`, given a copy of the block, so that the host tests cover: valid block,
  wrong address, bad count, stopped, no block. Write those tests first.
- The driver only reads. Do the search once at the first start and keep the answer, because the block can only appear
  before Windows. Ask for the VxD each time, as for the others.
- `VCPANEL` and the report name w9xSMP as the reason. `VELCORE_OTHER_DRIVER` stays the result.
- Say in the README that the two cannot be used in the same Windows session.

Done when: the host tests pass; `-Cores` and `-Jobs` pass as before; and in a QEMU guest with a made-up block in DOS
memory the driver answers `VELCORE_OTHER_DRIVER` and sends no IPI. A test with the real w9xSMP needs a guest it runs
in, which has not been tried.

## 2. Cheaper job sharing

**Done 29 Dec 2026, but for the page table reload.** `next` has its own cache line and indexes are taken in runs. On the
i5-4570, loops of small pieces take a third of the time and loops of tiny ones a ninth; the netbook gains nothing. The
padded thread records made no difference and were left out. The reload stays as it is: nothing measured here shows that it
costs enough to risk a stale entry. [Measurements](../decisions/2026-12-18-glidulator-performance-review.md), findings 3
and 4. What was planned:

Item 10 of the [adoption plan](adoption.md), from the
[Glidulator review](../decisions/2026-12-18-glidulator-performance-review.md). w9xSMP agrees with it in part: its tile
counter has a cache line to itself (`cl/cl_tlive.h`), but it still takes one tile at a time, which is right for pieces
as large as a 64 x 64 tile.

- **Cache lines first.** `struct VC_THREAD` (`src/lib/velcore.c`) is under 64 bytes and the records lie side by side,
  so two core threads write the same line. `struct parallel` keeps `next`, which every core writes, beside `count`,
  `fn` and `arg`, which every core reads. Give each thread record 64 bytes, and `next` its own line. By size that is
  1,536 of the 2,048 scratch bytes in the slot page. The library already refuses a driver with too little.
- **Then runs of indexes.** `job_code` takes one index for each locked add. Take several when `count` is large against
  the number of workers, and fewer near the end so that no core is left with a long tail. Keep one at a time for small
  counts. Every index must still run exactly once.
- **Last, the page table reload.** `wait_service` (`src/worker/worker32.asm`) loads CR3 when a core thread goes to
  sleep and again when it wakes. Skip it only when nothing in the client's tables changed. This is the riskiest: a
  stale entry is a silent fault. Do it only if the first two leave a cost worth removing.

Library only, except the last. No interface change.

Done when: each is measured alone with `VCBENCH` on the i5-4570 and the netbook against the build before it, with small
and large pieces, and kept only if it helps.

## 3. AVX on workers

Section 4.7 of the [design](multi-core-driver.md) already allows for it: `VC_NEED_AVX` and `VC_NEED_AVX2` exist and no
worker has them. w9xSMP does it on its hidden cores only (`ap/ap.asm`), for the same reason as ours: Windows 9x does not
save the registers.

- On each worker whose CPUID has XSAVE and AVX: set CR4.OSXSAVE, set XCR0 to x87, SSE and AVX, read it back, and only
  then report the feature. AVX2 needs CPUID leaf 7 as well. Core 0 is never changed.
- Clear the upper halves before each job. `worker32.asm` clears XMM0 to XMM7 today, which leaves them.
- Check what INIT leaves in XCR0 and CR4 before a core is parked for a restart or MS-DOS mode.
- `VCTEST`: an AVX job with a plain version gives the same bytes both ways; two clients do not see each other's
  registers; on a processor without AVX the job is refused or the plain version runs; core 0's CR4 is unchanged.

Done when: it passes in QEMU with and without AVX, then on the i5-4570. The FX-6300 has AVX without AVX2, but needs
Michael's OK first. The netbook must report neither.

## 4. The real clock of each worker

[STATUS](../STATUS.md) asks whether a core that stays awake slows core 0 where turbo is in use. w9xSMP answers that kind
of question with APERF and MPERF (`worker/worker.c`): their ratio is the clock against the nominal one.

- Read E7h and E8h only if CPUID leaf 6, ECX bit 0, is set. Read them on the core they describe.
- Show each worker's clock in `VCPANEL` and in the report, and core 0's with it. If that adds to a shared structure it is
  an interface change: version 1 is frozen, so it can only be a new field at the end.
- Then measure core 0 with the workers asleep, looking and busy, on a machine whose turbo is known to be on.

Do not ask for a higher clock as w9xSMP does (MSR 199h). It changes the machine for every program, and nothing here has
shown a need for it.

Done when: the panel shows it on the i5-4570, a processor without the counters shows nothing, and the question in STATUS
has a record.

## 5. A real program on the workers

The largest difference between the two projects. w9xSMP draws whole games on its spare cores; ours have only run tests, a
demonstration and a trial. This is Phase 4 of the [design](multi-core-driver.md) and item 4 of the adoption plan.

Phase 4 was parked until after the next Velocity9x release. 1.13.0 came out on 28 Dec 2026, so Michael can now decide
whether to start it. The renderer work is in the Velocity9x plan. What it needs from here:

- the five requests and the re-test from the [trial record](../decisions/2026-12-18-velocity9x-trial-findings.md);
- item 2 above, if its pieces turn out small;
- a way to say that a worker never began, so that the caller can draw everything itself. `vcParallelFor` does this
  already, and is the first thing to try.

Three things to learn from how w9xSMP shares a frame (`cl/cl_tlive.h`, `gpu/CLWT.c`): core 0 draws too instead of only
waiting, a piece drawn twice gives the same pixels, and a frame can always be finished by core 0 alone.

Done when: Phase 4's own test in the design is met.

## Not planned

- **Starting the cores from DOS.** It avoids a driver, but takes the cores for the whole session and needs memory
  reserved before Windows.
- **Workers that never sleep.** `vcThreadSpin` already lets a program choose that for a while.
- **Checking worker memory for damage while idle**, as w9xSMP does with a digest of its code. Its code is in memory that
  Windows does not know is in use. Ours is allocated from Windows. Consider it again if a tester's report suggests damage.
- **Sharing by the last frame's cost** (`cl/cl_split.h`). That belongs in the program, not the driver.

## Order

1 is a safety fault and comes first. 2 and 4 are small and independent. 3 can wait until something wants AVX. 5 needs
Michael's decision. Each item is its own commit, with the checks `CLAUDE.md` names for what it touches.
