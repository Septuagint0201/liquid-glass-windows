# Contributing

This project is pre-alpha and accepts changes through reviewed branches only.

## Architecture invariants

1. Keep symbol names, offsets, signatures, private layouts, hook code, and
   target-process/build logic under the relevant `mods/` directory.
2. Never guess an offset, pattern-scan a host, or continue after a required
   compatibility check fails.
3. Keep Core, Renderer, and shaders independent of Windhawk, MinHook, and
   Microsoft symbol resolution.
4. Hook callbacks publish bounded immutable snapshots and do not perform GPU or
   blocking work.
5. Never fake a live backdrop with wallpaper, screenshot, protected content, or
   stale frames.
6. Record any copied/adapted third-party code, exact revision, copyright,
   license, and distribution obligations in `docs/references.md` before use.
7. Never commit PDBs, symbol caches, captures, dumps, credentials, generated
   binaries, or machine-local configuration.

## Local checks

```powershell
cmake --preset dev
cmake --build --preset dev
ctest --preset dev

cmake --preset release
cmake --build --preset release
ctest --preset release
```

HLSL changes also require the `liquid_glass_shaders` target with
`LIQUID_GLASS_VALIDATE_SHADERS=ON` and a Windows SDK `fxc.exe`. The compiler is
auto-discovered from SDK roots or can be selected with
`LIQUID_GLASS_FXC_EXECUTABLE`. If it is unavailable, report `BLOCKED`; do not
claim shader validation.

Documentation changes require a relative-link check and conflict review. All
changes require boundary, secret, and `git diff --check` checks. Runtime changes
also require the evidence in [Validation](docs/validation.md), including exact
Windows/module/GPU/driver/symbol identity and safe disable/recovery.

Every check is recorded as `PASS`, `FAIL`, `NOT RUN`, or `BLOCKED`. Static checks
do not prove runtime behavior.

## Review, commit, and release policy

Review the complete repository after each first-version milestone, then perform
one unified validation/review after first-release scope is complete. Commits
must follow `AGENTS.md`, including the required GPG signing workflow.

Public pushes, merge requests, packages, Windhawk submissions, visibility
changes, and releases require an explicit request from the project's release authority and a passing
exact-artifact dual-use public-release review. A roadmap entry is not
authorization.
