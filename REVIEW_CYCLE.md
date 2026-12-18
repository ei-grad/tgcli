# Full code and design review cycle

Review one pinned revision of tgcli. Deliver a coverage ledger, a
requirement-to-implementation matrix,
a ranked list of reproducible defects, and a separate assessment of the design.
Use [REVIEW.md](REVIEW.md) for acceptance rules and [CLAUDE.md](CLAUDE.md)
for invariants and test policy. This is a read-only review. Keep findings in
the review session. Do not edit the tree, publish reports, access personal
accounts or send Telegram requests as part of this cycle.

## Run order

1. The lead records the SHA, local differences, target platforms and available
   evidence. Use the same tree for every assignment. Expand the two path tables against
   `git ls-files` at that SHA. Assign every missing or duplicate match before
   starting. Mark implemented, dormant and planned surfaces separately using
   [TODO.md](TODO.md) and actual registration and dispatch paths.
2. Start independent design, spec conformance and code assignments. Give
   each subagent a fresh context, the revision, its row and extra paths, the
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

The **k** column estimates thousands of input tokens for one read of the
owned files, rounded using `o200k_base` at `ec9154e`. It includes the second
table but excludes `*.generated.*` and JSON under `docs/raw/` and
`docs/schemas/`. Budget separately for those checks, design excerpts,
callers, repeated reads and reasoning. The design alone is about 123k tokens.
The baseline estimate excluding the separate conformance pass is 5–8M input
and 0.3–0.6M output tokens, excluding hidden reasoning. For conformance,
budget another full spec read plus evidence lookup and matrix output.
Measure those costs on the first completed ranges and extrapolate using
remaining spec size and requirement density.

Split large assignments by behavior when they cannot fit with their evidence.
Keep one reviewer responsible for reconciling the parts. For 01 split parsing
from execution, for 07 split request construction from response conversion,
for 08 separate login from logout and account selection, for 11 separate
search and pagination from direct reads, for 13 separate single sends from
forwarding, and for 18 separate ingress from storage. Partition large test
files by test case alongside the corresponding implementation. Record the
covered symbols or ranges so shared helpers and error paths have an owner.

## Design review

Assign three independent readers of [DESIGN.md](DESIGN.md). Each owns the
listed sections and reads linked definitions as needed.

| Reader | Sections | Decision to examine |
|---|---|---|
| D1 | §§1–3, §4 introduction, §§4.1, 4.3–4.4, 4.8, 4.10, 5, 12 | Can callers predict target selection, output, errors and compatibility across modes? Compare the public contract with the stated goals. |
| D2 | §§4.2, 4.5, 4.7, 4.9, 6 | Can a caller predict what was authorized, what may have happened and when retry is safe? Compare raw, curated, destructive and session operations. |
| D3 | §§4.6, 7–11, 13–15 | Can process, account and TDLib lifetimes satisfy ordering, resource bounds, recovery and portability requirements together? |

For each design concern give a concrete failure scenario or maintenance cost,
the conflicting constraints, a simpler alternative and its migration cost.
Look for duplicated policy, avoidable state and guarantees that depend on
unobservable remote outcomes. Distinguish contradictions, underspecification
and optional simplifications. A conforming implementation can expose a design
problem. Keep proposed contract changes separate under REVIEW §7.

## Spec conformance review

Give each S assignment to a separate reader working from DESIGN.md. Before
reading implementation reports, enumerate the obligations in document order.
The start heading is inclusive and the next row's heading is exclusive.
Include all nested headings, tables, examples and text between headings.
The last row runs through the end of the document. Code IDs are starting
points for tracing evidence. Follow the actual path across ownership boundaries.

| Reader | Start | Contract | Code IDs |
|---|---|---|---|
| S01 | Start of file | Goals, UX, command inventory and selectors | 01–05, 10, 24 |
| S02 | §4.2 | Raw API | 05–07, 21–23 |
| S03 | §4.3 | Saved Messages and reads | 10–11, 16 |
| S04 | §4.5 | Write admission, execution and recovery | 05–07, 12–16 |
| S05 | §4.6 | Streaming | 04–07, 17–18 |
| S06 | §4.7 | Device sessions | 08, 12, 15, 19–20 |
| S07 | §4.8 | Schema discovery | 01–02, 23, 26 |
| S08 | §4.9 | Curated commands | 10, 12–15, 19–20 |
| S09 | §4.10 | Downloads, registry and activation | 16, 23–24, 26 |
| S10 | §5 | Output, errors and exit codes | 01–02, 23 and emitting domains |
| S11 | §6 | Safety, architecture and TDLib | 03–08, 12–15, 21–22 |
| S12 | §9 | Configuration, processes, accounts and agent UX | 01–05, 08–09 |
| S13 | §13 | Build, testing, roadmap and open questions | 25–27 |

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

Match basenames under `src/` and `tests/` after removing the final
`.cpp`, `.hpp` or `.inc` and a trailing `_test` before that extension.
Keep the `support/` or `golden/` prefix for files there. Source stems also
select matching tests. The extra test column adds unmatched test stems.
Space-separated patterns use shell wildcards. Read headers, implementations
and tests together. Section numbers refer to DESIGN.md unless marked REVIEW.

| ID | Scope | k | Source and matching tests | Extra tests | Review focus |
|---|---|---:|---|---|---|
| 01 | CLI grammar, routing and process entry | 122 | `main client control_stop routing surface_safety` | `cli` | §§3–4, 10. Trace local vs daemon execution, flag precedence and rejected combinations. |
| 02 | Presentation and prompts | 27 | `prompt render exit_codes utf8` | `golden/*` | §§3, 5–6. Compare stdout, stderr, status, redaction and non-interactive confirmation. |
| 03 | Configuration and secret handling | 54 | `config config_test_support config_runtime paths secret_hook secret_hook_test_support secure_wipe` | – | §§9, 11. Trace precedence, path confinement and secret lifetime through failures. |
| 04 | Transport and process ownership | 83 | `daemon_lock net_compat daemon_run server activity_tracker frame frame_io frame_budget operation` | `lock_order` | §§7, 10–11. Check peer authority, framing, startup races, shutdown and lock ordering. |
| 05 | Admission and request lifetime | 47 | `commands context dispatch request_session request_observer cancellation deadline rate_limit shared_publication` | `cancellation_allocation` | §§6–7, 10. Identify the last gate before each effect and what survives disconnect. |
| 06 | TDLib client and callbacks | 51 | `td_client query_registry request_lifecycle update_bus td_log` | `td_logging stream_td_client support/td_client_test_access` | §§7–8. Check ownership, late replies, callback lifetime and generation changes. |
| 07 | Native adapter | 160 | `td_runtime td_runtime_test_adapter td_direct m6_td` | `td_runtime_conversion *_td_runtime_conversion *_td_runtime support/scripted_td_runtime` | §8. Check request construction, typed conversion, unsupported variants and test seam fidelity. |
| 08 | Authentication and accounts | 117 | `auth_bootstrap td_authorization login_commands logout_commands logout_audit account_commands` | `account_cli` | §§6, 8–11. Check account binding, bootstrap, logout and invalidation on auth loss. |
| 09 | Account removal | 59 | `account_removal account_removal_remote removal_filesystem removal_journal removal_planner removal_recovery` | – | §§6, 9–11. Follow remote success, local failure, restart and path identity. |
| 10 | Selectors and identity | 54 | `chat_identity local_selector resolver ready_read invite_link invite_redaction` | `resolver_consumer user_resolver` | §§4.1, 4.4. Check ambiguous targets, access changes, readiness and invite secrecy. |
| 11 | Read paths | 113 | `chat_summary chats_commands message_commands message_summary read_commands read_domain m2_read_commands m2_read_domain fetch_commands fetch_domain` | `message_recovery` | §§4.4, 5. Check search cleaning, cursor progress, ordering and partial responses. |
| 12 | Write admission and plans | 71 | `destructive_contract destructive_plan write_contract write_domain write_operation write_kernel` | `m3_foundation` | §§4.5, 6. Check tier, grant, confirmed plan identity and dry-run isolation. |
| 13 | Write execution | 143 | `write_commands direct_rpc single_send forward` | – | §4.5.9–11. Follow submission, vector correlation, ambiguous outcomes and retries. |
| 14 | Deduplication and recovery | 79 | `canonical_json sha256 request_fingerprint idempotency_store idempotency_reconciliation` | `hash_canonical` | §4.5.7–8. Check collision domains, durable transitions, replay and reconciliation. |
| 15 | Audit persistence | 99 | `account_audit account_audit_limits` | – | §§4.5.6, 4.7.6, 4.9.7. Check record acceptance, crash boundaries, corruption and version coexistence. |
| 16 | File transfer and Saved Messages | 92 | `auto_download file_spool saved_commands download_commands download_domain download_filesystem` | – | §§4.3, 4.5.12, 4.10.1. Check snapshot identity, symlinks, archive rule selection, publication, cleanup and cancellation. |
| 17 | Stream delivery | 69 | `stream_commands stream_coordinator stream_service stream_subscription stream_wait_scanner` | `stream_schema` | §4.6. Check bounded waits, ordering, count and exactly one terminal outcome. |
| 18 | Stream state and ingress | 127 | `stream_ingress stream_limits stream_metadata stream_model stream_storage` | `stream_callback_safety support/stream_callback_safety_apple_interpose` | §4.6. Check overflow, generation boundaries, metadata readiness and persistence limits. |
| 19 | Device sessions and curated reads | 57 | `m6_commands m6_domain m6_model m6_topic_scan m6_capability` | `session_schema m6_foundation m6_schema m6_td_boundary` | §§4.7, 4.9. Check device semantics, user/bot capabilities, cache invalidation and scans. |
| 20 | Curated mutations | 42 | `m6_write_commands m6_write_policy m6_audit_contract` | – | §§4.7, 4.9. Compare session revocation with other mutations, including recovery and audit differences. |
| 21 | Raw requests and policy | 53 | `raw_commands raw_contract raw_td_*` | `raw_native_contract` | §4.2 and REVIEW §6. Prove inventory coverage, tier monotonicity, validator binding, transfer and wipe. |
| 22 | Raw audit | 11 | `raw_audit_contract raw_audit_log` | – | §§4.2, 6. Check v3 crash recovery, sensitive fields and activation order against 15 and 21. |
| 23 | Schema discovery | 85 | `schema_catalog schema_command` | `schema schema_cli schema_matcher m7_foundation_schema` | §§4.8, 4.10.3, 5. Verify manifest bijections, strictness, runtime bytes and release parity. |
| 24 | Command assets | 30 | `completion_assets completion_assets.generated` | – | §4.10.2. Compare registry, generated assets, shell output and installed bytes. |
| 25 | Build and CI | 46 | – | – | §13. Check dependency identity, platform selection, sanitizer coverage and test registration. |
| 26 | Release and packaging | 97 | – | – | §13 and REVIEW §6. Trace tag to archive, checksums, licenses, package definitions and systemd readiness. |
| 27 | TestDC | 36 | – | – | §§4, 13. Check isolation, fixture provenance, cleanup and which real TDLib paths the assertions exercise. |

### Additional paths

Match repository-relative paths. Here `*` also spans directory separators.
These assignments include non-C++ tests, generators and build inputs.

| Owner | Paths |
|---|---|
| 18 | `tests/verify_stream_callback_safety_platform.cmake tests/test_tdlib_stream_source_contract.py scripts/verify_tdlib_stream_source_contract.py release/tdlib-stream-source-contract.json` |
| 19 | `scripts/verify_tdlib_session_source_contract.py release/tdlib-session-source-contract.json` |
| 21 | `docs/raw/* scripts/generate_raw_policy.py tests/test_raw_policy.py` |
| 23 | `docs/schemas/* scripts/generate_schema_assets.py tests/test_schema_asset_generator.py tests/test_m7_foundation_assets.py` |
| 24 | `docs/commands/* docs/man/* docs/release/* completions/* cmake/command_assets.generated.cmake scripts/generate_command_assets.mjs tests/verify_command_assets.mjs tests/verify_completion_install.cmake tests/verify_release_command_assets.cmake` |
| 25 | `.clang-* .gitignore CMake* cmake/Atomic* cmake/Dependency* cmake/Re2* .github/workflows/ci.yml release/dependencies.* scripts/build-tdlib.sh scripts/tdlib_source_identity.py scripts/verify_dependency_lock.py scripts/verify_td_api_source_boundary.py tests/.clang-tidy tests/CMakeLists.txt tests/dependency_* tests/lsan_control.cpp tests/re2_* tests/tdlib.lsan.supp tests/test_ci_portability_contract.py tests/verify_lsan_control.cmake` |
| 26 | `.github/workflows/release.yml cmake/*version* docs/packaging.md packaging/* release/licenses/* release/linux-* scripts/check-release-artifact.sh scripts/release/* tests/release_* tests/test_release_packaging.py tests/version_revision_test.cmake LICENSE THIRD_PARTY_NOTICES.md` |
| 27 | `.github/workflows/test-dc.yml scripts/*test_dc*.py tests/test_test_dc_tools.py` |
| Lead | `README.md CLAUDE.md REVIEW.md TODO.md docs/reviews/* REVIEW_CYCLE.md` |
| Design | `DESIGN.md` |

### Generated and external inputs

- 21 compares the pinned TDLib inventory, policy, validator descriptors and
  generated native tables. Check every admitted variant and the full tier
  matrix required by REVIEW §6. Record coverage of denied rows separately.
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
REVIEW §§2–6 and 8 to the existing system. Use §1 for change scope when a
specific diff is under review. Trace authority, ownership, failure ordering
and externally visible results. For sensitive paths apply the adversarial
checks in §6. Identify the requirement each test protects and whether its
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
