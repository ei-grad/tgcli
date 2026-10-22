# Review remediation state

Objective: fix the authenticated read-only smoke failures and assess the
175 findings supplied in `2026-10-23-review-input.md`. Fix confirmed behavior,
safety and build defects; distinguish incorrect claims, existing intentional
contracts, externally unavailable evidence and product-policy proposals.

Baseline: `8411814468e7d58654032046833e5460ae300004`.
Workspace: `tgcli-worktrees/review-fixes`, branch
`fix/review-findings-20261023`.

Constraints: preserve manual CI selection; no external communications, PRs,
pushes, releases, secrets configuration, actual-account writes or destructive
account tests. Source edits stay in the task worktree. Test TDLib against the
existing authenticated pinned checkout and prebuilt prefix.

Acceptance:

- Complete warm-cache dialog pagination, unread listing and resolver scans.
- Successful nonempty per-chat search with TDLib's exclusive continuation.
- Bot chat info accepts TDLib's nullable biography.
- Requirement-grounded regression checks for confirmed review defects.
- A finding-by-finding disposition with evidence and explicit residual limits.
- Integrated build/check results and independent risk-oriented review.

Verification: installed baseline reproduced bot chat-info failure,
nonempty per-chat search `PAGINATION_INVALID/marker_not_advancing`, and warm
list truncation. No mutation requests were made. Configure for Debug with
Werror and pinned offline dependencies succeeded; all three builds passed.

| Check | Result |
| --- | --- |
| Debug full CTest | 1491/1491 passed, 195.39 s. |
| ASan/UBSan | Full run: 1491/1492 passed; only the heavy 100-item audit rescan exceeded the initial 180 s cap. Its focused rerun passed in 210.19 s with a 1200 s cap. All 1492 cases are covered without unexpected sanitizer diagnostics. |
| Clang 18 TSan full CTest, excluding `tdlib` | 1399/1399 passed, 380.84 s, 1200 s per-test cap. |
| Final portability/fixture checks | Fresh Debug build and 24 callback/allocation/logout checks passed. The same 24 passed on Clang TSan. The replacement-auth fixture also passed under ASan. |

The first Debug run passed 1478/1491 before batched remediation. All 13 failed
cases passed their focused rerun, followed by the complete successful Debug
run above. A later fixture-only correction answers the replacement generation's
initial auth query, eliminating a 30 s teardown wait without changing
production lifecycle behavior; it passed the final targeted Debug/ASan checks
and the complete Clang TSan run.

The original GCC 13 TSan run was not accepted. Its invalid-unlock reports were
reproduced outside tgcli with a valid same-thread `std::timed_mutex` acquisition
and release. That runtime lacks the `pthread_mutex_clocklock` interceptor used
by libstdc++'s steady-clock waits. The system-clock control passes, as does the
identical steady-clock probe with Clang 18 TSan. CI now selects Clang 18 only
for TSan. Production mutexes are unchanged.

Clang revealed a missing `libatomic` dependency. CMake now compile-links an
atomic probe without it first and adds it transitively only when needed;
GCC's probe passes bare, Clang's passes with `atomic`. The two allocator
interposition test targets use shared compiler-rt under Linux Clang TSan so
their global new/delete replacements link. No tests are omitted for this
compatibility correction, and production mutexes remain unchanged.

Mechanical evidence:

- `clang-format-18 --dry-run -Werror`: all 324 C++ sources/headers passed.
- Ruff check and format check: all 11 changed/new Python files passed.
- Runtime package-schema check: the candidate binary's catalogs and all 107
  schema files matched the staged package tree.
- Clang-tidy: all 65 changed C++ translation units were scanned; failed units
  received targeted fixes and passed their rechecks. The final two complexity
  warnings were closed by extracting batch loading without changing request
  order or the cached-prefix stopping conditions.

Debug, ASan/UBSan and TSan use the pinned TDLib
`a17f87c4cff7b90b278d12b91ba0614383aaee82` and the existing prebuilt prefix.
TDLib itself is uninstrumented. TSan excludes the `tdlib` label, matching the
repository's fake-boundary profile, and runs under `setarch x86_64 -R`.
Native macOS, complete release archives/musl builds and Telegram test-DC flows
were not executed. No claim of release readiness is made.

The supplied input is preserved byte-for-byte in
[review-input](2026-10-23-review-input.md). All finding IDs 1–175 have a recorded
disposition in the area ledgers:

- [Read paths and specification](2026-10-23-read-spec.md)
- [Audit and writes](2026-10-23-audit-write.md)
- [Client, daemon, authentication and files](2026-10-23-client-daemon.md)
- [Streams, raw and core](2026-10-23-stream-raw-core.md)
- [Build, release assets and documentation](2026-10-23-build-docs.md)
- [Independent review and targeted closure](2026-10-23-independent-review.md)

Confirmed fixes cover the original reads/search, M6 idempotency admission,
mixed audit serialization and validation, durable outcomes after cancellation,
spool pin cleanup and photo replay, stream throughput and terminal races,
secret ownership, protocol validation, filesystem edge cases, and release
asset verification. The independent review's material source findings are
closed; its execution checkpoint is separate from final verification here.

Not every report row is an implementation requirement. Residual limitations
include conservative v2-segment eviction refusal in legacy rotation, mandated
audit rescanning, bounded raw-log capacity, global-search ordering, blocking
terminal-prompt cancellation, and frozen schema/UX proposals. See the ledgers
for the evidence and exact boundary of each decision.

Delivery at commit time: spec-only commit `d3b2745` precedes this implementation
as explicitly authorized by the user. This reviewed tree is ready for local
integration. The session result records the subsequent integration and cleanup.
No external push, installed-binary replacement or real-account daemon restart
was part of this verification.
