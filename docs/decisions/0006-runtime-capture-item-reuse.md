# ADR-0006: Runtime-local capture-item reuse

Status: owned-only candidate; end-to-end validation pending. Native/default
behavior is unchanged.

## Evidence and scope

The source-level A/B/B/A comparison repeats lower handle and private-byte
increments when one capture item is retained instead of requesting a new item
for each source. Both reuse runs still have positive late private-byte changes.
Dedicated source STA retirement and explicit WinRT device-wrapper Close do not
show a consistent benefit. Debug-disabled devices still reproduce residual
growth. Reusing a frame pool after closing its first session fails at the second
session creation in the bounded local compatibility probe.

These observations support testing item reuse in the actual Runtime. They do not
identify the owner of Windows or driver allocations, establish a permanent
memory bound, or justify retaining active capture sessions while disabled.

## Candidate decision

An explicitly enabled owned diagnostic build may select fresh requests or item
reuse before creating its Runtime. The selection is immutable during that
Runtime. Each Runtime owns at most one retained capture-item reference for each
of its two surface slots, on its owning UI thread. It validates the monitor,
geometry and item validity before reuse and fails closed when that identity is
no longer valid. Slots do not share item ownership.

Ordinary disable still closes sessions, pools, crop textures, graphs, swapchains
and output visuals, and restores background visibility and capture policy. A
cached item alone grants no active capture or output. Final Runtime stop first
retires all surfaces, then releases every cached item before releasing its device
lease and acknowledging cleanup. Declaration order provides an additional
destruction-order safeguard. DeviceBank retains only its existing bounded D3D
devices; it never owns capture items or host bindings.

This extends the per-Runtime lifetime policy described alongside ADR-0004. It
does not create a cache across diagnostics subscriptions, alter resident device
ownership, enable automatic native reconnect, or promote the candidate to native
hosts. Design and rendering optics are unchanged.

## Required evidence

Use the same diagnostic reader and DLL for both policies in fresh owned
processes. A six-cycle smoke precedes a 500-cycle pair. Each cycle uses one
existing Runtime and two output slots, verifies both genuinely accepted capture
frames and Presents, verifies restored fixture pixels, and checks disabled-state source/pool/session ownership is zero
with balanced surface opens and closes. State=disabled alone is insufficient
because cleanup may still be retrying.

Check real cleanup and unsubscribe acknowledgments, the held worker thread's
exit, member retirement, zero retained items and unchanged lifetime ABI. Observe
120 seconds after final retirement in full cases, recording the real time origin
and process counters. Keep the observer Channel alive to read actual frozen frame
counters throughout that interval. Restored pixels do not claim an active HLSL
pixel comparison, and worker retirement does not claim main-UI COM uninitialization.
Preserve failed runs and exact process identities. Memory
curves remain evidence to compare within each process; no arbitrary byte ceiling
or requirement to empty Windows/driver caches substitutes for ownership checks.

Candidate promotion requires review of these end-to-end results, default-build
regression and the relevant recovery cases. Native validation remains separate.
The old repeated-diagnostics-session growth is retained as an unresolved finding
on that distinct lifecycle, not erased by a successful same-Runtime test.
