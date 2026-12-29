# VelocityCore is licensed under MIT

Status: accepted
Date: 2026-12-18

## Context

The licence was left open on 17 Dec 2026 ([ground-up build](2026-12-17-ground-up-build.md)), to be settled before
the first public release. The code was written from the ground up so that every option stayed open. The plan named
what the choice had to allow: programs under any licence link `velcore.lib` into themselves, Velocity9x bundles the
driver, and GPL programs such as mesa9x could use it.

## Decision

**MIT (Michael, 18 Dec 2026).** `LICENSE` in the repository root, copyright Michael Dale. The tester package carries
it as `LICENSE.TXT`.

## Consequences

- Any program or driver may link the library and ship the driver, open or closed, if the notice goes with it. GPL
  programs can use it too: MIT code can be combined with GPL code.
- **No GPL code may come in.** Glidulator, Linux, APEMU's GPL parts and KernelEx stay for reading only, as before.
  The rule against copying from smp.vxd (MIT) also stays, because Michael set it; it is no longer forced by the
  licence. *Added 29 Dec 2026:* code that Michael alone wrote for Velocity9x (GPL 3) can come in when he releases it
  here under MIT, as he did for the [update code](2026-12-29-update-check.md).
- The integration guide no longer asks people to check before shipping.
