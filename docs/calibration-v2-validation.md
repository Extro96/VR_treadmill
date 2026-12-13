# Independent calibration protocol 2 validation — G6

Date: 2026-12-06. Validator: `calibration_validation`, independent of the C and Python owners. Conclusion: **PASS for the scoped protocol2 calibration tool**, including software, final ELF and maximum-capacity target RUN/EXPORT integration. State: **tested**, **validated**. The actual-core diagnostic replay succeeds; the recorded sequence does **not** establish a final confirmed stop. This physical calibration gap does not invalidate the tool protocol. This report does not replace or rewrite the [protocol 1 report](calibration-validation.md).

## Prospective criteria and scope

The accepted [protocol amendment](../testbench/as5600_calibration/protocol.md) explicitly changes only the standalone bench: schema 2, maximum 2048 retained records, own writable ceiling 68 KiB. Historical schema 1 remains maximum 256 records under its original 20 KiB ceiling. This prospective capacity decision does not reclassify earlier tests or change production I2C admission, noise, estimator, angular accuracy or acceleration criteria. No allocation, PSRAM, task, streaming or scheduling exception is introduced.

The validator owns tests and this report only; no production fix or COM3 operation was performed. Deployment/readback/restore follows the new accepted instruction: root writes APP only after software gates, relies on normal write-tool integrity checking, leaves the new bench installed and preserves cached rollback artifacts. A new readback or restoration is not required by this amendment.

## Software evidence

From the staging repository root, plain PowerShell without a profile and with `CALIBRATION_TEST_CC` removed:

```powershell
& C:/Espressif/tools/python/v6.1.1/venv/Scripts/python.exe -m unittest discover -s tests/calibration -v
& C:/Espressif/tools/python/v6.1.1/venv/Scripts/python.exe -m unittest discover -s tools/calibration -q
& C:/Espressif/tools/python/v6.1.1/venv/Scripts/python.exe testbench/as5600_calibration/tests/test_core.py C:/Users/{utilisateur}/Documents/Codex/work/treadmill-etape02/work/tools/llvm-mingw-20240619-ucrt-x86_64/bin/clang.exe
```

Results: **18 independent tests, 17 host component tests and 4 portable-C component tests PASS**. Independent C tests compile and load the real public parser/scheduler with strict C11 warnings using a native host compiler, without selecting SDK cross-clang from PATH. Independent definitions: [test_v2_validation.py](../tests/calibration/test_v2_validation.py), [test_validation.py](../tests/calibration/test_validation.py).

| Risk | Evidence |
| --- | --- |
| Explicit capacity/version | Accept schema1 counts 1/256 and schema2 counts 1/2048; reject schema1 257 and schema2 2049, mismatched capacities, booleans and unknown/mixed schemas. |
| Final retained record | Reject missing sample2048, missing end, duplicate middle sample and changed schema at begin/first/final/end. Prior order, timestamp, failure-null, noise and numerical regressions still pass. |
| Firmware parser | Actual C API accepts 2048, rejects 2049 transactionally; all previous overflow/80-byte line/binary/null/no-catchup checks retained. |
| Preflight and serial safety | Reject 2048×10ms with timeout180s and 2048×5000ms with timeout3600s before even constructing Serial. A maximum-N mock RUN with timeout600s and EXPORT yield identical full datasets and preserve raw CALMEM lines. No automatic retry. |
| Legacy evidence | All seven actual `work/calibration/*/raw.log` files parse as schema1 under the new host; their raw bytes remain unchanged. No saved evidence is migrated or rewritten. |

The RUN estimate is rounded upward from N nominal periods plus `(N+5) × 2048 bytes × 10 bits/byte / baud` and a five-second margin. For 2048×10ms at115200 baud it is391s, so600s passes and180s is rejected. It remains a conservative nominal export budget rather than a guarantee against SDK failures/logging delay. EXPORT is bounded by the selected timeout because its retained count is unknown before the response. The existing serial-error fixture now supplies600s so it reaches the intended post-preflight rejection path; the new test proves preflight refusal separately.

One developer test initially expected error wording `mixed` after changing the begin schema while leaving its capacity invalid. The host correctly rejected earlier with `invalid integer capacity`. The owner corrected the fixture's capacity to exercise the intended later mixed-schema rejection; the required invalid-input rejection was preserved, no production workaround was made, and the complete17-test rerun passed. This history does not convert an actual protocol failure into success.

## Source review and remaining checks

Reviewed the schema2 emission, fixed2048×32-byte record storage and68KiB compile assertion. CALMEM reuses the output buffer, reads free/minimum/largest heap for the same `MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT` mask and main-task stack high-water, before begin and after capture returns. SDK6.1.1 `freertos/task.h` explicitly defines this stack high-water in bytes. These sequential observations occur outside the timed SDK calls and are not atomic quotas or endurance evidence. The UART/I2C transaction, no-catchup grid, native errors/null values, ownership and immutable EXPORT remain unchanged. clang-format21 dry-run/error checks for all four C files passed.

## Final build and static-memory evidence

Final pinned SDK6.1.1 strict C11 build passed. The owner reports no compiler warnings, with only SDK Kconfig notices. The validator independently checked every current source-manifest input, source/config/binary hashes, all allocated ELF sections using pyelftools, and the actual `context` symbol using target `nm`. The initial sandbox launch of target `nm` failed with Windows DLL relocation; the same read-only command succeeded with the sandbox override. This environment failure did not change firmware or acceptance criteria.

| Identity or region | Final evidence |
| --- | --- |
| Binary | 154400 bytes; SHA256 `2686b055798d881cad1e2a6474be21e0e88975242d7300258dd92b26280e1509` |
| Source | SHA256 `36a923ea9fb978d7f9154a0df5966b71318bd7bccb55a38c5d5d3d4f981ad9ed` |
| Effective sdkconfig | SHA256 `abcab16d67f9bc8449fbc68227acab62c24b86163ee22ec44bb2acde4e27737a` |
| Own context | 67720 bytes, including65536 bytes of records; ceiling69632 bytes |
| DRAM | 80666/180736 bytes used;100070 free in link-region inventory |
| IRAM | 41551/131072 bytes used;89521 free |
| RTC SLOW | 64/8192 bytes used |
| SDK main stack | Configured3584 bytes, separate SDK-owned runtime resource |

All `SHF_ALLOC` sections exactly match `build/implementation-evidence.json`, including data/BSS/noinit, vectors/text, flash appdesc/rodata/tdata/text and RTC reservations. The link-region free values are not runtime SDK heap or fragmentation measurements. `CONFIG_SPIRAM` and support remain disabled. The APP fits the already-identified1MiB factory partition. Complete ELF/layout evidence is retained in the local build inventory; there is no new bootloader or partition-layout dependency.

## Maximum-capacity target evidence

Root performed the authorized APP-only install at `0x10000`; `install.log` reports154400 bytes written and `Hash of data verified`. No fresh board backup, explicit flash readback or restoration was performed for this update. The new bench remains installed. The validator performed no COM3 operation.

The validator independently strict-parsed smoke run2001 (8 samples), manual-motion run2002 (2048 samples at10ms, `at_rest=false`) and its completed `EXPORT`. Source/config identities match the verified build. Every saved dataset and analysis matches reparsing/recalculation; duration nearest-rank quantiles were also recomputed directly from recorded timestamps. All begin/sample/end data in EXPORT equal the original run exactly, including timestamps. EXPORT has no new CALMEM observations.

| Long-run observation | Result |
| --- | --- |
| Retained / requested | 2048 /2048; complete, no loss, truncation or reboot |
| SDK errors / successful durations >2000µs | 0 /0 |
| SDK duration, µs | min/p50=710; p95/p99=711; max=724 |
| Consecutive start intervals, µs | min9999; p50=10000; max10001 |
| Lateness, µs | 3..4 |
| Skipped slots / deadline overruns | 0 /0 |
| Span between first/last completion | 20469986µs |
| Stationary noise | Unavailable: declared mobile |

Both long-run CALMEM observations are typed integer values with matching run_id, phases before/after, explicit byte units and the exact internal8-bit heap mask: free232828, since-boot minimum232828, largest block110592, main-stack high-water3204 bytes. Smoke has the same heap values and stack high-water3284 before/3204 after. Source review confirms measurement outside capture; raw ordering is before→begin→after→sample export→end because sample lines are emitted only after acquisition. Thus the after line preceding the first sample line is expected and does not place it inside acquisition. The stable observations show no exhaustion in these runs; they are sequential observations, not component quotas, simultaneous snapshots, worst-case heap peaks or endurance qualification.

Delivered evidence is under `work/calibration-v2-20261206/results/{smoke,rotation-100hz-001,export-100hz-001}/`; original staging evidence remains `work/calibration-v2-evidence-20261206/`. Raw-log SHA256 values:

- Smoke: `99b9f8b84a889d363e7c065cea3dfa721320ac04b8075ef0112ef66aa54b5b0c`.
- Long RUN: `35786bd4526925d64cc668627f29bd917e12ed7b44dfe7e323e2a9b7a911083e`.
- EXPORT: `9a58042e5c53aa3ecbd86017a6f8ebc209a6492cf5092fe8598b52e8bd09c261`.

## Diagnostic replay through actual rotation_core

`replay_check.py` compiles the existing, unchanged `firmware/components/rotation_core/rotation_core.c` as a native DLL with strict C11 warnings and calls its public API through ctypes. No C helper, generated signal, Python estimator, resampling, production change or parameter adjustment is used. It reads the live `target_profile` initializer and its named constants from repository sources, records their SHA256, and preserves the immutable profile for the full session. It feeds each actual completion `end_us`, measured `end_us-start_us`, raw angle and same-call STATUS. Optional gain/magnitude were not measured, so `quality_present=false`; no invented quality measurement is supplied.

The hostABI is Windows x64 cdecl, pointers8 bytes, bool1 byte. Clang's actual record-layout dump verifies every public field offset, size and alignment: config80/align4, sample16/align8, diagnostic24/align8, result40/align8. The actual context is496/align8 and is held opaquely in aligned768-byte storage; its internal layout is not duplicated. This is native execution of the portable core, not target instruction/timing validation.

The live profile is window8, acceleration separation100ms/max age250ms, max sample gap20ms, speed sign+1/slack0, maximum3600°/s, stop/resume3/6°/s, phase enter/exit60/30°/s², stop hold200ms and phase hold100ms. Its bus fields remain the current production profile400kHz/1ms; the replay performs no bus access and does not reinterpret the physical capture's100kHz/100ms transport as that production configuration. The recorded same-call STATUS is fresher than a separately scheduled production diagnostic; that distinction remains explicit.

| Actual C replay result | Observation |
| --- | --- |
| Admitted / errors | 2048 /0 |
| Angle / speed valid samples | 2048 /2040; first8 samples lack a full velocity window |
| Acceleration valid / newly updated samples | 2019 /198 |
| C phase counts | WARMUP714, STOPPED894, ACCELERATING84, DECELERATING103, STEADY253; no REVERSING or INVALID |
| Maximum absolute speed | 166.994°/s, signed range−166.994..0°/s |
| Maximum absolute acceleration | 659.190°/s², signed range−659.190..637.200°/s² |
| Last sample | STEADY, speed−10.986°/s, acceleration0; final confirmed stop=false |

Phases are the C core's own classification using rate of change of speed magnitude; they are not inferred from the sign of signed acceleration. WARMUP is a qualification state and can coexist with valid numerical derivatives;714 WARMUP phase samples do not imply714 missing velocities. Relative to the first completion, the initial STOPPED transition occurs at0.289986s, ends at9.229987s, the first ACCELERATING transition is11.059986s, first DECELERATING12.169987s, and final STEADY17.949986s. All30 transition entries (initial state plus29 changes), their sample indices and timestamps are recorded in `replay.json`; every sample and independent validity flag is retained in `replay.csv`.

The final-rest cue is not confirmed by the captured trace: its last21 samples span199999µs and RAW continues from2577 to2550; the equal-RAW suffix is only one sample, giving no positive stationary duration. The last speed magnitude10.986°/s exceeds the3°/s stop threshold. Therefore the earlier STOPPED interval is proven, while a final stop, a reversal and a metrologically referenced acceleration remain unqualified. No threshold was lowered or synthetic tail appended to create those outcomes.

Delivered diagnostic artifacts are directly under `work/calibration-v2-20261206/`: `replay_check.py`, `replay.csv`, `replay.json` and `rotation_core_replay.dll`. To reproduce, run the script with the pinned Python and optional `--input <raw.log>`; the default recognizes both staging and delivered `results/rotation-100hz-001/raw.log` layouts. The known native compiler can be overridden with `CALIBRATION_TEST_CC`. It recompiles only the existing core and writes its local diagnostic outputs. JSON records core/profile/input hashes and ABI checks for audit.

## Remaining gaps

Final-rest qualification needs another trace with a measured stationary ending; the user's movement cue alone does not establish it. This run does not qualify both rotation directions or calibrated angular/acceleration accuracy. Allocation-failure injections into SDK internals, heap peaks/fragmentation, stack worst cases, Wi-Fi/HTTP load, electrical timing and endurance remain open. No earlier production acceptance result is reclassified by this tool validation or diagnostic replay.
