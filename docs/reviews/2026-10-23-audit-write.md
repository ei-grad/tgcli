# Audit and write review dispositions

Scope: audit persistence, M1/M3 coexistence, write kernel, M3/M6 write command
admission, and protocol idempotency admission. No live Telegram mutations were
used. The root agent owns integrated build and test evidence.

| Finding | Disposition | Evidence and resolution |
| --- | --- | --- |
| 1 | Confirmed, fixed | Frame admission checked only `m3_operation_for_command`; it now also admits the existing M6 identity table's idempotent operations. Non-idempotent and read operations remain rejected. |
| 3 | Confirmed, fixed | M1 inspection consumed every record as logout-v1. It now uses the same strict v2 group validator as account inspection, rejects duplicate keys and cross-account records, and reads bounded chunks/records. Non-interleaved v1 logout groups can follow completed v2 writes. |
| 9 | Confirmed, fixed | Each append permit reminted holds even after prior cleanup. The kernel now releases only holds whose invocation is absent through no-follow descriptor checks and the existing cleanup/root-fsync receipt. Existing spool invocations stay pinned. Timeout/cancellation remains pre-intent interruption. |
| 10 | Confirmed, contract choice | `prior_invocation_seen` rescans prior bytes for every intent. DESIGN §4.5.6 explicitly requires this algorithm and forbids an unbounded identity set. No performance claim or unapproved algorithm change is made. |
| 24 | Partly confirmed, fixed coverage | M6 contact replay already had fake-boundary coverage, but it bypassed frame serialization. That existing case now round-trips the actual protocol request; protocol tests also exercise all M6 identities' declared key policy. |
| 25 | Confirmed, fixed | M3 delete/leave interpolated raw Telegram titles into prompts. Titles now use ASCII JSON quoting, including ESC, CR/LF, C1 controls, and Unicode control characters. Human challenge regression verifies escapes and no mutation after decline. |
| 28 | Confirmed, fixed | A cancelled request discarded even a confirmed dispatch result. Confirmed proof, outcome, and store completion now persist before suppressing delivery; genuinely unknown possible mutations remain recoverable. The prior regression expectation was corrected to the accepted durable-proof requirement. |
| 29 | Confirmed, bounded safety fix | Legacy rotation lacked pin authority. It now refuses eviction of a segment containing v2 records; shared account epochs prevent concurrent M1/M3 rotation/group mutation. Conservative refusal can still return `rotate_failed` when the oldest segment contains v2, even if its pins have expired. Fully pin-aware legacy eviction remains deferred. |
| 30 | Confirmed, fixed | Photo lookup fingerprint included filesystem identity and content digest. It now hashes normalized caller arguments, as DESIGN §4.9 requires. Changed file bytes at the same caller path replay the stored result without another mutation. Pass-one source admission and pass-two source validation remain intact. |
| 81 | Refuted as unconditional requirement | DESIGN §4.5 step 13 explicitly requires config-grant CAS when authority came from config. Request-sourced grants remain independent of the standing config grant. Later abbreviated wording does not override that detailed rule. |
| 82 | Confirmed, fixed | Pending entry `created_at` used the commit epoch's earlier sample. It is now sampled immediately at entry construction; observable stored timestamp coverage uses an advancing fake clock. |
| 83 | Confirmed, fixed | The legacy parser silently accepted duplicate JSON keys. Both inspectors now reject them through the shared strict parser. |
| 84 | Confirmed, fixed | Pre-intent hook exceptions returned a rejection with no terminal. They now yield structured `INTERNAL` with operation and `internal_error`; exception text stays private. Cancellation/deadline precedence remains intact. |
| 85 | Confirmed, fixed | M3 dispatch admission checked only Ready. Every M3 executor now compares client identity, generation, and auth sequence with its bound principal, including a second check after schedule reads. Fake-boundary coverage exercises send and the shared direct executor. |
| 86 | Confirmed, contract choice | The frozen audit terminal vocabulary has no distinct generic client-cancellation terminal. Existing no-dispatch cancellation records retain `DAEMON_SHUTDOWN` while delivery stays suppressed. Adding a cancellation audit code requires a contract decision. |
| 87 | Confirmed, fixed | The msg-delete catch-all outcome fabricated NOT_AUTHED with Ready. It now returns INTERNAL for unsupported dispatch outcome variants. Authorization-loss outcomes retain NOT_AUTHED. |
| 89 | Refuted | DESIGN §4 defines message IDs as nonzero signed int53. Existing reply-planning coverage deliberately accepts negative IDs. Positive-only parsing would narrow the frozen contract. |
| 90 | Deferred, maintenance | The duplicate FLOOD_WAIT parser is in `m6_commands.cpp`, outside this ownership. No externally incorrect parser result was reproduced by this slice. |
| 91 | Confirmed, fixed | Same pre-intent exception issue as 84; all affected hook catches and the outer pre-intent catch now emit redacted structured INTERNAL. |
| 92 | Confirmed, deferred | `PreparedM6Mutation::fingerprint_payload` is unused; actual fingerprint authority is lookup admission. Removing the field and its planning assignments is nonessential cleanup. |
| 101 | Delegated elsewhere | Raw confirmation timing/description belongs to the raw agent's owned handlers. |
| 134 | Confirmed UX, contract choice | M6 confirmations expose the full frozen resolved plan as JSON. This is verbose but preserves the exact target described in DESIGN §4.9. No replacement prompt format was specified. Raw wording belongs to the raw agent. |
| 141 | Architecture choice, no local change | Write-grant evaluation remains in each registered handler and the common write kernel; TD transport admission binds descriptors and auth. Moving grant proof into the TD API is a separate safety-interface redesign, not a local bug fix. |
| 142 | Confirmed, compatibility preserved | V1 accepts fractional UTC timestamps and second 60, while v2 requires whole supported Unix seconds. The strict v1 adapter remains authoritative for historical v1 records; v2 validation was not broadened. |
| 143 | Refuted as documentation conflict | DESIGN §4.9 says audit arguments use the same redacted forms as plans; the M6 argument projection strips common plan envelope fields accordingly. |
| 144 | Confirmed documentation shorthand | The §4.9.8 TIMEOUT row is abbreviated relative to code/schemas. The root owns DESIGN edits; code and frozen schemas remain unchanged. |
| 145 | Confirmed, deferred | Challenge hook timeout payloads include `not_created`, but the kernel substitutes authoritative pre-intent timeout details. No malformed delivered terminal was demonstrated; removing dead payloads is cleanup. |
| 146 | Confirmed extra read, deferred | Reaction planning fetches message properties to reject missing/invalid target responses although no capability field is used. Removing the read changes call/error precedence without a demonstrated correctness gain. |
| 170 | Partly confirmed, fixed pre-intent paths | Pre-intent swallowed exceptions now have structured terminals. Post-intent hook failures deliberately retain audit-fatal/no-terminal behavior; best-effort cleanup failures retain recoverable durable state. Secret-bearing exception strings are not printed. |
| 174 | Refuted as exact-byte requirement | DESIGN §6 contains a prompt example, not an exact prompt-byte contract. Target data and affirmative confirmation semantics remain unchanged; title escaping fixes the material prompt risk. |

## Independent review remediation

The keyed photo regression also exposed a production store transition that
accepted spool references only for `SavedAttach`. It now admits the existing
photo-spool operation policy, while preserving pending ownership and exact
plan/file/spool identity validation. The same end-to-end photo replay scenario
protects this requirement.

- IR-1: missing historical spool cleanup can time out or be cancelled during
  root fsync. The release API preserves interruption, and the kernel rechecks
  request interruption before mapping a durability failure. Focused coverage
  expires/cancels at `BeforeCleanupRootSync`.
- IR-2: M1 logout's private mutex did not serialize against M3's account
  mutex. Logout now shares the account epoch in production, with shared epoch
  before private operation lock and no nested acquisition inside a held
  operation. The permit spans legacy recovery and the entire real logout
  group. An unresolved crash-left v2 group blocks actual logout before any
  legacy intent; ordinary preflight does not run the general recovery engine.
  Fake-boundary composition covers concurrent send/logout and crash-left
  unknown sends, including final mixed-log validity.
  Shared-epoch deadline interruption also preserves fetch's existing
  `AUDIT_INCOMPLETE` recovery-deadline result; cancellation stays silent.

## Focused verification selectors

- `[proto][idempotency]`
- `[account-audit]`, especially `[logout][mixed]`, `[spool-hold][rotation]`, and
  `[spool-hold][interruption]`
- `[write-kernel]`, including clock, cancellation durability, and exception cases
- `[write-command]`, including `[principal][regression]`,
  `[confirmation][security]`, `[logout][concurrency]`, `[logout][crash]`,
  serialized M6 contact replay, and photo replay

Formatting and `git diff --check` were run on owned changes. Full candidate
build/test results are recorded by the root agent, not asserted here.

## Sanitizer runtime verification

The GCC ThreadSanitizer `unlock of an unlocked mutex` warning on contended
account/raw timed locks reproduced in a standalone `std::timed_mutex` probe
whose guard acquires and releases on the same worker thread. Under
`setarch x86_64 -R`, GCC 13's steady-clock probe exits 66 with that warning;
its otherwise-identical system-clock control exits 0 without diagnostics.
Local libstdc++ routes steady-clock timed locking through
`pthread_mutex_clocklock`, which the installed GCC TSan runtime does not
intercept. LLVM 18's runtime exports that interceptor, and the identical
steady-clock probe compiled with `clang++-18 -fsanitize=thread` exits 0 with
no diagnostics under the same launcher. This isolates the runtime
instrumentation gap; no production mutex changes or suppressions were made.

The concurrent send/logout fixture's separate 30-second teardown was an
unanswered initial authentication query after successful logout created a
replacement client generation. The test now supplies its initial
`WaitPhoneNumber` response, following the existing logout fixture pattern.
