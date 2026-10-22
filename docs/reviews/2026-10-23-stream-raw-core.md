# Stream, raw and TD client review dispositions

Scope: review input `2026-10-23-review-input.md`; implementation preserves the
frozen result/error schemas and admitted raw Function inventory/policy digest.
No real-account mutation or daemon restart was performed. Compilation and tests
are run on the integrated candidate by the coordinating agent.

| ID | Disposition | Evidence and action |
| --- | --- | --- |
| 11 | fixed | `StreamDeliveryRunner::run` previously slept after each item. It now drains available items between polls, checking terminal/cancel/deadline between items. A 100-item regression observes all items and the final count during one poll. |
| 27 | refuted as an established hang | The closed-decision wait protects lifecycle ownership and callback completion; request-owned decisions are released through RAII. An indefinitely retained decision can delay teardown, but the report supplies no production path retaining it beyond its request. Existing lifecycle ownership tests remain applicable. |
| 33 | coordinating agent | Pagination fixture corrections belong with the read-path pagination fixes. |
| 34 | refuted as spec drift | DESIGN §4.6.8 explicitly charges the bounded consumed-history overlap index against the same 1,024 item/8 MiB limits and requires `history_overlap` overflow. Existing `wait history bounds its real overlap index and retained candidate` proves that contract. Removing the cap would change the accepted memory guarantee. |
| 35 | fixed for dominant allocations | The 64 MiB metadata arena, bootstrap byte arena and 16 MiB ordering arena now use uninitialized allocation. Only validated occupied byte ranges are read; record arrays keep initialization. This removes eager touching of those large character arenas while retaining fixed capacities. |
| 36 | confirmed, deferred diagnostics | Non-capacity/non-TD metadata failures map to the frozen INTERNAL shape in `metadata_terminal`. Structured public detail changes need a schema/spec decision; no core diagnostic logger exists to add a coherent private diagnostic here. |
| 37 | confirmed, requires retention choice | `raw_audit_log.cpp` enforces 64 MiB and 262,144 records; `recover` reads and validates all records before each audited invocation. Rotating/deleting recovery authority requires an agreed retention/recovery design. Caps and fail-closed behavior are preserved. |
| 38 | fixed | Audit admission uses timed acquisition, checks request cancellation/deadline while queued and after acquisition, and checks again before intent. A queued expiry regression verifies TIMEOUT, no additional raw dispatch, and only the first invocation's two open records. |
| 62 | fixed | A stale auth query response previously closed lifecycle admission before the initial-response acceptance check. Only auth updates or an accepted initial Closed response now close admission. A regression waits for completion of stale query 1 before proving a new Ready read succeeds in the same generation. |
| 63 | fixed | The receive thread has an exception barrier. A callback/converter exception closes admission, fails pending queries, marks auth unavailable, informs the nonthrowing generation observer, acknowledges interrupted publication and wakes shutdown waiters. It does not replay an interrupted event. A throwing-subscriber regression proves pending requests fail and later reads are rejected, without process termination. Clean-close proof is reported false. |
| 73 | fixed confirmed pre-transfer residual; constructor-temporary premise refuted | Native auth fields and parameter credentials now use sensitive holder ownership plus the production transfer guard's auth wipe callback. Local guards protect auth construction exits, including nested email code before its wrapper owns it. Tests cover short and long fields across eight auth kinds, rejected transfer zeroization, and consumed transfer without an invalid post-consumption claim. The actual pinned generated constructors accept string const references (for example td_api.h:42038), so the alleged moved-from by-value constructor temporary does not exist. |
| 74 | not reproduced, no change | Prepared values are movable but production preparation and consumption remain on the owning handler thread. A hypothetical cross-thread caller is not evidence of current cross-thread mutex release. Changing the lease API/lifetime model would exceed the demonstrated problem. |
| 75 | fixed | Removed the unused `raw_path` parameter. Generic sends still reject every raw Function; raw dispatch uses the distinct prepared boundary. |
| 76 | deferred maintenance | Lease-less helper entry points remain protected by generation, owner and static function authorization. No production bypass was demonstrated; removing the public helper surface is an API cleanup with broader test/caller impact. |
| 77 | coordinating agent | Duplicate UTF-8 implementation is in `td_runtime.cpp`. |
| 78 | confirmed, deferred diagnostic integration | The fallback warning writes plain stderr; core construction has no JSON diagnostic formatting context. Routing it correctly needs a shared diagnostics API, not another independent JSON formatter. Wording was corrected to avoid promising bounded runtime destruction. |
| 95 | fixed | Worker-side `terminal_snapshot` now waits through the transient claiming state before reading the release-published payload, so activation failure cannot replace an already-claimed terminal merely because the payload publication is in progress. The receive path remains nonblocking. |
| 96 | fixed | Item copy/match exceptions before transport entry claim INTERNAL. A terminal mapper exception produces a fixed INTERNAL frame; failures after transport entry disconnect without retry. The existing mapper/transport test now asserts their distinct observable outcomes. |
| 97 | fixed | A mismatched published activation projection now claims Internal before returning. A regression proves no history request and a terminal rather than a hanging worker. |
| 98 | confirmed cost, deferred optimization | `replace_entity` scans the fixed chat table to validate uniqueness/provenance; storage compaction copies live bytes. Replacing these with secondary indexes/fragmentation policies changes the callback storage proof and needs profiling plus a dedicated candidate. |
| 99 | intended rejection, diagnostic improvement deferred | DESIGN §4.1 raw admission explicitly rejects Secret, Unknown, TD errors and stale curated preflight responses. The shared `secret_chat_unsupported` reason is imprecise for some failures, but narrowing the rejection would weaken provenance safety and inventing new reasons would change the frozen error contract. |
| 100 | fixed | An uncanonicalizable native TD error now has null malformed response_type, matching the audit-v3 malformed-record contract. The audited malformed-result regression now covers invalid UTF-8 TD error messages and proves clean recovery with no resend/open invocation. |
| 101 | matches frozen contract, requires UX decision | DESIGN raw admission explicitly orders confirmation before audit and specifies `raw <function> sha256:<request-hash>` as the target. Richer targets/reordering require a deliberate spec change and sensitivity review. |
| 102 | coordinating agent documentation | Confirmed filename omission: `raw-audit-v3.jsonl` is a separate persistence namespace using existing hash-only audit-v3 records. Central documentation owner was notified. |
| 113 | refuted production premise | `convert_download_file` returns nullopt only when the native file pointer is null; that case has no knowable file ID. Malformed data in a present file produces `TdUpdateFile`, whose existing queue subscription already routes only the selected file ID. No native path was found producing a known unrelated ID as `TdMalformedSupportedUpdate{File}`; speculative DTO/filter changes were removed. |
| 138 | confirmed TDLib residual | Runtime/client-manager destruction may still wait for TDLib. The TD client warning now states it is waiting for runtime teardown and makes no 30-second final-destruction promise. Runtime-specific documentation remains with its owner. |
| 139 | refuted under stated include boundary | `raw_contract.hpp` includes `td/tl/TlObject.h`, not generated `td_api.h`. It forward-declares Function/Object. The CLAUDE invariant forbids td_api.h in project headers, which this header does not include. |
| 149 | deferred maintenance | `StreamService::claim_shutdown` has no production caller; per-session shutdown remains authoritative. Dead API removal does not fix observable behavior. |
| 150 | no reachable production defect demonstrated | DESIGN §4.6 assumes one non-reentrant publisher and explicitly bounds publisher_count to zero/one. The defensive guard rejects misuse outside that precondition; normal receive delivery cannot encounter a second publisher. No callback serialization policy was changed. |
| 151 | deferred maintenance | `StreamGenerationState` is an alternate heap model used by metadata tests; production service constructs `FixedStreamNormalizer`. Relocating that model is build/source organization work. |
| 152 | intentional ordering behavior | DESIGN §4.6 requires the first unresolved frozen candidate to hold the ordering barrier and later candidates until its entity arrives or explicit capacity fails. Skipping it would violate receive-order and frozen-snapshot guarantees. |
| 153 | intentional bounded retention | Each used ingress slot allocates fixed ring storage and reuses it for the hub lifetime. This is bounded by 32 slots and supports allocation-free receive callbacks. Reclaiming it at idle is a memory-policy tradeoff, not an observed leak. |
| 154 | build evidence, no runtime JSON threat model | Runtime activation checks the accepted digest, row count, reviewed rows, tier counts and compiled callable descriptors. Policy/source drift is independently checked by generation/verifier tests; runtime consumes only compiled tables, not the mutable JSON source. A runtime literal is not an independent hash recomputation, but no separate runtime input bypass was shown. |
| 155 | fixed | Constructor IDs now use a fixed pointer index sorted once, with binary search for every nested native object. It preserves row identity without allocating a hash map or modifying the generated graph. |
| 156 | requires explicit policy decision | The exact accepted raw inventory classifies setChatMessageAutoDeleteTime as Write. Raising it changes the pinned policy digest and admission/confirmation contract, prohibited within this compatibility-preserving candidate. The security tradeoff is real and must be decided explicitly. |
| 167 | coordinating build owner | Source-boundary verifier policy belongs to the build/source-invariant changes. |

Regressions protect observable requirements: draining buffered output without an
artificial per-item delay; preserving real terminal causes; terminating impossible
wait projections; absence of new raw intent/dispatch after queued expiry; recoverable
hash-only malformed-error audit outcomes; accepted auth updates overriding stale
bootstrap responses; and fail-closed request completion after receive failure.

Mechanical evidence: edited C++ files were clang-formatted; `git diff --check`
passed before handoff. The integrated build/test results are recorded centrally.

The first integrated run exposed two race fixtures waiting for a second timer
sleep after the final item. The drain fix legitimately completes without that
sleep. Their common gate now pauses at the existing test-hook interface's
completed-item boundary, after the count terminal has competed and before terminal
retirement. Both external-first/planned-first assertions and actual queue-overflow
publisher races are preserved; delivery throughput is not slowed for the fixture.
