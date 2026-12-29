# Using VelocityCore in your program

For people who want to run part of their program or driver on the processor cores that Windows 95, 98 and Me
leave idle. It covers building with the library, the two ways to hand work over, memory, failures, drivers and
shipping. The header [`include/velocitycore/velcore.h`](../include/velocitycore/velcore.h) is the reference for
each call; this page says how they fit together.

**The interface is version 1, and it is frozen** as 0.1.0 published it
([record](decisions/2026-12-29-interface-version-1-frozen.md)). It can grow, but nothing in it changes or goes away. A
program built against version 1 will keep working with every later driver, and with no driver at all.

VelocityCore is under the [MIT licence](../LICENSE): use it in any program or driver, open or closed, and ship
the driver with it, as long as the licence notice goes along.

## Is it worth it?

VelocityCore runs code you have written for it on the other cores. It does not run Windows threads there, and
nothing gets faster on its own. It pays when your program has work that:

- can be split, or handed to another core while the program goes on, such as drawing rows of a picture, building
  vertices, mixing sound or decoding;
- uses only memory and arithmetic, without Windows, the C runtime's input, output or memory functions, or other
  DLLs;
- comes in pieces of at least tens of thousands of cycles. Handing a piece to a core thread that is awake costs
  150 to 350 cycles; to one that has to be woken, 2,300 to 10,000 (Atom N280 and i5-4570). A job costs several
  microseconds, because it calls the driver.

Measured examples: the sample `VCDEMO` draws 3.7 times as fast on an i5-4570's four cores, and 1.66 times as fast
on an Atom N280 with its hyperthread switched on.

## What you need

- **Open Watcom or MinGW** to build. For MinGW, a 32-bit GCC (i686) that uses `MSVCRT.DLL`: Windows 98 has no UCRT.
- `VelocityCoreSDK-<version>.zip` from the [releases page](https://github.com/michaeldale/velocitycore/releases) (from
  0.1.3). It has this guide, the headers, the samples, the driver to ship, and the library: `velcore.lib` for Open Watcom
  and `libvelcore.a` for MinGW. To build the libraries from the source, use
  [`scripts/build.ps1`](../scripts/build.ps1), and then [`scripts/build-mingw.ps1`](../scripts/build-mingw.ps1).
- To use extra cores: `VELCORE.VXD` installed, and a processor with more than one core or thread. Without them the
  same calls run your work on the normal processor, so you need only one version of your code.

Build the code that may run on another core **without stack checks** (`-s`): a stack check reads FS, which is empty
on a worker. The library itself needs only KERNEL32.

```
wcl386 -bt=nt -l=nt_win -s -i=path\to\include yourprogram.c path\to\lib\velcore.lib
```

With MinGW:

```
gcc -O2 -march=i586 -fno-tree-loop-distribute-patterns -static-libgcc -mwindows -Ipath/to/include yourprogram.c path/to/lib/libvelcore.a
```

**`-fno-tree-loop-distribute-patterns` matters.** Without it GCC can turn a plain loop that clears or copies memory into a
call to `memset` or `memcpy`. MinGW has those in `MSVCRT.DLL`, which code on another core must not call, so the job ends
with `VC_FAULT`. For the same reason do not call `memset`, `memcpy` or functions such as `sin` there yourself, and do not
copy large structures with `=`. GCC may also move an ordinary write past a `volatile` one: when another core waits for
a word, write it with `vcAdd` or `vcUnlock`, or make the data it stands for `volatile` too.

The samples to start from, each small enough to read in one go. They give the same result with and without the
driver:

| Sample | Shows |
|---|---|
| [`samples/blur.c`](../samples/blur.c) | An image filter: a loop shared with `vcParallelFor`. The shortest way |
| [`samples/mixer.c`](../samples/mixer.c) | A sound mixer on a core thread, with `vcWaitFor` and `vcThreadSpin` |
| [`samples/drvjob.asm`](../samples/drvjob.asm) | A minimal VxD that runs a job, with [a program](../samples/drvjob.c) to load it |
| [`samples/vcdemo.c`](../samples/vcdemo.c) | A window that draws with one core, jobs and core threads. Read `draw_rows`, then `draw_with_jobs` and `draw_with_threads` |

## The rules for code on another core

A function you hand over may use only:

- its argument and its own stack (32 KB);
- memory from `vcAlloc`, or memory you registered with `vcRegister`;
- the code and data (statics too) of the module that called `vcOpen`, which `vcOpen` registers for you.

It must not call Windows, the C runtime's input, output or memory functions, or any DLL. A mistake does not run
quietly on two cores at once: it ends the job with `VC_FAULT`, and `job.fault` says where. Common mistakes:

- **Pointers to the caller's stack.** A local variable of the function that calls `vcSubmit` lives on a Windows
  thread's stack, which is not registered. Put shared data in `vcAlloc` memory or a static.
- **`malloc` or `new` memory** that was not registered.
- **Floating point exceptions.** Work starts with the caller's x87 precision and rounding, but with errors masked.
  Do not unmask them: on some processors Windows would blame, and end, whichever program runs on the normal
  processor.
- **Waiting for a Windows event, mutex or critical section.** None of them work there. Use `vcLock`, `vcAdd` and
  plain memory.

## One: jobs

A job is a function that runs once on any free worker and returns. Good for occasional larger pieces.

```c
#include <string.h>
#include "velocitycore/velcore.h"

struct sum { const vc_u32 *data; vc_u32 count; vc_u32 total; };

static void __cdecl add_up(void *arg)   /* runs on a worker, or here */
{
    struct sum *s = (struct sum *)arg;
    vc_u32 i;
    vc_u32 total = 0;

    for (i = 0; i < s->count; i++) {
        total += s->data[i];
    }
    s->total = total;
}

vc_u32 add_up_elsewhere(VC_CLIENT *vc, struct sum *s) /* s and s->data from vcAlloc */
{
    VC_JOB job;

    memset(&job, 0, sizeof job);
    job.fn = add_up;
    job.arg = s;
    if (vcSubmit(vc, &job) == VC_PENDING) { /* it started on a worker */
        /* ... do something else here ... */
        vcWait(vc, &job, 2000);
    }
    if (job.result != VC_DONE) {             /* lost, ended or refused: do it here */
        add_up(s);
    }
    return s->total;
}
```

With no worker, `vcSubmit` runs the job before it returns, and `job.result` is already `VC_DONE`. The `VC_JOB`
must stay where it is until the job has finished. A job is ended after `limit_ms` (2 seconds if 0).

To split a loop between the workers and the calling processor, use `vcParallelFor`. It returns when every index is
done:

```c
static void __cdecl shade_row(void *arg, vc_u32 row) { /* ... */ }

vcParallelFor(vc, shade_row, image, height, 0, 0);
```

Make each index a piece of a few hundred cycles or more, such as a row of a picture. In a loop with many indexes each
core takes up to 16 at a time, so neighbouring indexes often run on the same core.

Each job and each `vcParallelFor` calls the driver, which costs several microseconds. For work that comes many
times a frame, use a core thread.

## Two: core threads

A core thread keeps a core until it returns, and is fed through memory you share with it. Handing a piece over is
then a write to memory and `vcThreadSignal`, without calling the driver. Good for a steady flow of small pieces:
rendering, mixing, emulation.

```c
struct queue {                 /* in vcAlloc memory */
    volatile vc_u32 ready;     /* raised by the program when a batch is ready */
    volatile vc_u32 done;      /* set by the thread when it has built that batch */
    struct batch batch;
};

static void __cdecl builder(VC_THREAD *self, void *arg)
{
    struct queue *q = (struct queue *)arg;

    while (vcThreadWait(self)) {         /* 0: it is asked to stop */
        while (q->done != q->ready) {    /* look every time: work may predate the wait */
            vc_u32 wanted = q->ready;

            build(&q->batch);
            q->done = wanted;            /* last, after the results */
        }
    }
}
```

And in the program:

```c
VC_THREAD *thread = vcThreadStart(vc, builder, q, 0);

/* for each batch */
fill(&q->batch);
q->ready++;
vcThreadSignal(thread);
/* ... the program's own work: this is where the gain is ... */
if (!vcWaitFor(vc, &q->done, q->ready, 2000) || vcThreadResult(thread) != VC_PENDING) {
    /* stuck or lost: stop it and build here from now on */
}

/* at the end */
vcThreadStop(thread, 2000);
```

- **Do your own work while the thread works.** Waiting idle for each piece gains little. Glidulator, which works this
  way, gained most by letting the game's core draw its own share whenever it would otherwise wait.
- **Wait with `vcWaitFor`, not a loop.** Where the worker is the other hyperthread of the normal processor, a loop
  slows it; `vcWaitFor` lets the driver sleep the normal processor until the word is written. Elsewhere it loops.
- **`vcThreadSpin`** sets how long the thread stays awake after its work before its core sleeps. A thread that is
  awake starts about 2,000 cycles sooner. The default is 200 microseconds on real cores and 5 on hyperthreads,
  where staying awake slows the normal processor. Set it longer than the gap between your pieces if they come
  less often than that, and only on real cores.
- **One worker is kept for jobs** when there are two or more, so `vcThreadStart` gives NULL when the others all
  have core threads. With no worker at all it starts an ordinary Windows thread that runs the same function.
- Write each word that another core reads from one side only, and put the word that says "done" last. x86 keeps
  stores in order, so nothing more is needed. `vcLock` is for short pieces of code only; it never sleeps.

## Memory

| Memory | How |
|---|---|
| Data shared with workers | `vcAlloc`. Fixed, the same address in every process, freed by `vcFree` or `vcClose`. |
| Memory for hardware (DMA) | `vcAllocEx` with `VC_ALLOC_CONTIGUOUS`, which gives the physical address too. |
| Your own buffers | `vcRegister`. It locks them. `vcUnregister` before you free them; it waits for this client's jobs. |
| Your module's code and data | Registered by `vcOpen`. |
| A large DLL that needs a small part of itself | `vcOpenEx(VC_API_VERSION, VC_OPEN_NO_MODULE)`, then `vcRegister` whole code sections and the data used. Not single functions: a compiler can end one function in another's code. |
| Video memory | `vcRegister` it; see the README's [section for display drivers](../README.md#for-display-drivers). |
| Windows' own DLLs | Refused. |

Adding memory while a core thread runs is safe. Taking it away waits until the thread is back in `vcThreadWait`.

## Finding out what you got

```c
VC_INFO info;

memset(&info, 0, sizeof info);
info.bytes = sizeof info;
vcGetInfo(vc, &info);
/* info.workers: how many. info.worker[i].kind: a core or a hyperthread.
   info.reason, vcReason(info.reason): why there are none. */
```

Write the driver version, the number of workers and the reason into your program's log; it answers most questions
from testers. Ask for newer features with `vcHas` (for example `VC_FEATURE_WAIT_FOR`), never by the driver's version.

## When things go wrong

| Result | Meaning | What to do |
|---|---|---|
| `VC_DONE` | It ran | |
| `VC_FAULT` | It broke a rule above; `job.fault` has the place | Fix the code; run it here meanwhile |
| `VC_TIMEOUT` | It ran past its limit and was ended | Same |
| `VC_LOST` | The core went away: sleep, another multi-core driver, a fault | Run it here; later calls may find workers again |
| `VC_UNSUPPORTED` | Nothing can run it, for example SSE that no worker has | Give `fn_plain`, or run it here |
| `VC_CANCELLED` | You cancelled it, or the client was closed | |

Every wait has a timeout. Keep a way to do the work on the normal processor, and use it whenever a result is not
`VC_DONE`. A program that ends without `vcClose` is cleaned up by the driver; other programs go on.

**SSE.** Set `needs` to `VC_NEED_SSE` or `VC_NEED_SSE2` and give `fn_plain`, the same work without them. The job runs
on a worker that has them, or `fn_plain` runs. AVX is never used, because Windows 9x does not save its registers.

## Drivers

A VxD finds VelocityCore with `Get_DDB` by the name `VELCORE `; `DDB_Reference_Data` points to a table of calls
(`struct vc_driver_table` in [`driver.h`](../include/velocitycore/driver.h)). Its jobs run in ring 0 under the same
rules, and it registers its own code and data. A callback tells it, on the normal processor, up to 20 ms after a
job has ended; a driver that cannot wait that long looks at the job's slot itself. All calls but submit, wake and
cancel may block, so call them from a thread. [`samples/drvjob.asm`](../samples/drvjob.asm) is the smallest example,
and [`tools/diag/vctestd.c`](../tools/diag/vctestd.c) a fuller one, in C.

A display driver should read the README's [section for display drivers](../README.md#for-display-drivers): one
client per process, write-combined memory and `vcMemoryTypesChanged`.

## Shipping

- Link `velcore.lib` or `libvelcore.a` into your program. Nothing else is needed for it to run without VelocityCore.
- Include the text of [`LICENSE`](../LICENSE) with your program or its documentation.
- To install the driver from your own setup, put `VCSETUP.EXE` and `VELCORE.VXD` (in `driver` in the zip) together and run
  `VCSETUP /driver`. It installs or updates the driver only, never replaces a newer one, and shows no window.
  Exit code 0: done; 3: done, Windows must restart; 1: failed. It writes `VCSETUP.LOG`. A driver Windows
  has loaded is never swapped while it runs: the new file loads at the next start, and the exit code is 3.
  `VCSETUP /list` names the build loaded and the build, size and SHA-256 of the file on disk.
- The user decides in the VelocityCore panel whether hyperthreads are used, or whether VelocityCore is used at all.
  Your program follows that without asking.

## Testing it

- `VCTEST` tests the driver and library on a machine: jobs, core threads, faults, memory, memory types.
- `VCBENCH` times a hand-over to a core thread, with the options of `vcThreadSpin` and `vcWaitFor`.
  `VCBENCH /share` times shared loops with pieces of several sizes.
- `VCDEMO /check` draws the same pictures with one core, jobs and core threads, and compares them byte for byte.
- Compare your own results with the normal processor's, byte for byte, before you trust a speed figure. Virtual
  machines hide timing faults, and their speed figures say little; measure on real machines.
