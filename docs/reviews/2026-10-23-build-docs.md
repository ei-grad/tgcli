# Build, release and documentation review dispositions

Scope: the supplied 2026-10-23 review against `8411814`. Findings are checked
against the current candidate. No release, CI dispatch, secret configuration,
publication, pull request, or external notification was performed.

| ID | Disposition | Evidence / resulting change |
|---|---|---|
| 12 | Retained by explicit task constraint | CI remains `workflow_dispatch` only. Automatic merge gates were not restored. A successful manual run remains external release evidence. |
| 13 | Fixed; full offline build pending | The musl recipe builds the complete default target set before CTest. Raw/session/stream source checks accept an explicitly selected archive only after the complete generated-tree digest matches the accepted pin; file digests and semantic fragments remain checked. Git-specific negative tests run on checkout builds; archive builds have a corruption rejection test. The pinned image was inspected: it has Python 3.11.2 and Bash, but no Node. Node asset behavior and M7 generator determinism run on the validated release host, with runtime completion checked against the resulting musl binary. |
| 43 | Fixed | Link-map output is attached exclusively to the shipped `tgcli` target through `TGCLI_LINK_MAP`; other executable links cannot overwrite it. |
| 44 | Fixed | Both release packages derive their exact schema inventory from all three catalogs and their referenced union. The independent checker derives and byte-compares that union, rejects unsafe paths/components, and optionally compares every command's runtime `schema --all` discovery against packaged JSON. Both workflows supply the packaged binary. |
| 45 | Fixed | TDLib header installation uses portable `install -d`, `install -m644` and a null-delimited header walk, replacing GNU `install -D` and `cp --parents -t`. Native macOS execution remains external evidence. |
| 46 | Fixed | README explains `TDLIB_SRC`, `TGCLI_TDLIB_PREFIX`, source-contract requirements and the complete preset build/install flow. |
| 47 | Fixed | Every human-renderer golden input is validated against its command's result schema, obtained from `manifest.json`, before rendering. Existing schema assertions remain; invalid fixtures must be corrected rather than schemas weakened. |
| 48 | Parent owns evidence wording | Independent policy-acceptance history cannot be manufactured by code or documentation edits. No acceptance record was invented. |
| 49 | Parent owns normative prose | Translation/restructuring of the safety contract is not performed by this build slice. |
| 50 | Partially addressed | Practical README/man entry points now cover build, install, login and common use. A wholesale rewrite of the frozen normative document was not attempted. |
| 51 | Fixed | Registry and regenerated completion bytes include account selection/deadlines for daemon and doctor and the destructive account-removal options already accepted by the CLI/specification. |
| 68 | Parent owns normative documentation | Actual environment-value validation is documented in the installed man page; DESIGN reconciliation belongs to the parent. |
| 80 | Parent owns normative documentation | Stale historical source references require reconciliation with the parent-owned stream changes. |
| 102 | Parent owns normative documentation | Raw audit persistence must be named accurately in DESIGN/CLAUDE; no change to persistence behavior is needed. |
| 114 | Fixed | CMake now requires Python 3.10, matching the evaluated union annotations used by release verifiers. |
| 115 | Fixed | Session source CTest now supplies the authenticated `TGCLI_TDLIB_SOURCE`, checking real source identity, file digests and unique fragments rather than metadata alone. |
| 116 | Fixed | Recursive clang-format and clang-tidy globs cover `tests/support`; format includes test headers. |
| 117 | Fixed in documentation | Packaging guide explains unprivileged namespace requirements, `226/NAMESPACE`, restart behavior and diagnosis. No host policy or systemd sandbox was changed. |
| 118 | Fixed | Normal test configuration requires Node and Bash. Missing zsh produces a deliberate CTest skip with a diagnostic instead of an undefined spawn error. Offline musl explicitly runs equivalent Node checks on its release host. |
| 119 | Fixed | Installed man page now includes command groups, common options, authentication setup, environment and exit statuses. |
| 120 | Retained; maintenance risk | Existing TSan exclusion still uses Catch2 `[tdlib]` labels. No specific unlabelled real-runtime test was demonstrated by this finding; adding source-pattern assertions would not prove runtime isolation. |
| 121 | Unresolved targeted test robustness | Tight deadline assertions remain a sanitizer-runner flake risk; changing synchronization in unrelated runtime tests is outside this build slice. No sanitizer success is claimed. |
| 122 | Retained | Existing per-command negative tests were not broadly deleted solely on a duplication claim; each command has different feature/dispatch coverage. Any consolidation needs identification of the accepted guarantee it preserves. |
| 123 | Fixed | Added schema-valid doctor goldens for reachable daemon, in-process bypass and local fallback states. |
| 124 | Fixed with 51 | `account remove` uses the unkeyed destructive option set, including write grant, dry-run, account and deadline. |
| 125 | Parent owns normative documentation | Manifest-exception wording requires a DESIGN/CLAUDE documentation correction. |
| 126 | Parent owns normative documentation | README accurately describes an unpublished release candidate; DESIGN status wording is parent-owned. |
| 127 | Refuted | `test_future_assets_are_complete_strict_and_materialized_atomically` already compares the exact bytes of all nine materialized active/future schema pairs. |
| 128 | Fixed | README contains installation prerequisites, pinned-source build, prefix installation, first login, account selection and read-only examples. |
| 129 | Fixed | Test-DC step names the supported M1-M6 flows it actually executes. |
| 130 | Fixed | Homebrew test uses client-local `schema version`; it no longer creates an account daemon merely to inspect a package. |
| 131 | Parent owns normative documentation | `chat unmute --for` table typo requires parent-owned DESIGN correction. |
| 133 | Parent owns CLI help | The man page now documents common options; closed enum/timestamp grammar help is a CLI-owner change. |
| 136 | Parent owns CLI code | Legacy bot-token registration is handled by the CLI owner; no bot-token acceptance was introduced. |
| 143 | Parent owns normative documentation | Audit-argument semantics require confirmation against the parent-owned write code. |
| 144 | Parent owns normative documentation | TIMEOUT details documentation must match its unchanged schema contract. |
| 154 | Core owner | Raw policy/table digest consistency is handled by the core owner; this slice changes only TDLib source provenance verification in the generator. |
| 163 | Partially addressed | Release schema inventory tests now exercise catalog-derived packaging and actual checker rejection paths. Existing unrelated source-structure assertions remain; broad test cleanup would not repair a demonstrated product failure. |
| 164 | Retained hardening opportunity | CI/test-DC mutable action tags remain. Release actions stay pinned. No speculative action-version migration was mixed into correctness fixes. |
| 165 | Retained fail-closed availability risk | Commit archives are digest-verified and remain pinned. GitHub archive recompression can require deliberate lock maintenance; it cannot silently substitute bytes. A new archive distribution mechanism was not added. |
| 166 | Parent owns normative documentation | Release-job implementation status wording is parent-owned. |
| 167 | Retained conservative gate | Current gate permits generated TD API includes in daemon-side `.cpp` files and rejects headers/client code. Narrowing by filename pattern alone would neither prove translation-unit role nor fix a shown escaped include; no include boundary was broadened. |
| 168 | Fixed workflow labeling | Job and step names describe M1-M6 supported test-DC flows. DESIGN wording is parent-owned. |
| 169 | Retained pending concrete redundancy proof | Descriptor assertions were not deleted without checking which production-boundary guarantees they protect. Fake-only constants should not be presented as production evidence. |
| 172 | Parent owns normative documentation | Stale `chat create` open question requires parent-owned DESIGN reconciliation. |
| 173 | Fixed with CLI owner | Registry now spells message-forward operands as `from`, `id...`, `to`; CLI help describes `<from> <id>... <to>` while retaining its existing parsing behavior. |

## Verification

- Passed: eight package-definition tests; release artifact checker regression
  script; twelve CI portability/selection tests; test-DC tool tests; M7
  foundation asset tests; all static/Bash/zsh completion checks; offline
  dependency-lock verification; authenticated TDLib session source verifier;
  stream source verifier regression suite (nine cases, one archive-only skip
  in the normal checkout mode).
- Shell syntax checks passed for changed build/release/checker scripts.
- Release toolchain helper regression checks passed with their required
  bytecode-write prohibition enabled. A copied development TDLib checkout
  without Git metadata is rejected by the archive digest check; it is not
  equivalent to the locked release-generated archive tree and was not used
  to claim a successful offline release build.
- Ruff checks and formatting passed on changed Python files. C++ formatting
  applied to the changed renderer and TD client test files.
- Parent owns the integrated C++ build/test run. Native macOS compilation,
  the complete musl release build, sanitizer matrix and live test-DC runs were
  not executed by this slice. Existing GitHub/test-DC observations in the
  supplied report are historical evidence, not claims of current remote state.
- Parent verified all 107 packaged schema/catalog files and exact runtime
  schema-discovery bytes using the integrated candidate binary. The first
  integrated renderer test found one punctuation error in the new reachable
  doctor golden; the fixture was corrected to preserve the existing renderer.

## TSan toolchain follow-up

The parent reproduced a GCC 13 TSan runtime limitation with an isolated
`std::timed_mutex::try_lock_until(steady_clock)` probe: GCC reports an
unlock-unlocked warning, while Clang 18 passes. The installed GCC runtime
lacks a `pthread_mutex_clocklock` interceptor; the Clang runtime includes it.
The production lock implementation is unchanged. The Linux CI TSan profile
now installs `clang-18` and `libclang-rt-18-dev` and selects `clang++-18` only
for that profile. Manual profile selection, the shared uninstrumented TDLib
prefix, and Debug/ASan/macOS compiler selection are unchanged. README includes
the matching local command. No probe, suppression, or new harness is shipped.
After this follow-up, the twelve CI portability/profile-selection tests and
eight package-definition tests passed again; `git diff --check` passed. Local
Ubuntu 24.04 package metadata confirms both requested packages are available
at the same Clang 18.1.3 revision. No build, sanitizer suite, CI workflow or
external action was launched by this follow-up.

The first actual Clang TSan link also exposed a missing compiler-runtime
dependency: libstdc++'s `std::atomic::is_lock_free()` calls leave
`__atomic_is_lock_free` unresolved with this toolchain. CMake now performs
C++20 compile/link checks for the project's integer, pointer and enum atomic
types, first without an extra library and then with `atomic` only if needed.
The resulting dependency is attached to the shared `tgcli_common` interface.
Checks explicitly link an executable even when a cross toolchain normally
uses static-library try-compiles; they do not execute code. Compiler/library
combinations that already link receive no additional library, and failure
with both choices is reported during configuration. No production mutex or
atomic behavior changed. The parent owns the reconfigure/build verification.
The standalone allocation and callback-safety probes both run under TSan.
For Linux Clang TSan only, their targets use the shared compiler-rt runtime,
allowing the probes' global `new`/`delete` replacements to interpose it.
The main binary and unit-test target retain their normal runtime linkage.
The standalone allocation probe passed a direct Clang TSan compile/link/run
with this shared-runtime choice before rebuilding the two project targets.
