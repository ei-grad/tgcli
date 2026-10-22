# Independent integrated review

Baseline: `8411814468e7d58654032046833e5460ae300004`.

Scope: one integrated risk-oriented source review against CLAUDE.md, REVIEW.md,
the affected DESIGN.md contracts and the supplied external review. Targeted
follow-ups covered recorded findings and the keyed photo-spool transition.
This was not a mechanical re-verification of every external editorial claim.

## Findings and closure ledger

| Finding | Severity | Evidence and protected invariant | Closure evidence | State |
| --- | --- | --- | --- | --- |
| IR-1: historical spool cleanup lost interruption | Medium | `AccountAuditAppendPermit::release_absent_spool_holds` converted cleanup timeout/cancellation to `SyncFailed`; `WriteKernel` then emitted `AUDIT_UNAVAILABLE` before current intent. Pre-intent interruption must preserve timeout precedence and suppress cancelled terminals. | `account_audit.cpp` preserves `AccountAuditFailure.interruption`; `write_kernel.cpp` checks `post_hook_interruption` immediately after hold release and retains the Interrupted classification. `cleaned historical spool release preserves deadline and cancellation` exercises both causes at `BeforeCleanupRootSync`. | Source closed. |
| IR-2: logout could interleave an active v2 group | High | M1 logout's private operation permit did not share the foundation epoch. While an M3 send awaited its response after durable dispatch, logout could append v1 records and dispatch `logOut` inside that v2 group. Subsequent scans rejected the contradictory log. Audit groups must remain contiguous. | Production `daemon_run.cpp` supplies the existing foundation coordinator to `LogoutCoordinator`. Its operation permit acquires the shared epoch before the private permit and retains it through recovery and logout. A crash-open v2 group blocks new logout intent. `logout waits for an active write before appending a legacy group` checks serialization and final clean mixed audit; `logout refuses a crash-left account write before any legacy intent` checks refusal without v1 records or logout dispatch. | Source closed. |
| IR-2 follow-up: queued fetch deadline misclassified | Medium | Shared-epoch Deadline failure passed through `request_active`, which deliberately exempts fetch deadlines, and became `AUDIT_UNAVAILABLE/open_failed`. DESIGN's prior logout-recovery timeout remains `AUDIT_INCOMPLETE`. | Admission now preserves interruption: cancellation is silent, ordinary deadlines retain `TIMEOUT`, and fetch uses `report_recovery_deadline` with a protected durable snapshot. `fetch queued behind a write epoch preserves logout recovery deadline semantics` holds the epoch and checks exactly one `AUDIT_INCOMPLETE` terminal with no logout dispatch. | Source closed. |

The later focused `IdempotencyStore::apply_spool_transition` correction is
consistent with the existing photo-spool policy. Only `ChatSetPhoto` joins
`SavedAttach`; pending state, invocation ownership, spool validity, exact
plan-file equality, incumbent equality and full entry validation remain
enforced. The keyed photo regression covers dispatch, cleanup and stored replay
after source replacement without another mutation. No blocker found in this
transition or its directly affected dependencies.

## Reviewed risks and limits

The integrated pass examined mixed audit scanning/rotation/pins/holds,
cancellation proof persistence, principal revalidation, raw admission deadlines,
receive-failure revocation, stream draining and exception boundaries, search
marker/cursor progress, complete cached-prefix scans, filesystem changes and
release provenance/package verification. No additional grant or destructive
confirmation bypass was identified in those reviewed changes.

The source-backed search marker correction permits equality with the last
returned message while preserving strict progress against the input marker.
The user explicitly approved the local spec-first correction; that earlier
process concern is resolved. Conservative legacy rotation refusal remains an
explicit limitation rather than a claim of complete pin-aware eviction.

An initial reviewer claim that the pinned generated authentication constructors
took strings by value was withdrawn after inspecting their `const&` signatures.
The separate nested EmailCode pre-wrapper ownership gap received a guard.
Neither this review nor the implementation claims wiping TDLib-owned memory.

## Execution checkpoint

The coordinating agent reported a successful whole Debug build with warnings
treated as errors. The first complete CTest run passed 1,478 of 1,491 cases;
after batched corrections, all 13 previously failing cases passed their focused
rerun. The subsequent complete Debug run passed 1,491/1,491 in 195 seconds.
All 65 changed C++ translation units completed clang-tidy scanning, with
targeted fixes passing their rechecks. These are central execution results,
not tests independently rerun by the reviewer.

The first GCC 13 TSan run reported ten invalid-unlock diagnostics and three
180-second heavy-test timeouts. The coordinator reproduced the unlock report
in an isolated, same-thread RAII `std::timed_mutex` steady-clock probe. Its
system-clock control and the identical Clang 18 TSan probe passed. Runtime
inspection identified the missing GCC `pthread_mutex_clocklock` interceptor;
the Clang runtime contains it. This evidence supports changing the TSan
verification runtime without changing production mutex behavior or adding
suppressions.

A bounded follow-up reviewed CI's TSan-only Clang 18/compiler-rt installation
and compiler selection. Debug, ASan and macOS compiler selection and manual
`workflow_dispatch` remain unchanged. The test-only
`settle_logout_bootstrap` helper answers the replacement generation's initial
authentication query after successful logout, matching the existing logout
fixture pattern. It preserves the concurrent-write assertions and final clean
audit check. No source blocker was found in these follow-up hunks.

A subsequent bounded build review checked `cmake/AtomicDependency.cmake`
and the allocator-probe runtime helper in `tests/CMakeLists.txt`. The atomic
probe compile-links representative C++20 integer, pointer and enum atomics,
retries with `libatomic` only when needed, and propagates that dependency
through `tgcli_common`. The two allocator-interposition test targets remain
registered. Only those targets use `-shared-libsan` plus a compiler-reported
build RPATH under Linux Clang TSan; the main executable and unit-test target
retain their normal runtime linkage. No code blocker was found in these
hunks. The stale README statement implying that the allocation probe was
omitted under TSan was corrected; README and the build ledger now describe
the reviewed runtime boundary and preserve both probes.

The replacement full Clang TSan run and the final ASan/UBSan result remain
pending. The initial ASan/UBSan run completed with 1,491 passing cases and one
180-second heavy-test timeout; that case's longer-budget rerun is pending.
No clean sanitizer-suite verdict is asserted here. Native macOS, complete
release archives and live test-DC evidence are not established by this source
review. No real-account mutation, daemon restart or external communication was
performed by the reviewer. The coordinating agent owns subsequent execution
updates in [the integration record](2026-10-23-slice-state.md).

Verdict: the recorded source findings are closed, including the targeted
follow-ups. No remaining source blocker was found within the reviewed scope.
Final integration acceptance depends on the central verification record; this
document does not waive required checks or assert release readiness.
