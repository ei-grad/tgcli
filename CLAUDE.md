# tgcli

Daemon-first Telegram CLI in C++20 on TDLib.

- [DESIGN.md](DESIGN.md) defines behavior. [TODO.md](TODO.md) tracks
  implementation and release evidence. Check both before changing a surface.
- Apply [REVIEW.md](REVIEW.md) to changes, including the
  [contract change rules](REVIEW.md#spec-changes). Use
  [REVIEW_CYCLE.md](REVIEW_CYCLE.md) for whole-system reviews.
- When a change invalidates guidance, update its authoritative source in the
  same change. Remove obsolete rules, link to detailed contracts and prefer
  executable checks over repeated instructions. Run
  `uv run scripts/review_plan.py --check` after staging new files.

## Invariants

- stdout carries data only; progress, warnings, and diagnostics go to stderr.
- Preserve [output and exit codes](DESIGN.md#output), strict schema
  [discovery](DESIGN.md#schemas) and [catalog activation](DESIGN.md#assets).
  Apply both schema and runtime acceptance rules to marked audit records.
- The write gate is fail-closed and evaluated daemon-side. Every
  Telegram-side mutation passes through the single safety chokepoint with a
  statically declared descriptor (Read/AuthBootstrap/Write/Destructive); no
  handler bypasses it.
- AuthBootstrap is a separate grant-exempt descriptor, not a write bypass. It
  admits only the [auth allowlist](DESIGN.md#safety) for the current
  client generation, auth state/sequence and owner; every TDLib send crosses
  that same chokepoint.
- TDLib process-global logging is set to ERROR before client creation and is
  never raised to INFO; `-v` changes only tgcli-owned diagnostics. Authentication
  sentinels must be absent from stderr, active `tdlib.log` and rotated logs.
- All config mutations hold the cross-process config lock and compare the
  planned snapshot identity before mutation. Account removal journals intent,
  ordered checkpoints and outcome in global removals state outside the account
  roots it can delete, and never crosses a mount/device boundary.
- td_api.h appears only in daemon-side implementation translation units
  (core/ and individual command .cpp files) — never in public headers or
  client-side code (cli, output, prompts).
- No bespoke message store: tdlib's database is the cache. tgcli's own
  persistent state is limited to mixed-version `audit.log`, the separate
  hash-only raw recovery log `raw-audit-v3.jsonl`, the idempotency store,
  removal tombstones, the private crash-recoverable outbound attachment
  [spool](DESIGN.md#writes), config.toml (which `login` updates with app
  credentials), [download checkpoints](DESIGN.md#assets),
  and rotated logs. The spool is temporary send staging and
  never becomes a second Telegram message cache.
- Follow the [write protocol](DESIGN.md#writes) for account lock epochs,
  authoritative replay, audit recovery, durable replacement and spool lifetime.
  [Session operations](DESIGN.md#sessions) must perform no idempotency I/O.
- Raw idempotency keys are accepted only at the protocol boundary and are
  converted to the domain-separated hash before any persistence helper,
  filename, error or diagnostic. Store/audit APIs never accept the raw key.
- Real secrets (2FA password, DB encryption key, bot token) are never accepted
  via argv or environment and never written to disk by the tool. Bot login is
  `login --bot` and obtains its token only from `bot_token_cmd` or a no-echo
  challenge; legacy `--bot-token` is consumed only for redacted rejection.
- `raw` is the atomically activated selected-B parser, exhaustive pin policy,
  audit-v3 recovery, handler and catalog surface. It is stdin-only (`raw -`):
  argv JSON is always rejected. `--full` remains rejected throughout v1 and is
  post-1.0 only.
- Follow the [raw contract](DESIGN.md#raw) for pin and policy evidence,
  single conversion, typed preflight, fail-closed classification and recovery.
  Keep the same native request through classification, hashing and transfer.
- Raw request ownership ends at the pinned TDLib rvalue boundary. Physical
  stdin, AST/canonical staging and recursively reachable native request
  strings/bytes are wiped on every path while tgcli still owns them. The
  production transfer guard proves one move of the same Function and wipes it
  if TDLib does not consume the rvalue. After successful consumption tgcli
  retains no alias and makes no zeroization claim for TDLib allocator, queue or
  actor memory. Tests must distinguish this accepted residual from the strict
  recursive wipe retained for every tgcli-owned response exit.
- Raw request/response bodies, TD messages, credentials and curated preflight
  output never enter audit, errors, diagnostics or logs. Request staging is
  wiped on every pre-transfer terminal path; response staging is wiped on every
  tgcli-owned terminal path. Hash-only audit-v3 schemas,
  validator/scanner/recovery and no-resend crash cuts are installed before raw
  registration.
- Follow [download and command asset rules](DESIGN.md#assets) for exclusive
  publication, account isolation and generated files. Verify distribution
  against [packaging](docs/packaging.md) and [safety review](REVIEW.md#safety-review).

## Build & dev

- CMake ≥ 3.24 with presets; C++20; clang-format and clang-tidy clean.
- Dev loop uses a prebuilt tdlib (`-DTGCLI_SYSTEM_TDLIB=ON`) plus ccache —
  never rebuild tdlib from scratch per checkout. The prefix must be produced
  by `scripts/build-tdlib.sh` at the pinned revision (distro tdlib packages
  lack the JSON-conversion headers selected-B raw activation needs).
- Sanitizers must pass in CI: ASan/UBSan over the full suite; TSan over the
  fake-boundary unit/contract suite only (tdlib is uninstrumented —
  full-program TSan would need a TSan-built tdlib).

## Testing policy

Tests pin the external contract; they never mirror the implementation.

- **Contract tests are the default.** Drive a command through the real
  dispatch path (in-process `--no-daemon` mode) against the shared scripted
  fake of the td_api boundary, and assert only observables: the td_api
  requests actually emitted (as data), output JSON against docs/schemas/,
  exit code, stderr discipline. One high-fidelity fake, maintained in one
  place — no ad-hoc per-test mocks.
  Marked audit schemas have separate ordinary-schema, runtime-only and
  conjunction coverage. Ordinary-validator negatives cover every expressible
  failure. Runtime-only pairs cover only the exact marker taxonomy. Every
  runtime-accepted generated record also passes the ordinary schema, and no
  test or prose claims that C++ makes a schema-invalid instance valid.
- **Shared semantics are tested once, centrally.** Write gate, NOT_AUTHED,
  ambiguous resolver, timeout mapping, confirmation challenges live in one
  cross-command suite. A per-command test covers only that command's
  distinctive behavior: typically one happy path plus its specific
  edge/error cases.
- **Unit tests only where real logic lives**: resolver matching, safety-tier
  evaluation, frame codec, pagination cursors, idempotency replay. Never
  assert "handler called method X" via mock verification — a test that
  breaks on refactoring without a contract change is a bad test and should
  be deleted, which is a valid change on its own. Coverage percentage is not
  a goal.
- **Golden files** cover human renderers; regenerating them is a deliberate,
  reviewed act, not a reflex on failure.
- **E2E against the Telegram test DC** (`TGCLI_TEST_DC=1`) is a small
  curated suite proving the stack end-to-end; branch coverage belongs to
  contract tests. M0 is exempt because it has no auth. M1 establishes the
  harness, nightly job, and auth smoke; each M2–M6 gate adds a supported
  feature flow; M7 validates the complete accumulated suite. A required
  test-DC or Premium-only state that cannot be induced gets fake-boundary
  coverage and an explicit E2E skip reason. Every test-DC run publishes the
  exact sorted `test-results/tgcli-test-dc-skips.json` artifact, even when it
  is empty. The real-TD M1 sentinel runs concurrent `-v` authentication and
  scans stderr, the active TDLib log and every rotated log for each credential
  byte string. E2E is not a per-PR blocker
  because the service is external, rate-limited, and periodically wiped
  ([CI policy](REVIEW.md#ci)).
