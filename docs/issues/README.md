# Issue records

A dated record of a fault that was seen, and its investigation. Add to a record as
the work moves; do not rewrite it. Move its line from Open to Closed when it is
settled.

Start a record like this:

```
# <What goes wrong, in one line>

Status: open
Filed: YYYY-MM-DD. Found in: <version and build ID>, <VM or machine>.

## What happened
## What is known
## What is not known
## Next step
```

## Open

- [2026-12-19 3DMark03 stops at "Timer hardware not found" when Windows has no 1 ms timer periods
  left](2026-12-19-3dmark03-timer-hardware-not-found.md). Also on the i5-4570: the multimedia timer
  not answering from boot after the agent's reset with VelocityCore installed, cause not known.
- [2026-12-17 A shutdown with a core in use once stopped at the
  desktop](2026-12-17-shutdown-stopped-at-desktop.md)

## Closed

- [2026-12-17 Windows can lock up when a program opens VelocityCore while others are
  loading](2026-12-17-first-use-deadlock.md)
