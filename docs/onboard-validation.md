# Independent onboard estimator validation — G6

Current G6 conclusion: **FAIL for the strict250000us server-close criterion** on the latest measured socket-budget candidate (maximum263863us). Earlier Wi-Fi failures remain recorded. The prospective30000us termination-reserve candidate passes focused software checks but still needs final deployment evidence. Functional snapshots, typed successful API responses and resource gates pass. State: **tested**; no overall network `validated` conclusion. Validator scope is `tests/onboard/` and this report; no production edits, delegation or COM3 operations. Review findings and observed failures remain in their original history below.

## Wi-Fi buffers and three HTTP sessions - 2026-12-14

Root-owned on-board evidence, not an independent G6 verdict. The profile now uses the ESP-IDF 6.1.1 default Wi-Fi buffers in every profile (static RX 10, dynamic RX 32, dynamic TX 32; previously 6/8/16, or 24 TX for UDP-only). The UDP send stays non-blocking. The HTTP server owns three static session slots, each with its own immutable 250ms deadline, 30ms termination reserve and silent-session expiry; a fourth session is refused and waits in the backlog of 4. `CONFIG_LWIP_MAX_SOCKETS` is 8. The page holds the last valid sample with its age through two failed polls, uses a 500ms request timeout, and shows a gap only on the third consecutive failure or after 1s; `validate()` and its 20ms age rule are unchanged.

| Observation (HTTP+UDP profile, sensor disconnected for heap run) | Result |
| --- | --- |
| Host tests | `test_network.py` 16, `test_component.py` 4, `tests/onboard` 29, `test_dashboard.cjs` 7: all pass |
| Static DRAM delta vs previous buffers build | +144 bytes (two lwIP sockets and the slot table) |
| INTERNAL8BIT heap, idle / minimum since boot / largest block | about 197 KB / 176692 / 110592 bytes after 4 min UDP 100Hz, two looping HTTP clients and three reconnections |
| Wi-Fi TX drops / allocation failures | 0 / none observed |
| Three concurrent HTTP clients for 3 min | 749/749 page polls valid per client, max 97ms, no stalled request |

Limits: a 13-minute observation, not D-09 endurance with the sensor connected; worst-case stacks and fragmentation remain open. The strict 250ms server-close criterion above was not re-measured with three sessions and stays FAIL until fresh evidence. Residual page pauses of about 700ms are accepted by the user for this configuration and debug page.

## Accepted oracle and history

Use the accepted G3/G4 [onboard contract](onboard-estimation.md): a new standalone profile, unchanged actual `rotation_core` and SDF1 encoder, 100Hz combined STATUS/RAW reads, SDK main acquisition core0/priority1/tick100, one static service core1/priority1, fixed application storage including its4096-byte stack/TCB below20KiB. SDK main3584-byte stack and inventoried internal allocations remain separate under D-09. The requested SDK100ms wait is distinct from measured admission at2000µs; no hard wall-time guarantee is inferred.

This profile does not reinterpret D-15–18 failures or transfer the calibration bench's68KiB allowance. Synthetic fault evidence and nominal REAL captures remain separate. Existing phase/noise/accuracy thresholds stay unchanged; no failed criterion may be rewritten into success. Streaming, extra tasks, changed bus/core semantics or an exceeded budget require governed re-planning.

## Focused independent scenarios

| Invariant / boundary | Planned observable evidence | Traceability / limits |
| --- | --- | --- |
| Native outcome versus admission | SDK success at1999/2000µs admitted,2001µs rejected with actual duration/native evidence; native error and unhealthy MD/ML/MH explicit | SWR028–031; TST023/024. Host injection does not execute physical SDK failures. |
| Autonomous reader age | Ages19999/20000µs retain validity,20001µs clears all validity and phase; independently advancing reader time while acquisition blocked; BUSY old copy is re-aged | SWR008/029/030/035; TST023/030. Snapshot validity is as of copy time, not PC arrival. |
| Rupture and requalification | I/O/magnet/duration/gap/backward-clock faults cut history; first healthy reference has no derivatives; full8-delta window and new acceleration proofs required | SWR029–031; TST023–025. No synthetic tail or threshold change. |
| Single-attempt copy | Contention returns BUSY and preserves destination; linked counter/time/angle motifs never tear during concurrent publications/readers; no spin or blocking helper in target CAS | SWR008/035/037; TST030. Host coherence plus Xtensa disassembly are distinct proofs. |
| Bounded observation counters | Skipped deadlines do not cause catch-up bursts; errors/rejections/phases/drop counters saturate without wrapping | SWR008/020/031/037; TST016/025/030. No2h endurance inferred. |
| Console isolation | Service-only output;≤1 report/s, immutable body≤767bytes, frames≤64bytes,≤1 nonblocking FIFO submission per activation; partial/error/newdeadline abandons rather than retries | SWR008/020/035; TST016/029. Native SDK log execution remains possible inside reads. |
| Real wire contract | Strict existing SDF1 decoder roundtrip; missing/reordered/partial/interleaved-log frames rejected; no arbitrary-corruption claim because no CRC | SWR020/035; TST029/030. Diagnostic channel only. |
| Resource/build gates | Strict C11/format; complete ELF regions and all own writable objects/stacks/TCB inventory; one32-bitCAS instruction/no blocking helper; actual memory/stack/copy/encode/emit observations | SWR005–008/023–025/035; TST004/019–021/029/031. Region budget is not SDK heap qualification. |

## Pending evidence

Executed from the staging root in plain PowerShell without a profile or `CALIBRATION_TEST_CC`:

```powershell
& C:/Espressif/tools/python/v6.1.1/venv/Scripts/python.exe -m unittest discover -s tests/onboard -v
```

**13 independent tests PASS**, compiling the real portable onboard implementation together with unchanged `rotation_core` and SDF1 encoder under `-std=c11 -Wall -Wextra -Werror -pedantic`. The test support checks all public structure sizes, alignments and field offsets against clang's actual record-layout dump; mutable estimator owner storage remains opaque. The known native llvm-mingw installation is selected directly, with explicit `CALIBRATION_TEST_CC` override; SDK cross-clang is not silently selected from PATH. Definitions are in [test_independent.py](../tests/onboard/test_independent.py) and [native.py](../tests/onboard/native.py). The read-only [inspect_capture.py](../tests/onboard/inspect_capture.py) reuses the unchanged strict SDF1 decoder and validates typed ONB1 field domains, timestamps, validities and counters; it has no serial/device I/O.

Executed cases cover1999/2000/2001µs admission with native failure counted separately; all seven unhealthy MD/ML/MH combinations; derivative history cut and first-reference/eight-delta requalification after native/slow/magnetic faults; skipped-grid/long-gap/backward-clock rebase; ages19999/20000/20001µs; a BUSY copy preserved byte-for-byte then independently re-aged during a100ms acquisition absence; deterministic BUSY publication preservation;15000 concurrent linked-motif publications and15000 read attempts without torn values; no-catchup slot selection and uint32 saturation; one service frame per activation, immutable report body, no second report before one second; partial/error/newdeadline abandonment and saturating drop counts;767/768-byte encoder bounds and damaged/partial/missing/reordered frame rejection through the unchanged strict decoder. Host calls are explicitly SIMULATED evidence, even though the body being tested has the REAL SDK profile's literal source field.

Root accepted the unpublished body prefix compatibility choice before delivery: `SENSOR bus=100000 profile=ONB1 source=REAL`, where bus denotes Hz. The SDF1 wire/encoder remains unchanged and is readable by the existing decoder. It has no CRC; these tests do not establish protection against arbitrary byte corruption.

Review identified that the initial onboard counter container contained error/drop/skipped observations but no phase-entry counters. Root confirmed SWR031/037 and TST025/030 apply; the owner added seven acquisition-owned phase-entry counters under the existing ceiling. They count the first represented phase once and every transition before attempted publication. Independent tests now prove a brief INVALID phase survives a failed CAS publication and remains visible in the next copy, reader-only stale projection leaves the acquisition counts unchanged, and repeated phase entries saturate atUINT32_MAX. The max-numeric body with all counters exhausted still fits668bytes under767. No criterion was removed or rewritten to turn the omission into success.

## Frozen serial baseline build and SDK review

Frozen artifacts are under `work/onboard-baseline-20261206/artifacts/`. The baseline binary is161280bytes, SHA256 `b4f7e6f747128a55f9d329ed89a0d5675b5e3ca938575abcaeac63960749bae1`; source identity `2bf3287c4e98d44491acf39ec490a62743d196b9de6df4b4ef3184cb62e87535`; effective sdkconfig identity `abcab16d67f9bc8449fbc68227acab62c24b86163ee22ec44bb2acde4e27737a`. The owner reports strict C11 target build, clang21 formatting and3 component tests passing.

The validator independently matched every allocated ELF section against the frozen inventory and verified the binary/config hashes. The sole own writable context is6320bytes, including service stack4096 and static TCB100, below20KiB; SDK main3584 is separately owned. Full link-region usage is DRAM19266/180736 and IRAM41551/131072, with RTC SLOW64/8192. Region free space is not a runtime heap quota or fragmentation qualification.

Reviewed target `cas-evidence.txt`: `onboard_publish` and `onboard_copy` each contain exactly one `s32c1i`, one fixed192-byte ROM memcpy and release MEMW/store. No retry loop or blocking atomic helper occurs. Host linked-motif tests and target instructions provide complementary evidence; they do not prove a hard wall-time bound under preemption.

SDK source review confirms service-only `uart_tx_chars`, one call per activation; independent service `esp_timer` projection and cached BUSY re-aging; heap/stack/cost observations outside acquisition; one combined STATUS/RAW transaction; and no application output in acquisition. A review finding about partial startup cleanup was returned to the owner. The correction tracks only successfully created UART/bus/device objects, attempts child-before-parent cleanup once before service starts, preserves the original error and quarantines ambiguous failures until reset. Unexpected terminal core failure after service creation parks SDK main so its task handle/stack remain valid for service observation. These paths are source-reviewed, not actual SDK failure injections.

## Prospective Wi-Fi/page validation

User-authorized scope was extended under [the separate accepted contract](onboard-wifi.md), preserving this frozen baseline and unchanged acquisition/core behavior. It adds a one-attempt HTTP getter that projects after copying, BUSY503 without old-cache reuse, strict JSON1 with null invalid values and uint64 decimal timestamps, a flash-local page, bounded added application storage≤4KiB/global20KiB, and the unchanged absolute250ms HTTP criterion. Credentials and real SDKconfigs are private and are neither read nor copied into validator evidence.

Focused network software checks now pass: **17 independent tests total**, including the13 portable regressions and4 JSON/page/deadline groups. The concurrent linked-motif test now uses one writer and two independent15000-attempt readers representing serial and HTTP; all copies remain coherent and BUSY preserves each reader's destination. Source review confirms the HTTP getter does one store copy and reads its independent clock only afterward for projection; HTTP BUSY returns503 without borrowing serial cache state.

Actual C JSON responses are passed directly to the real page's exported validator: six noninvalid phase codes, uint64 maximum decimal timestamps, signed32 endpoints, maximum counters/resources, projected stale null values and the unmeasured initial state all pass. Eighteen malformed/incoherent mutations are rejected. The JSON encoder's complete length remains≤2048, undersized/capacity errors publish length0 and do not cross guarded destination bounds. The unchanged absolute-deadline helper returns remaining budgets250000→150000→1µs, rejects exact expiry/backward clocks/overflow, and never refreshes the deadline on partial progress. The developer network7-test suite and page component suite were independently rerun and pass.

Two page-validation defects were recorded before correction: a response with native SDK failure263 and still-valid measurements was accepted; an unmeasured response with null sample/age but numeric timing was accepted. The page owner corrected both under the existing contract; independent fixture rerun passes. No acceptance criterion was relaxed. Initial independent fixture mistakes (overflowing a uint64 stale timestamp and computing an output boundary with different metric widths) were corrected separately; those were oracle errors, not production failures.

Reproduce the cross-layer checks with the same unittest command above. [test_json_contract.py](../tests/onboard/test_json_contract.py) calls the actual C encoder and [validate_page.cjs](../tests/onboard/validate_page.cjs) executes the actual page validator in a Node VM. The known Node binary is `C:/Program Files/nodejs/node.exe`; no package installation or server is used. Page-component checks are separate from an observed browser session.

Network source review confirms remaining-budget receive/send overrides, one static application session, public default four SDK sockets, no-cache/close responses, and an HTTP-owner queued silent-session check from service. The scheduling and queue admission of that check are not a hard250ms wall-time proof. A1-second SDK socket setting is not proof of250ms completion or silent-session closure. The page detects server timestamp regression, not every possible reboot identity; its history-reset wording was corrected accordingly. Full SWR037 boot identity remains outside this JSON contract.

## Network deployment artifact gate — 2026-12-07

Root supplied sanitized metadata from the actual credential-bearing build in `work/onboard-network-evidence-20261207/private-inventory-sanitized.json` and three function disassemblies. The validator did not access the private configuration or binary. It independently reconstructed the current public source manifest using CMake's Windows CRLF serialization and verified its SHA256 against the metadata, verified the page SHA256, checked the sanitized symbol totals/region classifications and reviewed actual private getter/CAS instructions. This is a review of root-produced private artifact metadata, not an independent read/hash of private binary contents.

| Actual deployment identity / resource | Evidence |
| --- | --- |
| Private artifact | 828496bytes, fits1MiB; root SHA256 `24913c6a174135da67828d49732b250cf758f0c52184f46354b166b4fa72f1be` |
| Current source | SHA256 `87fe8ce63c84ac3a00a9f644c51eeb4cc29b5c47c0d6493ebdf68ca8ed163eaa` |
| Effective private configuration | Root hash only: `5afc891ab736861023f885a969fd8f05745e738223fb7a5549a6fb7c02dc1e7e` |
| Embedded page | SHA256 `cbe8b25547b50170968cd0b1d3796b3125b5bb732528bb6928fc5f9223aec16b`; current asset verified by root |
| All own writable objects | context6320 + network sdk2328 + credential staging184 =8832bytes≤20480 |
| Added network writable objects | 2512bytes≤4096 |
| SDK HTTP stack | Configured4096bytes, separately SDK-owned underD-09 |
| Complete private regions from sanitized inventory | DRAM data26291/BSS19536/noinit1; IRAM text84395/vectors1028; RTC SLOW64; flash sections separately inventoried |

The const80-byte estimator profile is in physical `.flash.rodata` and is excluded from writable RAM even though this toolchain marks the output section SHF_WRITE. Conversely credential staging is included in the private inventory; the empty-SSID public build optimized that object out and its8648-byte total was not used as the real deployment total. The actual private `onboard_copy` and `onboard_publish` each show one `s32c1i`, fixed192-byte ROM memcpy and release MEMW/store. `onboard_sdk_snapshot` calls copy, branches out on failure, then reads `esp_timer_get_time`, then projects; it never consults the serial cache.

An earlier public manifest was detected stale after the final HTML wording update. The actual deployment build regenerated current source/page identities; the earlier public artifact was not reclassified as current. Final8-file C/headers clang21 dry-run checks passed. The17 independent software checks and source/resource reviews permitted the authorized APP-only hardware experiment. Its initial physical results are recorded next; software success does not replace the strict250ms network criterion.

SDK allocation refusal/partial creation, physical delay/error injection, heap peaks/fragmentation, stack worst cases, electrical/sensor accuracy and endurance require their own evidence. No global requirement, historical D-15–18 result or hardware qualification is reclassified by these checks.

## First deployed Wi-Fi candidate - physical evidence

Root performed the authorized APP-only write of private artifact `24913c6a174135da67828d49732b250cf758f0c52184f46354b166b4fa72f1be` and reported successful normal write-tool integrity checking. A first automatic approval review had required concrete rollback evidence; root documented the already-cached known-working app and bounded factory partition in [onboard-recovery.md](onboard-recovery.md), then obtained approval through the normal review path. The validator performed no flash, backup, readback, restoration, network probe or private UART read. The new firmware was left installed.

Public evidence is in `work/onboard-network-evidence-20261207/`: `api-initial.json`, `http-initial.json`, `api-polling.json`, `session-probes.json`, `page-served.html`, `serial-initial.txt` and `serial-framing.json`. Root supplied LAN address192.168.1.22 and confirmed target identity. Credentials, real SDKconfig, private binary and raw private UART were not accessed by this validator.

Independent checks passed all21 actual API bodies (initial plus20 polls) through the actual page validator. All20 polls returned200; the served15020-byte page matches SHA256 `cbe8b25547b50170968cd0b1d3796b3125b5bb732528bb6928fc5f9223aec16b`. Headers include expected content type, `Cache-Control:no-store` and `Connection:close`. Snapshot age at server copy is728..9770us across the polls; validity is not a guarantee of freshness on PC arrival. The last observed acquisition count is20008, with native_errors0, slow_reads1 and magnet/timing/core/publish-drop/skipped counters0. That one overbudget success remains explicitly counted; its exact event timestamp is absent from the polled summaries. Stable later samples are STOPPED with valid zero derivatives, rather than fabricated data through a fault.

| First-candidate network timing | Observation / conclusion |
| --- | --- |
|20 API responses, measured after TCP connection completion |19.875..625.139ms;1/20 exceeds250ms |
| Initial API request, total PC elapsed |927.531ms |
| Initial page request, total PC elapsed |253.585ms |
| Silent socket EOF, after TCP connect |241.546ms |
| Partial-header EOF attempts, after TCP connect |222.637ms and252.493ms |
| Strict250ms criterion |**FAIL**; no tolerance increase or seconds-based replacement |

PC timings do not identify the precise SDK-internal acceptance/execution cause; they nevertheless do not establish the required250ms behavior, and measured response/partial-session cases exceed the fixed criterion. Root reopened G2 for a network-latency hypothesis. The accepted candidate changes only a checked `esp_wifi_set_ps(WIFI_PS_NONE)` after initialization and before start, after the architect verified SDK6.1.1's default MIN_MODEM/DTIM receive latency. Root accepted its powered-bench consumption tradeoff, without a measured power claim. No I2C parameter, timeout, retry, sensor wiring, estimator parameter, idle margin or250ms threshold changes. The first candidate stays a recorded failure; the candidate needs the same independent measurements. No extra probe or browser session was run by this validator while root reserved that causal test. Browser rendering and saturation coverage remain unexecuted at this point.

Root decoded19 complete SDF1 records without missing sequences;8 orphan fragments occur at the capture boundary. The validator independently parsed every supplied complete ONB1 body and checked domains, ages, validity and report spacing. Reported cycles3953..5771 remain coherent with native/admission0, flags15, STOPPED; cumulative slow_reads stays1 and all other acquisition fault/drop/skipped counters stay0. Root's decoded stream is not a claim that every acquisition cycle was individually captured.

| Observed serial/runtime quantity | Range / minimum |
| --- | --- |
| Age at copy |3803..3814us |
| SDK read / core / cycle |728..752 /17..21 /746..771us |
| Copy attempt / prior encode / prior FIFO submission |6..10 /714..765 /41..85us |
| Main / service stack lowest observed unused bytes |3092 /2528 |
| Free / minimum-since-boot / largest INTERNAL8BIT heap bytes |214308 /212172 /110592 |
| Last txdrop / reader BUSY |0 /0 |
| API observed HTTP stack minimum unused bytes |2464 |
| API observed heap minimum-since-boot |200032bytes |

These are short observations, not worst-case stack or SDK heap qualification. Initial REAL captures verify functioning acquisition and snapshot projection alongside Wi-Fi/HTTP, but do not close actual SDK fault injection, HTTP saturation, complete reconnection or250ms worst-case timing. Earlier D-15–18 failures remain unchanged; this candidate is not retroactively called a successful production-timing qualification.

## Controlled PS_NONE candidate - repeated deadline failure

Root rebuilt and installed the accepted single-change PS_NONE candidate, identified in its handoff by artifact prefix `7abba3` and source prefix `fbee`; the previous credential-bearing24913 candidate remains cached privately. The validator reviewed the one checked call and its existing failure cleanup, without reading either private binary/configuration, changing production code or repeating unchanged software suites. Public follow-up evidence is under `work/onboard-network-evidence-20261207/ps-none/`.

| Matched follow-up observation | Result |
| --- | --- |
| Polling attempts |20:19 successful200 JSON snapshots;1 stored decode failure |
| Successful response time after TCP connect |25.680..40.873ms, compared with19.875..625.139ms on the first candidate |
| Poll index5 |`JSONDecodeError`,36.822ms total, status recorded null; not counted as successful response |
| Separate first post-update probe |`ConnectionAbortedError`, Windows10053, retained in `first-probe-error.json` |
| Idle EOF after TCP connect |270.437ms |
| Partial-header EOF after TCP connect |541.168ms and1665.022ms |
| Strict250ms session criterion |**FAIL remains**; all three observed follow-up closures exceed250ms |

The19 successful polling bodies independently pass the actual page validator. Their ESP copy ages are37..9961us, current phaseSTOPPED with valid zero derivatives. Cycles progress14305..14714; all noncycle acquisition counts and phase-entry counters are unchanged between the first and last successful poll: native_errors1, slow_reads2, timing_errors2, skipped2, magnet/core/publish-drop0, phase_entries=[1,1,0,0,0,0,1]. These cumulative earlier faults are preserved; their fault samples and exact timing are not in the polling summaries, so this is not a captured real-fault/requalification sequence. Observed HTTP minimum-unused stack is2476bytes and minimum-since-boot heap206272bytes, without a worst-case margin or leak claim.

The polling decode failure cannot be called a transport abort from the saved evidence: its status/raw body were not preserved before JSON decoding. It may have a different cause from the separate Windows10053 error; no cause or response status is invented. Future governed collection should retain status/headers/raw body before parsing. The19/20 result is not rounded into20 successful requests.

Repeated same-class deadline failure triggers stop-and-replan: root and the architect are reconciling server-clock admission/closure evidence versus remote TCP EOF timing and possible socket/SDK waiting behavior. No additional probe, browser, deadline margin, timeout adjustment, retry, capacity increase or I2C investigation was performed by this validator. Any later server-clock qualification must remain separate from these retained PC observations; the previous failures are not retroactive successes. Browser rendering and saturation tests remain pending until root releases the causal test.

## Approved quantization correction and independent close clocks - 2026-12-08

The accepted G3/G4 appendix records concrete SDK evidence: submillisecond timeval values truncate to0ms in lwIP, where0 selects an indefinite wait. Root authorized one correction: reject remaining budgets below1000us before socket timeout configuration/data I/O, otherwise floor to positive milliseconds without extending the original250000us deadline. Existing fail-closed shutdown is retained. The change neither introduces an early-expiry margin nor reclassifies prior PC failures.

Root also authorized three HTTP-owner atomic observations: last/maximum original admission-to-successful-native-close-return age, plus failed-close count. Successful ages use the saved original deadline and a clock read after close returns; errors increment separately and do not manufacture a successful age. Invalid/reversed/overflowing clock arithmetic saturates the age toUINT32_MAX. Maximum is stored before last; service loads last before maximum. Values are independently sampled words rather than a transactional tuple, and they never borrow estimator/socket state or introduce an additional UART writer. New SDF1 `close=last_us,maximum_us,error_count` remains in the bounded existing report; JSON1 and page are unchanged.

**23 independent checks PASS** after the service metrics ABI changed36 to48bytes, including the17 prior checks plus3 focused quantization/close tests and3 collector-retention tests. `test_socket_budget.py` proves0/1/999us refusal and1000/1001us conversion to1ms;250000us is never renewed after partial progress; exact expiry fails. Actual SDK caller control flow was reviewed: both receive/send options and native data calls require a successful budget, while error shutdown remains allowed. Native close failures preserve previous successful ages; counters and ages saturate without wrapping. A6000-update HTTP-writer/service-reader concurrency test preserves monotonic maximum and last<=observed maximum. Native support verifies the new public ABI against compiler record layouts. The all-maximum12-metric SDF body and existing frame bounds pass.

The root-operated collector [probe_http.py](../tests/onboard/probe_http.py) now preserves HTTP status/duplicate header evidence, raw body bytes/hash and predecode metadata before JSON parsing. Decode, transport, HTTP-non200 and body-length errors remain distinct. It performs20 single-flight API attempts with at least200ms start spacing, without retries/catch-up, then one idle and two identical partial-header probes. Every probe stores its sent bytes and received bytes, so later comparisons can identify the exact fixture. Time fields explicitly use the PC monotonic clock and do not masquerade as ESP admission/close clocks. Its socket observation timeout is3s. Existing output directories fail before any network open. Offline fake-socket tests prove status/body survive JSON failure, an empty503 is retained without JSON decoding/retry, and existing evidence is not overwritten. The validator has not executed the collector against a network.

Root-only execution, with browser closed and a fresh output directory:

```powershell
& C:/Espressif/tools/python/v6.1.1/venv/Scripts/python.exe tests/onboard/probe_http.py --ip 192.168.1.22 --output work/onboard-network-evidence-20261208/qualification
```

The corrected private build metadata is `work/onboard-network-evidence-20261208/private-inventory-sanitized.json`: root artifactSHA `129dc47f164024178f86fd22991df8964596c60bd52836397143087dee47bf21`,829248bytes; sourceSHA `9c631ee45cbf2dd7a7643ee586589ecede77ecbd2aa3a810877cb669330be1d5`; configuration hash unchanged. The validator independently recreated the current public source/page identities and checked sanitized actual own totals: context6336 + network2344 + staging184 =8864bytes under20480, added network2528 under4096; APP fits1MiB. No private binary/configuration was accessed. The C owner reports strict target build, formatting and owner component checks passing. Behavioral software/resource checks passed, but root then found classical status-helper cleanup blocks outside the user's required post-first `ret == 0` guards. Artifact129dc was **not flashed**. Root returned that conformance finding to its C owner for a behavior-preserving correction; compile/format success is not a substitute for this user rule. The final APP gate remains held until that audit/correction and focused regression finish, and the overall network result remains FAIL until new physical evidence qualifies the candidate.

Before this correction, root separately observed the actual page in an in-app browser: connected REAL/STOPPED, RAW3225, angle283.447degrees, zero derivatives, MD1/ML0/MH0 and populated history; a later unavailable response cleared all values. This is operator-reported partial visual/error-clearing evidence, not an independent stable-browser qualification. The tab was closed before causal retesting; no screenshot file was persisted. A final-code browser check remains pending.

## Final C-contract review before the corrected candidate

The C owner corrected the identified classic-function guard placements without changing the budget, ABI or callback behavior. `prv_socket_budget` now shuts down inside each failing branch entered under its required guard; `prv_http_start` and `onboard_network_start` unwind the exact failed creation/registration step once and preserve the original return error, with later steps skipped. JSON argument failures still publish length0, and service activation tracking is preserved on argument/clock/partial-write failures. Independent focused six-test regression (the three budget/close checks, JSON output guard, partial/overdue abandonment and all-maximum service body) passed after this correction.

A further concrete mismatch was found and corrected: generic `prv_response` had documented0-success semantics but manufactured ESP_FAIL after a successful send. It now returns the actual send result; only the direct SDK callbacks `prv_request`/`prv_error` map successful0 to the SDK's intentional close-control ESP_FAIL. Source comparison confirms identical observable closure/error propagation. No SDK ABI exception was expanded to generic helpers or vendor coding style; no further full-suite rerun was needed for that boundary-only mapping. Exhaustive actual SDK refusal/cleanup injections remain unexecuted.

Intermediate corrected artifacts129dc and781978 were not flashed while these mandatory code-rule findings were open. The latter's source/resource metadata was independently checked, but was not treated as final delivery evidence. The final source-level C-contract gate is PASS following the owner fixes; root still must confirm the final strict build/current artifact identity before the authorized APP experiment. Existing physical deadline failures and all outstanding qualification gaps remain unchanged.

## Socket-budget candidate measured with independent server-close observations

Root's next actual qualification is preserved under `work/onboard-network-evidence-20261208/qualification/`. All20 attempts returned200 with decoded JSON, no collection errors. The validator independently checked each saved raw body's hash and equality to its decoded snapshot, then passed all20 through the actual page validator. PC EOF observations were281/250/250ms, and do not by themselves determine ESP server-close age.

Root supplied25 complete decoded SDF records, no missing sequences, as `serial-socket-budget.txt`. Independent typed inspection is saved in `serial-socket-budget-inspection.json`. Cycles3043..5467, native_errors0, slow_reads1 and all timing/skipped/publish-drop counters0; the cumulative slow observation is retained, not erased. Reported SDK read732..765us and cycle746..782us remain admitted. The new server-clock fields show last successful close age245108us, maximum263863us and close_errors0. **The maximum exceeds250000us; this candidate fails even using the ESP clock.** A passing last close cannot override a failing since-boot maximum.

Collector review found a measurement limitation in its first PC timing implementation: Python3.11 Windows `monotonic_ns` uses GetTickCount64 with15.625ms resolution. Those PC observations are kept and labelled coarse; their exact250ms values are not proof of compliance. The collector was corrected to monotonic `perf_counter_ns`/QueryPerformanceCounter (reported resolution0.1us), including scheduling, and now persists its clock implementation/resolution. Offline collector-retention tests still pass. This observer correction does not change the independent ESP maximum263863us or reclassify any prior failure.

## Prospective termination reserve - approved G3/G4

After the repeated server-clock failure, root accepted an internal30000us termination reserve: activity budget220000us within the unchanged original250000us admission-to-close cap. This is a new bounded candidate, not an increase of the acceptance threshold. `onboard_socket_budget` subtracts the shared reserve before flooring milliseconds; remaining30000/30001/30999us all refuse data I/O,31000/31001us yield1ms, and250000us yields220ms. Idle expiry tests error clock or remaining<=the same reserve. Original deadline creation, saved close origin, acquisition, JSON/page and storage are unchanged.

The focused three-test budget/close suite passes the approved boundary vectors, partial-progress nonrenewal, unchanged230000us close-age origin, failures/saturation and concurrent diagnostic reading. Source review confirms the shared constant and independent original deadline; no second margin or timer is introduced. Collector-only three offline tests pass after the high-resolution PC-clock correction. No unchanged full suite was rerun for this candidate.

Root's numeric-rule audit also required a grouped source-only correction:32 literal-zero uses outside the user's explicit ret=0/ret==0/while(0) exceptions were replaced with the existing named signed zeros. An independent exact rescan of the eight owned C/H files found no remaining unapproved numeric literals. No vendor files, behavior, timing threshold or estimator parameter were changed. Final-source provenance must match the completed private rebuild before APP programming; previous actual images and failed timing evidence remain separate.

That final rebuild gate passed: root's sanitized metadata and exact source manifest are in `work/onboard-network-evidence-20261208/final/`. The validator independently hashed the manifest, verified every listed current source input and the unchanged page, and checked symbol totals. Final root artifactSHA is `50c93a281cc50f405e719be739a68e5e47aad32b0a672e4c51d64e2df05a201b`,829344bytes; sourceSHA `1d366f482e67e33eea278792433a4b7a52dcd094ebb3f2d9ff6fa60978ba5b37`, configuration hash unchanged. Own writable RAM8864/network2528 still meet20480/4096, including service stack/TCB and credential staging. Private configuration and binary were not accessed. Final strict build/format passed according to the owner/root evidence. The software/resource gate permits the authorized APP experiment; it does not turn the earlier server maximum263863us into a pass or predeclare the new candidate's hardware result.
