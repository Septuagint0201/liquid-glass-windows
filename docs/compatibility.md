# Compatibility Policy

Compatibility is exact evidence, not a marketing-version range claim. A Mod is
supported only for combinations that passed its required gates.

## Windows support tiers

| Tier | Versions | Policy |
| --- | --- | --- |
| A - development baseline | Windows 11 Pro 23H2 build 22631.6060 x64 | Primary development and regression target at architecture freeze |
| B - supported | Windows 11 23H2 through 25H2 | Formal support only for tested exact combinations |
| C - historical | Windows 11 21H2 and 22H2 | Best effort; compatibility fixes are not guaranteed indefinitely |
| D - preview | Future or preview Windows versions | Unsupported until separately probed and validated |

Windows 10 is permanently out of scope. A version range never authorizes an
adapter on an untested module identity.

The Tier A value is the exact development build recorded on 2026-08-16. A later
cumulative update creates a new exact test identity; it does not rewrite or
inherit this evidence.

Home and Pro are the initial edition targets. Enterprise and Education may
work but are supported only when separately tested; edition-specific behavior
that cannot be reproduced is not guaranteed.

## Architecture and environment

x64 is the only first-release architecture. ARM64 packages are not shipped,
but the Core, Renderer, and shader build must be cross-compiled periodically so
that avoidable x64-only assumptions do not become architectural dependencies.
ARM64EC or injected ARM64 host behavior is not implied by a successful compile.

The first measured hardware baseline is:

- NVIDIA GeForce RTX 4080 Laptop GPU;
- 2560 x 1440 display, 48-240 Hz, normally one display;
- 125% DPI scaling; and
- dGPU-direct operation, with iGPU smoke/fallback checks where feasible.

An optional second display is part of focused validation. Multi-GPU rendering
is not supported. HDR and Remote Desktop are future completion areas and must
not inherit SDR/local-session support claims.

## Compatibility identity

Every result is keyed by:

- Windows edition, version, build, revision, and architecture;
- target executable and every relevant loaded-module file identity;
- Windhawk version and Mod version;
- symbol source, exact symbol result, and cache identity;
- GPU, driver, feature level, output, refresh rate, DPI, format, and HDR state;
- renderer mode, backdrop provider, material preset, quality profile, and
  `config_revision`; and
- conflict mode and accessibility state.

Package/host updates are compatibility changes even when the Windows build did
not change.

## Probe and activation transaction

1. Verify target process, architecture, and expected session.
2. Read actual module identities.
3. Resolve all required symbols through supported Windhawk/Microsoft tooling.
4. Validate adapter-owned fingerprints and non-destructive canaries.
5. Create the Renderer and validate required resources.
6. Install hooks as one rollback-capable transaction.
7. Enable the adapter only after a valid initial snapshot.

Symbol results are cached only against exact module identity. Official symbols
may be downloaded automatically during probe or explicit maintenance. An exact
verified cache may be used if the service is unavailable; a nearest build,
guessed offset, signature scan, or generic memory scan may not.

## Required adapter states

At minimum, an adapter exposes:

- `unknown`;
- `probing`;
- `supported`;
- `unsupported_build`;
- `symbols_unavailable`;
- `identity_mismatch`;
- `validation_failed`;
- `renderer_unavailable`;
- `hook_failed`; and
- `host_unavailable`.

Only `supported` can proceed to enablement. A failure disables only the affected
internal adapter.

## Unverified builds and overrides

An unrecognized build is shown as **Pending validation**. Experimental Override
can bypass only the absence of a completed build certification, after a second
confirmation that names the risk and the affected adapter.

It can never bypass missing symbols, an identity mismatch, a failed canary,
Renderer/resource creation failure, or hook transaction failure. Command-line
and settings-based activation must enforce the same rule. Unknown is not
supported, even when the user elects to run it.

## Conflict and fallback modes

- **Override:** request the full Liquid Glass path and accept conflicts with
  other customization software.
- **Compatible:** select native system material or conventional compatibility
  blur and avoid private/contended effect paths where possible.

Without a current real backdrop, the default is the native solid/system
material. Users may explicitly choose the visible **Compatibility Blur** quality
profile. Neither fallback is reported as passing LG-R1 through LG-R5.

## Surface limitations

The DWM package attempts feasible effects for third-party top-level windows; it
does not replace application-owned content. Electron, Chromium, and WinUI 3
top-level-window handling is future experimental scope. Window rules initially
match executable, AUMID, or package identity; optional user-selected title
matching may be added later, similar to capture-tool window selection.

The Shell Flyouts package covers the Windows keyboard-layout switcher, not IME
candidate windows or third-party input methods.

## Evidence

The validation matrix and exact runtime records are defined in
[Validation](validation.md). Insider or future builds always need their own
evidence and are never included by a broad "latest Windows" statement.
