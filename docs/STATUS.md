# What is verified and what is open

Status: open, last updated 2026-12-17

## Verified

Nothing. No VelocityCore code has been written or run.

## Known from other projects, not repeated by us

From reading their source and documents on 2026-12-17:

- Glidulator's `GLSMP.VXD` runs drawing code on other cores under Windows 98 on an
  i7-4770T and an i7-4790. GLQuake went from 15.4 to 38.8 fps on four cores.
- smp.vxd is reported working by its author and users on several Intel machines and
  one AMD machine. One user's QEMU guest found no extra cores.
- APEMU's source starts a core from DOS and keeps it under Windows 9x. Its zip has no
  Windows results. See the [review](decisions/2026-12-17-apemu-review.md).

## Open

| Question | Answered in |
|---|---|
| Do extra cores start in our QEMU and VMware guests? | Phase 0 |
| Can the driver be installed, updated and removed as a device on 98 SE? | Phase 0 |
| Does Safe Mode skip it? | Phase 0 |
| What does it cost to hand over a job, and to feed a core thread? | Hardware gate |
| Do sleeping cores slow core 0? | Hardware gate |
| Does it work on AMD? | Hardware gate |
| Is there a real gain in Velocity9x's software Direct3D? | Phase 4 |
| Is the Atom's hyperthread worth using? | Phase 5 |
