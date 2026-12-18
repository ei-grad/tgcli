# Full code and design review cycle

Review one pinned revision of tgcli. Deliver a coverage ledger, a
requirement-to-implementation matrix, a ranked list of reproducible defects, and a separate assessment of the design.
Use [REVIEW.md](REVIEW.md) for acceptance rules and [CLAUDE.md](CLAUDE.md)
for invariants and test policy. This is a read-only review. Keep findings in
the review session. Do not edit the tree, publish reports, access personal
accounts or send Telegram requests as part of this cycle.

## Run order

1. Run `uv run scripts/review_plan.py` in a clean checkout of the pinned
   revision. Record the SHA, platforms and available evidence. Give everyone
   the same plan. Mark implemented, dormant and planned surfaces separately
   using [TODO.md](TODO.md) and actual registration and dispatch paths.
2. Start independent design, spec conformance and code assignments. Give
   each subagent a fresh context, the revision, its brief and assigned files, the
   common brief below and relevant spec sections. Keep historical findings
   out of the first pass. Return results to the lead as each scope finishes.
3. Give each cross-component reviewer the relevant requirement IDs and
   unresolved cases. Run the trace once its participants have reported.
   Give the trace reviewer the contracts and disputed transitions. Require
   an independent reading of the relevant call sites before sharing verdicts.
4. The lead reconciles evidence, checks prior reports against the pinned tree
   and returns unresolved claims to the original reviewer for targeted checks.

### Scheduling

One numbered row is one primary assignment. Run in waves to fit available
slots. Start 05, 06, 12 and 15 early because several traces depend on them.
Run 21 and 23 early enough to establish which generated sets can be verified.
Short assignments can run sequentially on a reused slot. Keep 21 and 22
independent until the raw trace.

The plan counts one read of tracked working files with `o200k_base`.
It reports generated files and raw/schema JSON separately. Budget additional
reads for callers, evidence, conformance and reasoning. Measure the first
wave and extrapolate using remaining size and requirement density.

Split large assignments by behavior when they cannot fit with their evidence.
Keep one reviewer responsible for reconciling the parts. For 01 split parsing
from execution, for 07 split request construction from response conversion,
for 08 separate login from logout and account selection, for 11 separate
search and pagination from direct reads, for 13 separate single sends from
forwarding, and for 18 separate ingress from storage. Partition large test
files by test case alongside the corresponding implementation. Record the
covered symbols or ranges so shared helpers and error paths have an owner.

## Design review

Use the D assignments from the plan for [DESIGN.md](DESIGN.md).
Read linked definitions as needed.

| Reader | Decision to examine |
|---|---|
| D1 | Can callers predict target selection, output, errors and compatibility across modes? Compare the public contract with the stated goals. |
| D2 | Can a caller predict what was authorized, what may have happened and when retry is safe? Compare raw, curated, destructive and session operations. |
| D3 | Can process, account and TDLib lifetimes satisfy ordering, resource bounds, recovery and portability requirements together? |

For each design concern give a concrete failure scenario or maintenance cost,
the conflicting constraints, a simpler alternative and its migration cost.
Look for duplicated policy, avoidable state and guarantees that depend on
unobservable remote outcomes. Distinguish contradictions, underspecification
and optional simplifications. A conforming implementation can expose a design
problem. Keep proposed contract changes separate under [spec changes](REVIEW.md#spec-changes).

## Spec conformance review

Give each S assignment to a separate reader working from DESIGN.md. Before
reading implementation reports, enumerate the obligations in document order.
Use the generated inclusive line ranges, including nested headings, tables
and examples. Follow actual calls across ownership boundaries.

| Reader | Contract | Initial code IDs |
|---|---|---|
| S01 | Goals, UX, command inventory and selectors | 01–05, 10, 24 |
| S02 | Raw API | 05–07, 21–23 |
| S03 | Saved Messages and reads | 10–11, 16 |
| S04 | Write admission, execution and recovery | 05–07, 12–16 |
| S05 | Streaming | 04–07, 17–18 |
| S06 | Device sessions | 08, 12, 15, 19–20 |
| S07 | Schema discovery | 01–02, 23, 26 |
| S08 | Curated commands | 10, 12–15, 19–20 |
| S09 | Downloads, registry and activation | 16, 23–24, 26 |
| S10 | Output, errors and exit codes | 01–02, 23 and emitting domains |
| S11 | Safety, architecture and TDLib | 03–08, 12–15, 21–22 |
| S12 | Configuration, processes, accounts and agent UX | 01–05, 08–09 |
| S13 | Build, testing, roadmap and open questions | 25–27 |

### Requirement matrix

1. Assign an ID such as `S04-001` to each independently falsifiable obligation.
   Record the pinned DESIGN.md section and line range, triggering conditions,
   expected outcome and exceptions. Split compound promises, negative cases
   and distinct table branches. Account for each source range with IDs,
   references to repeated obligations or a reason it contains no requirement.
   Follow normative references to schemas and policy tables. Keep rationale
   and unresolved proposals out of the requirement count.
2. Record applicability from TODO.md and the spec. Verify actual exposure
   through registration, dispatch and feature gates. Trace each applicable
   obligation to its enforcing symbol and file:line, including failure paths.
   For an absent path, list the entry points, aliases, generated mappings and
   searches checked. A missing test alone cannot establish missing behavior.
3. Record test evidence separately by test name, location and assertion.
   Distinguish executed, inspected only, absent and inapplicable tests. State
   simulated dependencies, platform limits and any required live evidence.
   Apply the project testing policy before calling a coverage gap a defect.
4. Assign one status per resolved row and link related finding and trace IDs.
   Leave insufficient evidence explicitly unresolved with the missing check.

| Status | Evidence required |
|---|---|
| `implemented` | The reachable implementation satisfies the obligation under the stated conditions. |
| `partial` | Evidence covers only some required behavior. Identify a concrete unmet case. |
| `missing` | An applicable obligation has no implementation after checking the relevant paths. |
| `planned` | A cited milestone or explicit deferral places the behavior outside the current target. Check any present obligation to keep it dormant separately. |
| `contradictory` | Reachable behavior conflicts with the contract, or binding clauses conflict. Cite both sides and route spec conflicts to the design reader. |

Reconcile the matrix with the code reports after the independent inventory.
For each range report unique obligations by status, unresolved rows and test
gaps. Preserve all requirement IDs when merging findings. Ask the relevant
code reviewer to challenge each suspected omission against alternate paths.

## Primary code assignments

Read assigned headers, implementations and tests together. Use the S table
to locate relevant spec ranges. Follow references to narrower contracts.

| ID | Review focus |
|---|---|
| 01 | Trace local vs daemon execution, flag precedence and rejected combinations. |
| 02 | Compare stdout, stderr, status, redaction and non-interactive confirmation. |
| 03 | Trace precedence, path confinement and secret lifetime through failures. |
| 04 | Check peer authority, framing, startup races, shutdown and lock ordering. |
| 05 | Identify the last gate before each effect and what survives disconnect. |
| 06 | Check ownership, late replies, callback lifetime and generation changes. |
| 07 | Check request construction, typed conversion, unsupported variants and test seam fidelity. |
| 08 | Check account binding, bootstrap, logout and invalidation on auth loss. |
| 09 | Follow remote success, local failure, restart and path identity. |
| 10 | Check ambiguous targets, access changes, readiness and invite secrecy. |
| 11 | Check search cleaning, cursor progress, ordering and partial responses. |
| 12 | Check tier, grant, confirmed plan identity and dry-run isolation. |
| 13 | Follow submission, vector correlation, ambiguous outcomes and retries. |
| 14 | Check collision domains, durable transitions, replay and reconciliation. |
| 15 | Check record acceptance, crash boundaries, corruption and version coexistence. |
| 16 | Check snapshot identity, symlinks, archive rule selection, publication, cleanup and cancellation. |
| 17 | Check bounded waits, ordering, count and exactly one terminal outcome. |
| 18 | Check overflow, generation boundaries, metadata readiness and persistence limits. |
| 19 | Check device semantics, user/bot capabilities, cache invalidation and scans. |
| 20 | Compare session revocation with other mutations, including recovery and audit differences. |
| 21 | Prove inventory coverage, tier monotonicity, validator binding, transfer and wipe. |
| 22 | Check v3 crash recovery, sensitive fields and activation order against 15 and 21. |
| 23 | Verify manifest bijections, strictness, runtime bytes and release parity. |
| 24 | Compare registry, generated assets, shell output and installed bytes. |
| 25 | Check dependency identity, platform selection, sanitizer coverage and test registration. |
| 26 | Trace tag to archive, checksums, licenses, package definitions and systemd readiness. |
| 27 | Check isolation, fixture provenance, cleanup and which real TDLib paths the assertions exercise. |

### Maintaining the plan

[review/scopes.toml](review/scopes.toml) maps files to primary reviewers.
`paths` matches repository paths, with `*` spanning slashes. `stems` matches
source and test basenames without `.cpp`, `.hpp`, `.inc` and the final
`_test`. Keep `support/` and `golden/` on those test stems. `tests` adds
test-only stems. Use explicit paths for exceptions.

Give each level-two heading and numbered level-three heading in DESIGN.md
a stable HTML ID immediately below it. Map it to one D and one S reader.
Subheadings inherit both assignments. Keep IDs when renumbering. Use local
Markdown links with explicit anchors for section references.

Run `uv run scripts/review_plan.py --check` after staging changes. CI checks
coverage, references and instruction sizes. A size warning calls for pruning
or a link to the authoritative source. The lead reviews instructions for
stale advice, contradictions, duplication and rules superseded by automation.
Include these findings in the same ledger as code findings.

### Generated and external inputs

- 21 compares the pinned TDLib inventory, policy, validator descriptors and
  generated native tables. Check every admitted variant and the full tier
  matrix in [safety review](REVIEW.md#safety-review). Record coverage of denied rows separately.
- 23 inventories every schema, including uncataloged persistence schemas.
  Compare generator inputs and outputs, catalog membership and embedded bytes.
  Domain reviewers check their success and error payloads against these schemas.
  Coordinate audit versions with 15 and 22.
- 24 traces the public registry through generated CMake, shell and embedded
  assets to the installed commands. Coordinate archive checks with 26.
- Use existing check modes or compare regenerated output in an isolated
  directory. Record the command, input revision, compared set and differences.
  Byte equality only establishes reproducibility. Review generator semantics
  and hand-authored inputs separately. Mark unavailable dependencies and
  unchecked sets explicitly. External dependency internals are in scope only
  where a tgcli guarantee relies on specific pinned behavior.

## Cross-component traces

Assign each row to a reviewer independent of the primary implementation
assessment where possible. Participants supply evidence. The trace reviewer
owns the end-to-end conclusion. Follow one successful path and the listed
failure boundaries through actual calls, including observable output and
durable state.

| Trace | Participants | Failure boundaries |
|---|---|---|
| Target and authority | D1, 01–05, 08–10, 12 | Alias or account changes after selection, malformed direct frames, stale confirmation, missing grant, secret in diagnostics |
| Write outcome | D2, 05–07, 12–16, 20 | Disconnect before submission, lost reply after submission, partial forward, crash between audit and deduplication, retry after restart |
| Account lifetime | D3, 03–09, 15, 19–20 | Auth loss during a request, removal interrupted after remote success, late callback after account replacement |
| Reads and streaming | D3, 04–07, 10–11, 17–18 | Cursor replay, metadata change, queue pressure, deadline and broken stdout during delivery |
| File publication | D2, 03–07, 09, 13, 16 | Archive rule reload, account removal during download, source substitution, destination race, cancellation at rename, cleanup failure after publication |
| Raw boundary | D2, 03, 05–07, 12, 15, 21–23 | Tier escalation, rejected nested input, native ownership transfer, unexpected response, audit crash and incompatible schema |
| Public contract and distribution | D1, 01–02, 11, 19–20, 23–27 | Dormant command exposed, wrong error mapping, mismatched packaged assets, platform-only behavior, missing integration evidence |

## Common subagent brief

Read the assigned files and follow calls beyond them where needed. Apply
the acceptance rules in [REVIEW.md](REVIEW.md). Check [scope](REVIEW.md#scope) when a
specific diff is under review. Trace authority, ownership, failure ordering
and externally visible results. For sensitive paths apply the adversarial
[safety checks](REVIEW.md#safety-review). Identify the requirement each test protects and whether its
assertions would catch the failure. Distinguish static reasoning, executed
tests, simulated dependencies and observed live behavior. Never infer a live
result from source or a scripted runtime.

Return the following in the session.

- **Coverage.** Revision, assignment, files or symbol ranges inspected,
  contract sections, commands and results, skipped paths and evidence gaps.
- **Findings.** One record per root cause with ID, impact, severity, confidence,
  rule or spec section, file and line, preconditions, minimal trigger, expected
  and observed or inferred behavior, and a focused closure check.
- **Handoffs.** Name the trace, caller, callee and precise unresolved assumption.
  Include negative evidence that narrows or disproves a suspected defect.

## Consolidation and completion

The lead keeps one ledger keyed by assignment and finding ID. Merge duplicates
by violated invariant and root cause while preserving distinct triggers.
Rank by impact and reachability. Prioritize unauthorized effects, secret
exposure and irreversible data loss. Keep unconfirmed risks separate from
demonstrated defects. Record counterevidence for dismissed claims.

Before closing, reconcile the S ranges against the entire pinned DESIGN.md.
Check for gaps, overlapping ownership and duplicate IDs. Status counts plus
unresolved rows must equal the unique obligation count. List deferred and
unresolved obligations separately from confirmed conformance.

Finish when each tracked path and design section has a recorded disposition,
each trace has a conclusion or explicit evidence gap, and each material finding
has a reproducible check or a named missing prerequisite. Report uncovered
platforms, unavailable runtime evidence and remaining uncertainty alongside
the results. Recheck only affected paths when resolving disagreements.
