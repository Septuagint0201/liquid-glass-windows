# Liquid Glass Start & Search

Second integration package, covering the Start Menu and Search. Each distinct
host or private ABI is an internal adapter so a Search failure does not disable
Start.

Package and executable updates are compatibility changes even if the Windows
build is unchanged. Each adapter probes exact modules and symbols, validates
canaries, creates its Renderer, then installs hooks transactionally. Host restart
must detach and recreate surfaces without stale visuals.

The first-release gate is LG-R1 through LG-R5 plus a 2-hour soak and 100
open/close cycles. No functional adapter exists yet. The current plan (2026-11-20), built on the
XAML-diagnostics runtime of the taskbar, is
docs/m3-start-and-search-plan-2026-11-20.md (development notes, not published).
