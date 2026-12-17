# Windows can lock up when a program opens VelocityCore while others are loading

Status: done, fixed 2026-12-17
Filed: 2026-12-17. Found in: 0.1.0, build 72c84007, VMware guest, by the Velocity9x trial. Every earlier build has it.

## What happened

Velocity9x's trial called `vcOpen` from its display driver DLL (4.9 MB, in shared memory) soon after Windows had
started. In three of five boots the guest stopped answering. Its record is in the Velocity9x repository, branch
`velocitycore-trial`, `docs/decisions/2026-12-17-velocitycore-trial-stops-at-a-vm-lock-up.md`.

It was repeated without any Velocity9x code in our own VMware guest: a 4.8 MB DLL in shared memory that does
nothing but open VelocityCore and run a job, as the first use after a restart. It locked most boots.

## The cause

Read from the memory of a locked guest, through VMware's debug port:

| Thread | Holds | Waits for |
|---|---|---|
| Ours, in `_LinPageLock`, called by the driver | VMM's memory lock | VWIN32's lock for reading program files |
| Another program, fetching a missing page in the normal way | VWIN32's lock for reading program files | VMM's memory lock |

`vcOpen` and `vcRegister` had the driver lock memory with `_LinPageLock`. If a page was not in memory, VMM fetched
it with its memory lock held, and took the second lock. The page fault handler takes the two in the opposite
order. If both happen at once, neither thread can go on, and soon nothing else can.

Windows was not dead: timer interrupts and events ran on, the worker slept, and the interrupt controller was
clean. The trial's DLL was large and new to memory, and other programs were still loading. Small programs, and
a Windows that has settled, hardly ever meet it. That is why our tests had passed.

It is not special to VMware, and could happen on a real PC. It was never seen on one.

## The fix

- The library touches every page first, so that Windows fetches it in the normal way and order.
- The driver locks one page at a time, and only if it is in memory. If not, it returns `ERROR_NOT_READY`, and the
  library touches the pages and asks again, up to ten times.
- A VxD gets the same answer and has to do the same (`driver.h`).

A page could still be taken away between the driver's look at it and its lock. That is a few instructions, right
after the page was used. The risk is not zero.

## Tested

- The same DLL with the fix, first use after a restart: 10 of 10 boots stayed alive. The probe's own log was kept
  for the last one only, and was complete.
- With the extra cores switched off, the old driver passed 5 of 5. This is not explained: the two locks have
  nothing to do with other cores. It may be timing.
- `VCTEST`, all tests: VMware (4,332 checks), QEMU (4,345), i5-4570 (4,345), Atom netbook (4,332).

## Ideas that were wrong

Each was tested, so that nobody has to do it again:

- Our own lock, or its "must complete" kind. The call hangs without it.
- A disk or timer interrupt lost while core 0's APIC is switched on for a moment. The interrupt controller was
  clean, and holding interrupts back did not help.
- The size of the module. It hung on the first page when they were locked one at a time.
- Touching the pages first seemed not to help, because the compiler had removed the reads. The library now does it
  in assembly.

## Not tested

- The Velocity9x trial itself with the fix.
- The first use after a restart on a real PC.
