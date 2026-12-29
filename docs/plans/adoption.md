# Making VelocityCore useful to other people

Status: in progress. Recommended 18 Dec 2026, added at Michael's request; items 2, 3 and 10 are done, item 1 but for the netbook, and item 8 is started.

The driver works on two real machines and has a guide and an MIT licence. What stands between it and other
projects using it is below, most useful first. Each item says what done looks like. Items that touch other people
or projects need Michael's go-ahead, because the project rule is not to contact other authors or post unless he
asks.

Progress is tracked in the [roadmap](../../PLAN.md). The design is in [multi-core-driver.md](multi-core-driver.md).

## 1. A MinGW version of the library

**Built 29 Dec 2026** ([record](../decisions/2026-12-29-mingw-library.md)). `VCTEST` built with GCC passed in QEMU, on the i5-4570 and on
the HP t630, and `test_interface.c` builds with both. Still open: the netbook, which did not answer that day. The plan as it was:

Most maintained Windows 9x projects (mesa9x, DOSBox-X builds, RetroZilla, MPlayer builds) use MinGW, not Open
Watcom, so `velcore.lib` is out of their reach.

- Build the same `src/lib/velcore.c` with GCC into `libvelcore.a`, with the same numbers
  ([interface record](../decisions/2026-12-17-interface-version-1.md)). The inline assembly (`#pragma aux`) needs
  GCC equivalents.
- Its own registration of its code: GCC may also end one function in another's code, so register the whole
  library, as the Watcom one does.
- Done when: `VCTEST` built with MinGW passes on the netbook and the i5-4570, and `tests/host/test_interface.c`
  builds with both compilers.

## 2. Freeze interface version 1

**Done 29 Dec 2026:** frozen as 0.1.0 has it, with `vcWaitFor`, `vcOpenEx` and `vcThreadSpin` in it, and before the
re-test and the MinGW library ([record](../decisions/2026-12-29-interface-version-1-frozen.md)). The rest of this
item is the plan as it was.

People will not build on something marked "may change".

- After Velocity9x's re-test (see the [trial record](../decisions/2026-12-18-velocity9x-trial-findings.md)) and the
  MinGW library, decide with Michael whether `vcWaitFor`, `vcOpenEx` and `vcThreadSpin` stay in version 1 or make
  it 1.1.
- Keep the library and a `VCTEST` built that day, and run them against every later driver as a gate in `CLAUDE.md`.
- Done when: `velcore.h` no longer says "not frozen", and the old-build gate runs.

## 3. Small samples to copy from

**Done 29 Dec 2026:** `samples/blur.c`, `samples/mixer.c`, and `samples/drvjob.asm` with a program to load it.
`build.ps1` builds them and `scripts/run-samples.ps1` runs them in QEMU with the driver, then without it, and compares
what they make. In both cases the files are the same, byte for byte, also with the driver on the Atom netbook, and
without it on the i5-4570 and, for the two programs, on Windows 11. The sources are not in the zip for testers. What
was asked for:

Next to `samples/vcdemo.c`, each a single file that builds with the command in the
[integration guide](../integration.md):

- an image filter with `vcParallelFor`;
- a sound mixer fed through a core thread, with `vcWaitFor` and `vcThreadSpin`;
- a minimal VxD client, smaller than `tools/diag/vctestd.c`.

Done when: each builds in `build.ps1`, runs with and without the driver, and gives the same output both ways.

## 4. One well-known program made faster

A real, recognisable case does more than any benchmark. Candidates from the plan's survey: MPlayer (colour
conversion and scaling by rows), mesa9x (software OpenGL), DOSBox-X's scalers. Velocity9x's own software Direct3D
is the first, in Phase 4.

- Needs Michael's go-ahead before any contact with those projects.
- Done when: a patch, its output compared byte for byte with the original, and frame rates before and after on the
  i5-4570 and the netbook, in a decision record.

## 5. A results table from testers

People like to find their own processor in a list, and the hardware gate needs the data.

- Grow the panel's report into a table: processor, board, workers, `VCTEST` result, `VCDEMO` figures.
- Depends on the update check and [report button](../decisions/2026-12-29-send-report.md) of Phase 3, which are built, and a public release.
- Done when: a page lists every machine reported, with the build it ran.

## 6. More hardware

Open questions anyone deciding to install it will ask (see [STATUS](../STATUS.md)):

- AMD: the GX-420GI in an HP t630 [passed](../decisions/2026-12-29-hp-t630-first-amd.md), next the FX-6300;
- a processor with several cores and hyperthreads, such as the i3-540;
- a real sleep and resume;
- turbo: does a core that stays awake slow core 0 where turbo is in use?
- Each machine needs Michael's OK. Done when: each has a record.

## 7. Other versions of Windows

The README promises 98 SE first, then 98, Me and 95; only 98 SE has run. Much of the retro audience runs Me, or 98
with KernelEx.

- Done when: `VCTEST` passes on 98 FE, Me and 95 in a VM, and on 98 SE with KernelEx, each in a record, and the
  README says which are supported.

## 8. A public release

- Mirror the repository to a public host, signed downloads, and the panel's update check (Phase 3 and 6).
- *In part, 27 Dec 2026:* the repository and pre-release 0.1.0 are on [GitHub](https://github.com/michaeldale/velocitycore), at
  Michael's request, before KernelEx, AMD and sleep were tested. The zip has the driver and panel, not the library,
  and is not signed.
- *29 Dec 2026:* the panel's update check and the signing are [built](../decisions/2026-12-29-update-check.md). They are in
  use since 0.1.2, the first signed release.
- *29 Dec 2026:* `package-sdk.ps1` makes a zip with the libraries, headers, guide, samples and driver, for 0.1.3.
- Done when: a tagged release with the driver, panel, library, headers, guide, samples and licence can be
  downloaded and installed by someone outside.

## 9. Show it working

A short video or write-up: `VCDEMO` on the netbook and the i5-4570 with the panel open, the cores going from asleep
to busy. Needs Michael's go-ahead, since it is posting about the project.

## 10. The rest of the speed review

**Done 29 Dec 2026** for the first point, which helps much on the i5-4570. The second made no difference and was not kept,
and the third is not worth its risk so far. See item 2 of the [w9xSMP review plan](w9xsmp-review-improvements.md). What
was asked for:

From the [Glidulator review](../decisions/2026-12-18-glidulator-performance-review.md), no interface change needed:

- `vcParallelFor` takes indexes in runs, not one locked add each;
- each core thread's record on its own cache line;
- later, no TLB flush on a core thread's wake unless its page tables changed.

How, and in what order: item 2 of the [w9xSMP review plan](w9xsmp-review-improvements.md).

Done when: each is measured on the i5-4570 against the build before it, and kept only if it helps.
