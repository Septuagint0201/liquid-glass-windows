# ADR-0003: one owner per XAML diagnostics connection

Date: 2026-09-30. Status: accepted and validated in the owned controller;
persistent native activation remains disabled.

## Evidence and problem

The owned arbitration control (development notes, not published) shows
that another Initialize on the tested XAML image displaces the first consumer
before Advise. Unadvise does not bring it back; stale Unadvise can also stop
the new consumer. Prior native glass tests preserved appearance and input, but
do not establish persistent subscription coexistence.

## Decision

Use one admitted diagnostics owner for the host lifetime. Share discovery and
lifecycle events internally between our adapters, with generation identifiers
for roots and commands. Rendering toggles release/recreate only our render and
background leases; they do not reconnect or unsubscribe a sibling. The owner
alone may unsubscribe during confirmed shutdown. A failed or uncertain shutdown
blocks reattachment until its state is resolved. The bounded launcher now
serializes its own sessions and retains an uncertainty marker on failure.

Known third-party diagnostic consumers block persistent activation. A user
preference for replacing a visual effect is not consent to invalidate its
diagnostic connection, nor evidence that it can be restored. The existing
bounded experimental override is not a product coexistence route. Absence of
known consumer modules alone is not a proof of exclusivity.

Do not try to repair this by repeatedly reconnecting, calling Unadvise on a
displaced service, guessing its callback pointer, or patching third-party code.
A cooperative shared owner or independently validated attachment mechanism may
be investigated later; neither currently exists in this project. Public APIs
alone do not provide a tested way here to preserve an unknown existing owner.

## Next acceptance

The owned controller gate (development notes, not published) now
passes real-GPU enable/disable 50/50, root recreation 3/3, stale commands,
capture-fault isolation, delayed cleanup and single-subscription shutdown.
Replacement discovery survives delayed retirement without allowing early
activation. These results close the bounded prototype's controller gate.

Before persistent native activation: consumer admission and owner lifetime,
settings, host lifecycle, device recovery and native shutdown acceptance.
Keep exact host gates, off-by-default capture policy, original design and the
Core/mod separation. Native coexistence, lifecycle, performance and soak remain
separate unpassed gates. No persistent installation or public distribution is
authorized by this decision.
