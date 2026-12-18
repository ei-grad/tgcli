# Review Rules

A PR that satisfies every rule below is acceptable — merge it; no further
approval layers exist. A PR that violates any rule is returned with the rule
cited. These rules bind human and agent reviewers equally.

How to review: read the DESIGN.md sections the PR touches, then the diff,
then check the rules in order. Findings must cite a rule or a DESIGN.md
section — "I would have done it differently" is not a finding.

## 1. Scope

<a id="scope"></a>

- The PR does one coherent thing and maps to TODO.md item(s), a filed
  fix-task, or an agreed spec change. No drive-by refactors, reformatting of
  untouched code, or opportunistic features.
- The diff is reviewable as a unit. If it can't be understood in one sitting,
  it should have been split.

## 2. Spec conformance

- Check which instructions the diff invalidates. Remove obsolete guidance
  and update the owning contract or check. Keep one source per rule.
  Verify new files and sections have review assignments and investigate
  budget warnings before increasing any limit.

- Observable behavior matches DESIGN.md: command surface and flags, output
  contract and schemas, exit codes, safety tiers, protocol frames, selector
  semantics, config/env keys.
- Every user-visible behavior must be covered by [DESIGN.md](DESIGN.md).
  Resolve discrepancies in favor of the spec unless the
  [spec change rules](#spec-changes) permit a corresponding update.
- Verify the invariants in [CLAUDE.md](CLAUDE.md) across all affected paths.

## 3. Tests

- New behavior has contract coverage per the testing policy (CLAUDE.md):
  driven through the real dispatch path, asserting observables only.
- Bug fixes come with a test that fails without the fix.
- No mock-verification tests; no re-testing of centrally-tested shared
  semantics per command; no tests asserting implementation structure.
- Test deletions/weakenings are justified in the PR description in terms of
  the policy (redundant, implementation-mirroring). Weakening a test so CI
  passes is rejected.
- Golden-file regeneration is explained: what changed in the rendering and
  why that is intended.

## 4. Mechanical gate

<a id="ci"></a>

All required CI green: build matrix, unit + contract + golden tests,
clang-format, clang-tidy, sanitizers (ASan/UBSan; TSan over the
fake-boundary suite). A reviewer does not re-litigate what CI proves; a
reviewer also never waives a red required check.

Apply the test-DC policy in [CLAUDE.md](CLAUDE.md). At an applicable
milestone gate, a reproducible E2E regression blocks the milestone.
Rerun a documented infrastructure flake.

## 5. Code

- Matches surrounding idiom, naming, and structure; new dependencies require
  explicit justification in the PR description.
- Comments state non-obvious invariants only — no narration of edits, no
  dialog residue, no commented-out code.
- Error paths produce structured errors with the correct exit code; no
  swallowed tdlib errors; no `catch (...)`-and-continue without a stated
  invariant.
- No TODO/FIXME without a corresponding TODO.md entry or filed task.

## 6. Safety-sensitive changes

<a id="safety-review"></a>

A diff touching the safety chokepoint, write gate, confirmation flow, audit
log, idempotency store, auth FSM, or socket permissions gets an adversarial
pass: the reviewer actively tries to construct an input or sequence that
performs a Telegram-side write without a grant, a destructive action without
confirmation, or a secret reaching argv/disk/logs. Fail-closed behavior must
be demonstrated by tests, not argued in prose.

Always treat [raw](DESIGN.md#raw) as security-sensitive and audit-schema
changing. Check every pinned row, compiled validator, tier transition and
admitted variant. Verify the one-move/no-retained-alias TDLib boundary,
recursive wipe on all owned exits, canonical hash vectors, secret-chat
provenance, response typing, crash cuts and activation order. A dormant
deny decision supplies no evidence for later admission.

For [search](DESIGN.md#reads), check cleaner byte equality for queries and
untrusted offsets, plus pagination progress. For [downloads and command
assets](DESIGN.md#assets), check descriptor identity, symlinks, rename races,
cleanup precedence and registry-to-package equality on both platforms.
Check [release packaging](docs/packaging.md) for tag and source identity,
verified archive URLs and digests, and byte-identical foreground systemd
units with readiness notification and writable per-user XDG roots.

## 7. Changing the spec (DESIGN.md, docs/schemas/)

<a id="spec-changes"></a>

Two classes of spec change, with different processes:

- **Additive or clarifying** — a new command/flag following existing
  patterns, a new schema for a new command, documenting behavior the spec
  left unspecified, wording fixes. Before the M7 schema freeze, changes to
  existing docs/schemas/ fields are also additive-class; after the freeze
  they are contract-class. Allowed in the same PR as the
  implementation. The PR description must carry a `Spec delta:` section
  listing every DESIGN.md/schema change so it is reviewed as a spec change,
  not skimmed as prose.
- **Contract changes** — altering the exit-code table, changing or removing
  existing schema fields, changing frame-protocol or selector semantics, the
  safety model, or the meaning of existing config/env keys; bumping the
  pinned tdlib revision belongs here too (td_api churn can move the typed
  surface and curated schemas). Spec-first: a
  separate PR that changes only DESIGN.md (+ docs/schemas/) with the
  rationale and migration notes, reviewed and merged before any
  implementation PR. An implementation PR that silently alters a contract is
  rejected regardless of code quality.

After v1.0, contract changes additionally require a versioning decision
(major bump + documented migration); frozen schemas are append-only.

## 8. Automatic rejections

Any of the following ends the review immediately, whatever else the PR does
well:

- silent contract drift (behavior differs from DESIGN.md with no spec delta);
- a write path that bypasses the safety chokepoint;
- weakened or deleted tests without a policy-based justification;
- unexplained golden-file regeneration;
- secrets accepted via argv, or written to disk/logs;
- out-of-scope changes bundled with the reviewed change.
- raw JSON accepted from argv, a second raw parse/`from_json`, unknown fields
  accepted at a typed boundary, a caller-selected or lowered raw tier, an
  unknown/unclassified function fallback, a raw request/response body or TD
  message in audit/error/log output, name-only secret-chat proof, or raw
  handler/catalog activation before audit-v3 recovery;
- a raw native request alias retained after TDLib consumes the rvalue, an
  unconsumed production transfer that bypasses recursive request wiping, or a
  claim that tgcli zeroizes request memory already owned by uninstrumented
  TDLib;
- a raw policy claim without a pin-derived exact inventory bijection, positive
  principal evidence, concrete whole-function rationale, compiled callable
  resolution, or typed preflight extraction of every direct/nested chat
  selector; raw remains unreachable while independent policy acceptance is an
  activation blocker;
- a denied raw row with an inferred semantic category: denied rows use the
  exact pinned signature/inventory evidence and the single deliberate
  `denied_not_in_v1_allowlist` decision; indirect-result dialogs are denied
  whole;
- download publication that follows a symlink, overwrites an existing leaf,
  omits stable source revalidation/exclusive rename, or claims automatic
  cleanup of crash-orphaned named temps;
- completion bytes not derived from the canonical public registry, or a future
  registry row becoming invocable before its atomic handler activation; source,
  runtime, CMake-installed and unpacked Linux/macOS release bytes must be
  identical through the generated command-asset manifest.
- a release tag/version mismatch, a published package definition with the
  pretag all-zero checksum or an unchecked checksum, or a systemd unit that
  invokes tgcli through a shell or prevents access to required per-user XDG
  data/state.
