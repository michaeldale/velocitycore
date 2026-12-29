# A driver that lets Windows 9x use spare CPU cores

Status: in progress. Phases 0 to 2 passed in VMs on 2026-12-17. Programs and drivers can
run work on other cores. They passed on an i5-4570 and an Atom netbook the same day, the only real machines so far.

Progress is tracked in the [roadmap](../../PLAN.md).

"VelocityCore" is Michael's working name, not final. The file is `VELCORE.VXD` to fit 8.3. It shares the
Velocity brand but does not depend on Velocity9x.

Sources read for this plan:

- `C:\everything\smp.vxd` at `eeca7fa` (Jaroslav Hensl, MIT licence)
- `C:\everything\Glidulator` at `53210fd` (GPL 2 or later). Despite being known for DOS, it has a
  working Windows 9x driver too, `GLSMP.VXD`. It is the closest prior art.
- Velocity9x `docs/plans/software-d3d-smp-workers.md` (6 Sep 2026) and the "Parked" section of
  `docs/plans/hardware-tnl.md`
- The Windows 98 DDK at `C:\98DDK`
- APEMU, source only, not run: [review](../decisions/2026-12-17-apemu-review.md)
- `C:\everything\KernelEx` at `31cdfc3` (GPL 2), source only, not run

Statements marked **(check)** come from general knowledge, not from those sources or a test.

## 1. Summary

Build one small VxD that starts the idle cores and runs code written for it on them. Windows stays
on its single core and never knows about the others. A client can use a core in two ways:

- **Job:** hand over a function and a pointer, carry on, collect the result later.
- **Core thread:** keep a core for as long as needed and feed it work through shared memory.

Main features:

- **Generic:** a C header and a small library for 32-bit programs and DLLs, plus a call table for
  other VxDs. With no driver or no spare core, the same calls run the work on core 0, so a client
  needs only one code path.
- **Installed as a device:** it appears in Device Manager under System devices, with a version
  number and the normal Update Driver, Disable and Remove buttons.
- **Hyperthreading:** supported, but treated differently from a real core. The Atom netbook has one
  core with two threads, so hyperthreading is the only thing it can gain from.

What it will not do: make existing games or programs faster by itself. Software has to be written
or changed to use it.

## 2. What already exists

| | smp.vxd | GLSMP.VXD (Glidulator) | VelocityCore (proposed) |
|---|---|---|---|
| Idea | Moves a whole Windows thread to another core | Runs a function on another core | Jobs and core threads written for it |
| If the code calls Windows | Faults, returns to core 0, carries on | Job fails | Job fails with a clear error |
| Clients at once | Several | One | Several |
| Runs job code at | Ring 3 | Ring 0 | Ring 3 for programs, ring 0 for VxDs |
| Touches the Windows scheduler | Yes: hooks every thread switch, page fault and int 3 | No | No |
| Finds cores using | Old MP table only | Broadcast to every core | ACPI table, then MP table |
| Loaded | `SYSTEM.INI`, at boot | By the game, while it runs | Device Manager, cores started on first use |
| Hyperthreads | Not distinguished | Skipped unless `GLIDULATOR_HT=1` | Reported, used by policy |
| Tested on | VirtualBox, VMware, Xeon X5460. Users report it working on two more Xeons (98 SE) and an Athlon II X4 630 (Me); failing on a third Xeon under Me, and finding no extra cores in QEMU | VM, i7-4770T, i7-4790, E8400 (Intel only) | To do |

R. Loew also sold a MULTCORE SDK for Windows 9x. It worked the same general way (programs manage
the cores themselves). Its source is not available.

### Why not just use one of them

**smp.vxd** solves a harder problem, which is running ordinary threaded programs on several cores.
Its README calls it a concept with large stability and performance issues. Two things in the code
matter for us:

- At boot it waits for each core with no timeout and with interrupts off (`smp_init.c`, "wait for
  CPU boot"). A core that does not answer hangs the boot.
- It finds cores only through the MP table. Boards with only the ACPI table show one CPU.

**GLSMP.VXD** has the right model and real results: GLQuake went from 15.4 fps on one core to
38.8 fps on four. But it is built for one program at a time, it runs the program's code in ring 0,
a fault loses that core for the rest of the session, and waiting cores spin at full speed.

**Decision (Michael, 17 Dec 2026):** build from the ground up. Follow GLSMP's model of running code
written for the purpose, and do not move Windows threads. Treat the traps Glidulator documented as
requirements. Do not copy code from Glidulator. The licence is MIT since 18 Dec 2026
([record](../decisions/2026-12-18-mit-licence.md)), so no GPL code may come in. Record: [ground-up build](../decisions/2026-12-17-ground-up-build.md).

## 3. Requirements

1. Any 32-bit program, DLL or VxD can use it, without Velocity9x installed.
2. Install, update, disable and remove through Device Manager.
3. A machine with one core, no local APIC or an unsupported setup still boots and runs normally.
   The driver loads, reports zero workers and gives the reason.
4. Cores are started on first use, not during boot, so a start failure cannot stop Windows booting.
   Every wait has a timeout.
5. A bad job or core thread is reported to its owner and does not take down Windows or other clients, as far as
   the hardware allows. Section 8 says where that limit is.
6. Idle cores sleep. They must not spin, which matters most on hyperthreads and laptops.
7. Windows 98 SE first, then 98, Me and 95. Nothing in the design should rule those out.

Not in version 1:

- Running normal Windows threads on other cores
- Calling Win32, the C runtime, DirectDraw or GDI from a job or core thread
- Handling device interrupts on other cores
- x2APIC-only machines, more than 4 GB addressing, more than 16 workers
- Dual Pentium II and III boards. Intel's manual says that on their older APIC bus, a local APIC
  that has been switched off generally cannot be switched on again without a reset, and Glidulator
  found that Windows 98 runs with it off. Probe one if it turns up, but do not promise it.

## 4. Design

```
 program / DLL                     other VxD
   |  velcore.h + velcore.lib       |  call table (found by driver name)
   |                                  |
   +---------- VELCORE.VXD (core 0, ring 0) ----------+
   |  finds and starts cores, memory registration,      |
   |  job queues, timeouts, faults, start/stop          |
   +----------------------------------------------------+
        |                 |                 |
     worker 1          worker 2          worker N
     own page directory, IDT, GDT, TSS and stacks
     sleep -> take job -> run -> report -> sleep
```

### 4.1 Finding and starting cores

1. Read the ACPI MADT for the list of enabled cores, then the MP table. The MP table can leave cores
   out: QEMU lists one per package ([measured](../decisions/2026-12-17-phase0-cores-in-vms.md)). If
   neither lists more than one but CPUID says the package holds more, try the remaining APIC IDs up to
   that count, one at a time.
2. Work out cores and hyperthreads from CPUID (leaf 0Bh, then 4, then 1), including Glidulator's
   rule for boards where the BIOS "CPUID Limit" option hides leaves 4 and 0Bh.
3. Start each core individually with INIT and two startup IPIs. Do not broadcast.
4. Switch the local APIC on only for the moment each IPI is sent, with interrupts off, then put it
   back. Both existing drivers found this necessary on Windows 98.
5. Give each core about 100 ms to answer. If it does not, send it INIT so it cannot start later in
   memory we have reused, mark it unusable and continue. APEMU allows 500 ms and three attempts, so
   measure the limit before fixing it.
   - The first core to reach the startup page claims it. Any other core halts.
   - The core writes a progress code at each startup stage. The failure report includes it.
   - Move the GDT out of the startup page before that page is reused.
6. Copy core 0's MTRR and PAT settings to each worker. Intel requires these to match across cores
   **(check)**. It matters here because Velocity9x and Glidulator switch the framebuffer to
   write-combining on core 0 at run time. Provide a "memory types changed" call so a display driver
   can ask for a new copy.

### 4.2 Sleeping and waking

- Use MONITOR/MWAIT where the CPU has it: a plain memory write wakes the worker, with no IPI and no
  driver call. Otherwise use HLT and wake it with an NMI, as smp.vxd does.
- A worker may spin briefly (tens of microseconds, tunable) after finishing a job, for clients that
  send many small jobs. On a hyperthread of core 0 the spin time is zero.
- Stopping: tell workers to finish, then leave them halted in safe memory. They must not be left
  waiting for a startup IPI: on an i7-4770T, Glidulator measured that making USB keyboard access
  under DOS 20 times slower, because such a core does not answer the BIOS's system interrupts.

### 4.3 Jobs and core threads

Both run code written for VelocityCore, under the same rules: use only your own stack and memory
prepared beforehand, and never call Windows.

| | Job | Core thread |
|---|---|---|
| Shape | Function that runs once and returns | Loop that runs until told to stop |
| Holds a core | Only while running | The whole time |
| Best for | Occasional larger pieces: decode, convert, compress | Constant small pieces: rendering, mixing, emulation |
| Cost of each piece of work | Queue, wake, reload page tables, report | One memory write and read while awake |
| Keeps state in registers and cache | No | Yes |
| Sharing cores between clients | Easy | Each thread takes a core away from everyone else |
| With no spare core | Runs in the caller | Library runs it as a normal Windows thread |

**Does a core thread perform better?** The calculation itself runs at the same speed. The gain is in
handing work over, so it matters when there are many small pieces per frame. Glidulator already
works this way: it posts one job per core that lasts the whole game and feeds it triangles through a
queue in shared memory. A draw call with a few triangles is the same kind of work, so core threads
are likely to suit Velocity9x's software Direct3D better. Phase 2 measures both before choosing.

**Recommendation:** support both, on one engine. A core thread is a job with no time limit plus a few
extra calls, so the added driver work is modest. These are not Windows threads. Windows does not
schedule them, and they cannot use Windows handles, events or critical sections. The driver supplies
its own:

- `vcThreadWait`: sleep until there is work or a stop request. Also the safe point where the driver
  refreshes the worker's memory map.
- `vcThreadSignal`: wake a core thread from core 0.
- A small lock and counter set that works between cores.

Rules for core threads:

- One per core, with no time-slicing. A client asks for a number and may get fewer.
- One worker is held back for jobs when there are two or more, so a game cannot lock out a driver.
- A core thread that ignores a stop request for 2 seconds is ended by the driver.

How both are run:

- **Program code runs in ring 3**, with FS set to null and only the memory listed in 4.4 mapped.
  An accidental Windows call then faults at once and is reported. It cannot quietly run Windows
  code on two cores at the same time.
- Unmapping KERNEL32 alone is not enough. USER32, GDI32 and other shared DLLs would stay callable,
  and KernelEx sends some Windows calls to its own DLLs outside KERNEL32 (`core/resolver.cpp`).
- **VxD code runs in ring 0** and comes through a separate queue that programs cannot write to.
- Nothing switches between clients in the middle of a job, so no FPU or SSE state has to be saved.
- The caller's x87 control word and MXCSR are passed along, so results match bit for bit. x87 errors are
  always masked, see the [netbook record](../decisions/2026-12-17-atom-netbook-hyperthread.md).
- SSE and AVX can be enabled on the workers without changing core 0. See 4.7.

### 4.4 Memory

This is the hardest part. Windows 9x has one page directory and rewrites the lower half at each
process switch, can move or page out memory at any time, and only flushes its own core's TLB.

| Memory | How a job may use it |
|---|---|
| Allocated by `vcAlloc` | Always. Fixed, and at the same address in every process. Preferred. |
| Program's own buffers, code and static data | After `vcRegister`, which locks the pages |
| Video memory and other shared DLL memory | After `vcRegister` |
| Anything else | Not allowed. It is not mapped, so using it faults and is reported. |

- Each client process gets its own page directory for the workers, so several clients can have jobs
  running. It starts empty. It holds only what that client allocated or registered, plus the driver's
  own pages, which ring 3 cannot reach. It is not a copy of the Windows page directory.
- `vcRegister` refuses the code of Windows system DLLs and of KernelEx's DLLs. They are
  recognised by name, which catches mistakes and no more. Do not use a fixed address: KernelEx expects KERNEL32 at `BFF70000` on 98
  and `BFF60000` on Me (`vxd/vxdmain.cpp`).
- Each worker reloads its page tables before a job, and global pages stay off on workers, so old
  translations cannot survive.
- `vcUnregister` waits until that client's jobs have finished and its core threads have reached
  `vcThreadWait`. Glidulator got wrong pictures and then page faults from changing memory under a
  running worker. Adding memory while a core thread runs is safe; removing or moving it is not.
- The client's job code must be registered too. The library does this for the calling module. A VxD
  client registers its own code and data the same way.

### 4.5 Job queue

- A job is submitted with `DeviceIoControl`, into a queue only the driver can write. The first idea was
  a queue in shared memory, to save that call. Phase 2 left it out: small pieces of work go to a core
  thread, which needs no call. Add it if the hardware gate shows that jobs cost too much.
- Workers are shared between clients in turn, so one busy program cannot starve a display driver.
- Waiting: spin briefly, then `Sleep(0)`/`Sleep(1)`. Drivers that must not yield can poll instead.
- Core threads skip this queue. The client and the thread share their own.
- The join cost has not been measured. It decides the smallest job worth sending, so Phase 2
  measures it before any client is written.

### 4.6 Hyperthreading

Glidulator's results on real hardware:

| Machine type | Using hyperthreads as extra workers |
|---|---|
| 4 cores + HT, GLQuake, Windows 98 | 11% faster in one test; no gain in another |
| 4 cores + HT, Nature, DOS | Slower: 114 down to 88 fps |
| 2 cores + HT | One worker per real core is faster |

So on machines with real spare cores, hyperthreads stay off by default.

The netbook is different. The Atom N280 has one core and two threads, so GLSMP's default rule gives
it no workers. The Atom executes in order and waits on memory often, so a second thread may recover
more than it does on a big core **(check)**. It also takes time away from Windows, because both
threads share one core. The only fair measure is total time for the game's work plus the job.

Policy setting:

- `Auto` (default): real cores first. Use core 0's hyperthread only when there is no other core,
  and only if Phase 5 shows a gain on the netbook.
- `Off`: real cores only.
- `All`: every thread, real cores first and core 0's sibling last.

The API tells the client which kind each worker is, so a client can decline a slow one.

### 4.7 SSE and AVX

Velocity9x may use these later, as an option. The interface allows for them from version 1, because
adding them afterwards would change the job structure.

- **Why workers suit AVX:** Windows 9x does not save the AVX registers when it switches threads
  **(check)**, so two programs using AVX on core 0 could corrupt each other. smp.vxd avoids this by
  hooking every thread switch. Nothing switches threads in the middle of a job, so a worker does not
  have the problem. VelocityCore never enables AVX on core 0.
- **SSE on core 0** is used only if Windows has enabled it. Whether 98 SE keeps SSE state across thread
  switches has not been checked on our machines. Windows 95 does not enable it.
- **Declared needs:** a job or core thread states the features it needs, and may supply a plain version.
  The driver uses only workers that have the features. Anything that runs on core 0, including core 0's
  share of `vcParallelFor`, uses the plain version unless core 0 has them. If neither can run, the
  result is `UNSUPPORTED`. It never runs code the core cannot execute.
- **Finding out:** `vcGetInfo` gives the features enabled on each worker and on core 0. A client must
  not use CPUID for this, because the operating-system bit describes the core that runs it.
- **Clean state:** x87, SSE and AVX registers are reset before each job, so nothing passes from one
  client to another. The caller's control words are then applied.
- **Stacks** are aligned to 32 bytes on entry.
- **Driver code** that can interrupt a job does not use these registers.

Version 1 has the interface and SSE2. AVX and AVX2 stay off until tested on real hardware.

For Velocity9x:

- The software rasterizer uses only integers (`src/display32/d3d/d3d_raster.c`), so an SSE2 or AVX2
  version can match the plain one byte for byte. Core 0 and a worker can then share a picture while
  using different versions.
- Floating-point work can round differently between x87 and SSE. Work shared between cores must use
  the same arithmetic on each.
- AVX alone does not widen integer work; that needs AVX2. From general knowledge **(check)**: the
  i5-4570 has AVX2, the FX-6300 has AVX only, the Atom N280 has SSE2 only, and the Pentium III has
  SSE only. Start with SSE2.
- Writes to video memory may be the real limit. Measure that first.

### 4.8 Network drivers

A network card driver or a new TCP stack may use VelocityCore later (Michael, 17 Dec 2026). The card's
interrupts and all Windows calls stay on core 0. A worker could do encryption, checksums and perhaps
the TCP processing. That needs three things, which other drivers can use too:

1. **Completion notice for VxDs.** A driver cannot sit and wait for a job. It gives a callback, which
   VelocityCore runs on core 0 as a VMM event. How a worker gets core 0's attention is open: Windows
   leaves the local APIC off on some machines, so a worker cannot interrupt core 0, and core 0 checks
   on a timer. Phase 2 measured up to about 20 ms, sometimes 31. A network driver would look at its jobs
   at each interrupt of the card, or need a better way
   ([what was tried](../decisions/2026-12-17-phase2-jobs.md)).
2. **Buffers a card can use.** `vcAlloc` gets an option for memory that is physically contiguous, and
   returns its physical address.
3. **Buffer pools.** A driver registers a pool once and reuses it. Registering memory for each packet
   would cost too much.

The code is written from the ground up. No Linux code is copied.

## 5. Interface for developers

```c
#include "velocitycore/velcore.h"         /* plain C, no C runtime needed */

VC_CLIENT *vc = vcOpen(VC_API_VERSION);   /* always works; may have 0 workers */
vcGetInfo(vc, &info);                     /* workers, kind and features of each, reason if none */

void *buf = vcAlloc(vc, bytes);
vcRegister(vc, vram, vram_bytes);

VC_JOB job = { draw_band, &band, 0 };
vcSubmit(vc, &job);                       /* no workers: runs here, now */
draw_my_own_band();
vcWait(vc, &job, timeout_ms);             /* DONE, FAULT, TIMEOUT, LOST, UNSUPPORTED or CANCELLED */

job.needs = VC_NEED_SSE2;                 /* optional; 0 means plain code */
job.fn = draw_band_sse2;
job.fn_plain = draw_band;                 /* used where SSE2 is missing, such as on core 0 */

vcParallelFor(vc, fn, ctx, count, 0, 0);  /* the common split-and-join case */

/* core thread: keeps a core until stopped */
VC_THREAD *t = vcThreadStart(vc, render_loop, &queue, 0);
queue.head++;                             /* add work */
vcThreadSignal(t);                        /* cheap if it is already awake */
vcThreadStop(t, timeout_ms);

vcClose(vc);
```

- Clients load it at run time, so shipping support does not require users to install the driver.
- The structures carry sizes and an API version. A later driver takes programs built for an earlier
  minor version, and a later program works with an earlier driver
  ([rules](../decisions/2026-12-17-interface-version-1.md)).
- Library builds for Open Watcom and MinGW first, as those are what the likely clients use.
- VxD clients find the driver by name with `Get_DDB` and get a table of functions. This avoids
  needing a device ID from Microsoft.
- 16-bit code is not a direct client. `V9XDISP.DRV` would go through its mini-VDD.
- The SDK includes a validation mode that runs jobs on core 0 under the same rules (registered
  memory only, no Windows calls). Most client bugs can then be found without a second core.

## 6. Install and management

- `VELCORE.INF` + `VELCORE.VXD`, class System, as a root-enumerated device. Configuration Manager
  loads it (`DevLoader=*CONFIGMG`, `DeviceDriver=VELCORE.VXD`), a route Microsoft documents for
  Plug and Play VxDs. Needs a spike on 98 SE, and on 95 where the installer is less forgiving.
- Install either with Add New Hardware and Have Disk, or with `SETUP.EXE`, which also does silent
  installs so Velocity9x or another project can bundle it.
- Update with Update Driver or a newer `SETUP.EXE`. The file is in use, so the replacement happens
  at the next restart. `SETUP.EXE` never replaces a newer version with an older one, because
  several projects may ship it.
- Because it is loaded by Device Manager and not from `SYSTEM.INI`, Disable and Safe Mode give a
  way out if it misbehaves. Both were seen to work on 98 SE in VMware
  ([record](../decisions/2026-12-17-phase0-install.md)).
- `VCPANEL.EXE`: shows cores, hyperthreads, worker state, per-worker load, clients, fault counts
  and the reason when there are no workers. Settings: maximum workers, hyperthreading policy, off.
  It has a Test button and Save Report for remote testers.
- A tray icon (Michael, 17 Dec 2026), as part of `VCPANEL.EXE`: cores found, features in use and the
  load of each core, in the style of a Linux CPU monitor. It must cost almost nothing: plain Win32,
  about one update a second, and only an icon redraw while its window is closed. Workers count their
  busy time, and the panel asks the driver for it once a second. Core 0's load comes
  from Windows' own performance counters.
- No message boxes during boot.

**Updates and reports, later (Michael, 17 Dec 2026).** Two buttons in the panel, as Velocity9x has:

- *Check for updates*: asks michaeldale.com.au, shows the new version, downloads the zip, checks it and runs
  its `VCSETUP.EXE`. Setup already updates safely and refuses an older version.
- *Send report*: sends `VCREPORT.TXT` and shows a code to quote.
- Only when pressed. No background checks and nothing sent unasked.
- The download is plain HTTP, so an Ed25519 signature protects it, not the connection. Suggested: a key of
  our own, not Velocity9x's. Michael makes and keeps it, outside the repository.
- Reuse Velocity9x's code for the protocol, signature, hashes and unzipping (`include/velocity9x/update_proto.h`,
  `src/common/`, `tools/diag/update_win32.c`; plan in its
  `docs/plans/optional-update-checker-and-auto-updater.md`). The INF part is not needed.
- Build and test against a local server first. The entry on the live server needs Michael's OK.
- Wanted before the first outside tester. A version without it has to be updated by hand once.

## 7. First users

Ordered by how soon they would prove something:

1. **Self-test:** checksum, memory pattern and floating point jobs compared with core 0.
2. **Velocity9x software Direct3D.** It already has a plan to draw alternate rows on a second CPU,
   the row loop calls nothing outside its own file, and its output can be compared byte for byte.
   That plan said no target machine had a second CPU. The test fleet now has many multi-core PCs,
   and the VM guests can be given several. It would move from smp.vxd to VelocityCore. **Confirmed as the
   first client (Michael, 17 Dec 2026).**
3. **Velocity9x OpenGL CPU lighting and vertex work,** mainly on the GMA 950. Possibly the best
   netbook case, but only if Phase 5 is positive.
4. **Glidulator.** Its workers are already long-running `fn(arg)` loops, which map directly to core
   threads, so an adapter should be small. This
   would be the proof that the interface is really generic. Needs its author's interest.
5. **Others:** Mesa9x, video and audio decoders, emulators, Ironfield.

Games that are limited by the graphics card or by their own single thread will not improve.

## 8. Risks

| Risk | What we do |
|---|---|
| Hard lock-ups during development, with no debugger | VMs first. A small log in fixed memory, shown after restart if it survives. Remote testers only after Phase 3. |
| Ring 3 jobs can still damage shared memory that Windows 9x leaves open to every program | Accept. A normal program has the same power. Ring 3 does protect VxD memory. |
| Job never ends, or a core thread will not stop | Time limit for jobs, stop limit for core threads. The driver interrupts the worker with an NMI and recovers it. |
| Windows changes memory under a job | Locking, registration rules, stress test with paging and process switches |
| GLSMP.VXD or smp.vxd on the same machine | GLSMP restarts every other core when it starts, which would kill our jobs. Detect both by name; refuse to start if either is active. If cores vanish mid-job, report LOST and restart them later. |
| APEMU on the same machine | It starts its core before Windows and keeps it. Restarting that core would kill its device. Detect it by INT 2Fh AX=C000h (`APRG`) or the VxD name `APBRIDGE`, and refuse to start. |
| Suspend, restart, and "Restart in MS-DOS mode" | Stop workers on those events. Restart them on next use. Test each one. |
| AMD barely tested: one user report for smp.vxd, none for GLSMP | Virtual AMD topology only until real machines are allowed. FX-6300 first after that. |
| Compiler: a user reports that smp.vxd built with Open Watcom 2.0 does not load, and 1.9 does | Use the toolchain that already builds Velocity9x's mini-VDD, and check the output loads in Phase 0 |
| VMs hide real timing, APIC and TLB faults | Nothing is called working until it passes on a real machine. Needs Michael's OK at the gate after Phase 2. |
| Different CPU speed behaviour or battery use with more cores awake | Deep sleep when idle. Measure single-thread speed with the driver idle and not installed. |
| No client gains enough to matter | Phase 4 is a stop point |

## 9. Test machines

| Machine | CPU | Use |
|---|---|---|
| QEMU and VMware guests on the dev PC | 2 to 8 virtual | Daily development. Speed numbers do not count. |
| i5-4570 | 4 cores, no HT | Main real machine |
| W9QI0DAD, FX-6300 | 6 cores in 3 pairs | First AMD |
| MICHAEL-NETBOOK, Atom N280 | 1 core, 2 threads | Hyperthreading |
| A8U4I5, Pentium III | 1 core | Must install cleanly and report zero workers |
| Remote: i3-540, i3-3250 (2 cores + HT); Core 2 Duo E7500, T7250; A10-5700; Ryzen 5900HX | Mixed | After Phase 3, with each owner's agreement |

**The i5-4570 and the netbook are allowed (Michael, 17 Dec 2026).** The others are listed for when he allows them.

The table comes from the Velocity9x records. Confirm what is online and where before testing.

## 10. Phases

**Phase 0: prove the basics with existing code (VMs).**
Run Glidulator's `VXDLOAD.EXE` tests unchanged on a QEMU guest and a VMware guest with 2 and 4
processors. If QEMU does not work, use VMware and record why: a user reports smp.vxd finds no extra
cores there. Write a read-only survey tool for MADT, MP table, CPUID, APIC state, MTRRs and MWAIT.
Spike the INF with a VxD that does nothing. If the INF fails, try creating the device from the VxD
through Configuration Manager, or loading it through INT 2Fh AX=1605h. APEMU does both. A third
fallback is a `StaticVxD` value under `HKLM\System\CurrentControlSet\Services\VxD`, as KernelEx uses.
Check whether Safe Mode skips it.
Optional second startup test: `APEMU.COM` with `GUS.MOD` from plain DOS, in a VM that can be rolled
back. It prints the APIC IDs, the startup stage reached and the APIC error, which may explain a guest
that finds no extra cores.
*Passed, 17 Dec 2026:* see section 12. APEMU was not run.
*Go on if:* extra cores start and run a job in at least one VM, and the empty device installs,
updates, disables and removes. Then review contact with the two authors.

**Phase 1: start, sleep, stop (VMs).**
Core discovery, start with timeouts, MWAIT and HLT sleep, parking, settings copy. VMs often hide
MWAIT, so the HLT path gets tested first.
*Done when:* 1,000 start and stop cycles, clean restart, shutdown and MS-DOS mode.
*Passed, 17 Dec 2026:* [record](../decisions/2026-12-17-phase1-start-sleep-stop.md). Suspend and resume were added later.

**Phase 2: jobs and core threads (VMs).**
Both kinds of work, ring 3 and ring 0, memory registration, several clients, faults, timeouts,
library, self-test.
*Done when:* self-test matches core 0 bit for bit for an hour while another program forces paging (the hour was dropped
for now);
killing a client mid-job leaves Windows and other clients running; a bad pointer, an endless loop
and a Windows call are each reported correctly. Test calls into KERNEL32, USER32 and GDI32, and repeat
with KernelEx installed, because some testers use it. An SSE2 job gets clean registers and an aligned
stack, runs its plain version when no worker is free and core 0 lacks SSE2, and reports `UNSUPPORTED`
when it has no plain version. A test VxD gets its completion callback on core 0, and uses a buffer from a
registered pool with a known physical address (4.8).
*Passed, 17 Dec 2026:* [record](../decisions/2026-12-17-phase2-jobs.md), but not repeated with KernelEx.

**Gate: real hardware, needs Michael's OK.**
Repeat Phases 1 and 2 on the i5-4570, FX-6300, netbook and Pentium III. Check that sleeping workers
do not slow core 0. Measure the cost of handing over work, as a job and to a core thread, on each
machine. VM timings cannot answer this. Choose the method for Phase 4 from the result.
Check on 98 SE whether SSE state on core 0 survives thread switches. Test AVX on workers on the
i5-4570 and FX-6300, with core 0 left unchanged.
*i5-4570, 17 Dec 2026:* phases 1 to 3 [passed](../decisions/2026-12-17-first-real-machine-i5-4570.md). AVX, SSE state and sleep are still to do.
*Netbook, 17 Dec 2026:* [passed](../decisions/2026-12-17-atom-netbook-hyperthread.md), and showed that x87 errors must stay masked on a worker.

**Phase 3: install and manage.**
INF, `SETUP.EXE`, `VCPANEL.EXE`, report file, upgrade and downgrade tests, on 98 SE. Me and 95 follow
after the first release.
*Update check, 29 Dec 2026:* [built](../decisions/2026-12-29-update-check.md), in use since 0.1.2.
*Report button, 29 Dec 2026:* [built](../decisions/2026-12-29-send-report.md), not tried with the real server.
*Done when:* a tester can install, run the test, send a report and remove it without help.
*Built, 17 Dec 2026, passed in VMs:* [record](../decisions/2026-12-17-phase3-setup-and-panel.md). No tester has tried it.

**Phase 4: one real client.**
Velocity9x software Direct3D rows, behind a setting, output compared byte for byte.
*Stop point:* if two or more real cores do not give a clear gain on the 4570 and the FX-6300,
write up why before adding clients.

*Parked (Michael, 17 Dec 2026):* the next Velocity9x release has no VelocityCore support. The trial comes
after it. So does one line in Velocity9x's log: driver version, extra cores running, and the reason if
there are none. Add it when testers get VelocityCore or when the trial starts, whichever is first. It only
looks, and must not start the cores.

*Trial begun, 17 Dec 2026, in a VM:* a worker runs code in Velocity9x's HAL and writes video memory. It stopped at a
[lock-up in VelocityCore](../issues/2026-12-17-first-use-deadlock.md), now fixed. It asks for these,
none of them done yet. Version 1 was frozen without them
([record](../decisions/2026-12-29-interface-version-1-frozen.md)), so each has to be an addition:
- name the parts of a module to register, and not all of it;
- have `vcThreadStart` refuse when there is no worker, if asked;
- wait until a core thread has caught up;
- free `vcAlloc` memory in `vcClose` when there is no driver (now it leaks), and say in `velcore.h` what `vcClose` frees;
- say in `velcore.h` how to learn why `vcRegister` or `vcAlloc` failed.

*Trial on real hardware, 18 Dec 2026:* five more findings. A wait that gives the hyperthread back (`vcWaitFor`),
a test of write-combined memory on a worker, a README section for display drivers and `vcOpenEx`, which leaves the
module out, are done; the signal already skips the driver. This also covers the first list's "name the parts of a
module to register".
[Record](../decisions/2026-12-18-velocity9x-trial-findings.md)

**Phase 5: hyperthreading on the Atom.**
The same client plus an OpenGL lighting test on the netbook, worker on and off, measuring whole
frame time. Set `Auto` from the result. `VCDEMO` alone gained 1.66 times (17 Dec 2026). Repeat on a 2-core HT machine.

**Other programs, parked (Michael, 17 Dec 2026).**
Looked for maintained Windows 9x programs that could use this. From their web pages; nothing was built or tried.

- *Best fit:* MPlayer (colour conversion and scaling by rows, then decoding) and mesa9x (software OpenGL, already
  multithreaded, but it makes code as it runs).
- *In part:* DOSBox-X, for scaling and its Voodoo drawing. Browsers such as RetroZilla, for decoding pictures.
- *Little gain:* encryption, so SSH clients and HTTPS. The network is far slower. Estimated, not measured.
- *First needed:* a MinGW library. The licence (MIT) lets GPL programs link it. mesa9x is by the author of smp.vxd.

**Phase 6: release.**
SDK with two samples, documentation, public repository, then offer adapters to other projects. Broken down in the
[adoption plan](adoption.md).

## 11. Decisions

| # | Question | Answer (Michael, 17 Dec 2026) |
|---|---|---|
| 1 | Jobs only, or threads too? | Code must be written for it. Threads are fine if they perform better. Plan: support both, see 4.3. |
| 2 | Fork or new code, and licence | New code from the ground up. Licence: MIT (Michael, 18 Dec 2026, [record](../decisions/2026-12-18-mit-licence.md)). |
| 3 | First client | Velocity9x software Direct3D |
| 4 | First Windows version | 98 SE |
| 5 | Machines that may be crashed | VMs, the i5-4570 and the netbook |
| 6 | Contact the other authors? | Not decided. Review after Phase 0. |
| 7 | Name | VelocityCore or similar. Not final. A quick web search found no driver with that name. |
| 8 | SSE and AVX | Wanted in Velocity9x later, as an option. Allow for it in the interface from version 1, see 4.7. |
| 9 | Network driver or TCP stack | Possible later. Allow for it in the interface, see 4.8. Do not copy Linux code. |
| 10 | VelocityCore in the next Velocity9x release? | No, not even in the log. Parked, see Phase 4. |
| 11 | Updates from michaeldale.com.au | Yes, later: before the first outside tester. See section 6. |

## 12. Related

- Interface: [version 1 and how it may grow](../decisions/2026-12-17-interface-version-1.md)
- Phase 3 results: [setup and panel](../decisions/2026-12-17-phase3-setup-and-panel.md)
- Phase 2 results: [jobs and core threads](../decisions/2026-12-17-phase2-jobs.md)
- Phase 1 results: [start, sleep, stop](../decisions/2026-12-17-phase1-start-sleep-stop.md)
- Phase 0 results: [cores in VMs](../decisions/2026-12-17-phase0-cores-in-vms.md) and
  [install](../decisions/2026-12-17-phase0-install.md)
- If this goes ahead, Velocity9x's `software-d3d-smp-workers.md` needs updating: it assumes smp.vxd
  and says no target has a second CPU. Not changed yet.
- Intel SDM volume 3: APIC, multiple-processor initialisation and memory type chapters
- Microsoft: [loading a Plug and Play VxD](https://techshelps.github.io/MSDN/KB/Source/win32ddk/q140731.htm),
  [DevLoader entries in an INF](https://techshelps.github.io/MSDN/KB/Source/win95ddk/q180578.htm)
- MULTCORE background: [VOGONS](https://www.vogons.org/viewtopic.php?p=1040213),
  [MSFN](https://msfn.org/board/topic/173017-can-win-98-benefit-from-cpu-with-hyperthreading)
