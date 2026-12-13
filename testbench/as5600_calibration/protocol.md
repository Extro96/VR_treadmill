# AS5600 calibration bench — protocols 1 and 2

Current firmware contract: protocol 2, specified in the prospective amendment below. Protocol 1 remains the historical 256-record baseline and must remain readable by the host. Its original budgets and results are not retroactively reclassified.

Accepted G3/G4 on 2026-12-06 from `calibration_design`. This isolated tool characterizes transport and sampling; it does not change production acceptance criteria or prove angular/acceleration accuracy. The working `2026-12-06/j/outputs/as5600_test` stays untouched.

## Ownership

- Embedded C specialist: testbench/as5600_calibration/, excluding this frozen protocol document; source, config, build, static-memory inventory and component checks.
- Python specialist: tools/calibration/; collector, analyzer, CSV/JSON export and developer tests.
- Independent tester: tests/calibration/ and docs/calibration-validation.md; protocol/metrics and target review.
- Root: this protocol, docs/calibration-banc.md, decisions and scoped delivery.
- No recursive delegation, no production POC changes, no credentials required.

## Firmware baseline

ESP-IDF 6.1.1; classic esp32; CPU160MHz; tick100Hz; SDK main task core0/priority1. GPIO21 SDA/22 SCL, address0x36, filter7, internal pullups ON,100kHz, SDK wait100ms. One transaction reads 3 bytes starting0x0B (STATUS, RAW high, RAW low). No retries, OTP/configuration writes, filters or estimator. Wi-Fi OFF explicitly. Fixed application storage, at most256 records, own static writable storage below20KiB; SDK main stack/resources inventoried separately under D09.

Scheduling is `absolute_grid_no_catchup`, unlike the reference's post-read wait. First scheduled timestamp is selected after the begin record has been sent/flushed. At each iteration choose the latest due grid slot, account skipped slots, never issue a catch-up burst. Record scheduled/start/end SDK-call timestamps. Native SDK logging remains enabled; measured duration includes SDK execution/logging and is not wire time. Application UART output only before and after the entire capture.

## Commands

ASCII lines, CRLF or LF, bounded80 bytes including terminator. Space-separated tokens:

`RUN <run_id> <period_ms> <count> <at_rest>`

run_id uint32; period_ms10..5000; count1..256; at_rest0 or1. Validate all fields, overflow, token count and complete line before any mutation. Reject unsupported input with structured error; overlong lines discarded through newline. No auto retry. During capture input is ignored/drained before returning ready. `EXPORT` repeats the retained immutable run or errors if none. Host waits end before another command; EXPORT must not repeat I2C acquisition.

## Responses

One ASCII JSON object per line prefixed `CAL `; `schema:1`, `type:ready|begin|sample|end|error`. Maximum line2048 bytes. Non-CAL SDK logs may coexist. No bare application printf inside the capture. A missing/malformed CAL record, duplicate/missing sample or end invalidates the dataset.

`ready`: schema,type; optional fixed firmware identifier.

`begin`: schema,type,run_id,period_ms,count,at_rest (boolean),capacity (256),schedule (`absolute_grid_no_catchup`),wifi (false),sdk_version (string),cpu_mhz,tick_hz,core,priority,bus_hz (100000),timeout_ms (100),internal_pullup (true),source_sha256,sdkconfig_sha256. Hashes are lowercase/uppercase64 hex and identify the compiled source/configuration. Do not embed a binary's own SHA into itself; an optional host build manifest supplies artifact SHA separately. Source/config hash generation must re-run if inputs change.

`sample`: schema,type,run_id,index (0-based),scheduled_us,start_us,end_us (uint64 decimal strings),native_error (int32),raw (0..4095 or null),status (uint8 or null). SDK failure => raw/status null. SDK success exposes actual bytes regardless of the old application's2ms rejection threshold. Native error and a successful-but-slow transfer are separate results.

`end`: schema,type,run_id,requested,retained,lost,truncated (boolean),complete (boolean),skipped_slots (uint32). At normal bounded completion requested=retained=N, lost=0, truncated=false, complete=true. End indicates ready for another command; an extra ready is optional. No truncated data presented as complete.

`error`: schema,type,code (fixed string); no user input or secrets echoed. Fixed closed codes may be documented by firmware owner; collector must reject errors as failed captures, not valid datasets.

## Offline metrics

Keep raw logs plus structured dataset and CSV. No mixing PC wall clock with ESP timestamps. Exact nearest-rank p50/p95/p99/min/max for SDK durations, separately all/success/failure; SDK error count/rate; SDK-success duration>2000us separately. Actual intervals use consecutive start timestamps, lateness=start-scheduled, end>scheduled+period reports deadline overrun. Retained/dropped/skipped/reboots/truncation explicit. Reject timestamp/order/index/count inconsistency.

Noise only for at_rest=true, a complete dataset with every SDK success and magnetic status MD1/ML0/MH0. Unwrap12bit shortest deltas, reject half-turn ambiguity, report raw-count spread/stddev/RMS and degrees. Label observed stationary fluctuation, not calibrated sensor accuracy or acceleration reference. No noise number for moving/invalid/magnet-fault cases. No automatic production configuration changes.

## Validation and rollback

Firmware strict C11 warnings and clang-format>=15; fixed buffers, parsing arithmetic, static-memory map. Host stdlib implementation and independent fixtures cover numeric boundaries, counts, truncation, duplicate/index errors, failures, timestamps, wrap and metrics. Short physical run only if COM3 identified and a fresh verified backup of the CURRENT working firmware/layout exists. Never restore an older presumed image. Flash APP only if current boot/partition compatible and backed up, verify exact readback. Otherwise prepare everything without flashing and state the gap. No change to source project used as reference.

## Integration clarification — 2026-12-06

The first retained scheduled_us establishes the grid origin. skipped_slots counts omitted grid slots only between retained samples: sum((scheduled[i]-scheduled[i-1])/period_us - 1). Do not count unobservable slots before the first retained timestamp. Scheduled timestamps remain on that grid, and start >= scheduled. The counter is cross-checked by the host; no value may wrap.


## Prospective protocol 2 amendment — accepted 2026-12-06

Authority: root accepts calibration_design G2 and calibration_v2_plan G4 within the user's explicit instruction to increase static capture capacity and continue this work. Existing production POC requirements, sensor admission thresholds and estimator parameters do not change.

Protocol 2 firmware retains 2048 records in static application-owned RAM. Each record remains 32 bytes; predicted own writable context is 67720 bytes (65536 records +2184 other). The new bench-only ceiling is 68 KiB (69632 bytes), enforced at compile time and checked in the complete ELF/map. Protocol 1 had 256 records and a ceiling of 20 KiB; those remain the historical criterion and results. Neither ceiling grants application allocation, PSRAM dependence, a new task, streaming or changes to SDK ownership under D09.

All protocol-2 records, including ready/error/begin/sample/end, use schema=2. Begin capacity=2048; RUN count is 1..2048. All other acquisition, timestamp, error, completeness and scheduling semantics remain unchanged. Version and capacity are explicit, not inferred from count. A host must accept legacy {schema:1, capacity:256, count:1..256} and new {schema:2, capacity:2048, count:1..2048}, rejecting unknown versions, cross-version records within a run, inconsistent capacity, booleans as integers and all prior malformed/truncated cases. No migration or rewrite of saved legacy evidence.

Unchanged fixed bounds: 80-byte command line, 2048-byte JSON line and 8 MiB host raw log. Long commands use explicit period=10 ms,count=2048,timeout=600 s; sampling covers 20.47 s between first and last starts, followed by a serial export. Timeout is not the commanded movement duration. The Python owner preflights RUN before writing/opening the port against nominal acquisition plus conservative export based on line limit, count and actual baud, control records and a documented margin. Reject requests whose estimated minimum timeout exceeds the supplied timeout or the 3600 s CLI ceiling. The estimate does not guarantee SDK/error-log wall time; timeout still fails boundedly and retains partial raw evidence, with no retry. EXPORT cannot know retained count before response; it remains explicitly bounded by the chosen timeout.

Bounded nonprotocol `CALMEM {...}` lines reuse the existing output buffer immediately before begin and after the last stored SDK end timestamp, outside timed acquisition. Fields: run_id, phase=before|after, free/minimum/largest byte values for the same MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT mask, and main-task stack high-water with explicit byte units. These are sequential observations, not an atomic snapshot, per-component quota or endurance qualification. Heap minimum is since boot and stack high-water is observed minimum unused stack. No allocator, task, queue or timing-loop measurement is added.

G4 owners: embedded_c_developer owns testbench/as5600_calibration except this contract; python_developer owns tools/calibration and serial integration; tester owns tests/calibration and docs/calibration-v2-validation.md; root owns this contract, docs/calibration-banc.md, docs/calibration-100hz.md, and scoped delivery. No recursive delegation. Each owner provides component checks; independent validation covers maximum/one-past, schema1 regression, mixed versions, missing record2048, duplicates, timeout preflight/no RUN, nominal target capture and immutable EXPORT. Build must retain strict C11 warnings/formatting and measure full memory regions plus SDK metrics.

Deployment follows the user's instruction to stop unnecessary board readbacks/restoration. Preserve old sources and cached binaries; update host first, then APP only at the already-identified factory offset0x10000 within1MiB after software/ELF gates pass. No automatic fresh board backup, explicit flash readback or restoration. Normal write-tool integrity checking remains part of programming. Leave the calibration firmware installed. A firmware rollback is explicit and only on a demonstrated need. No bootloader, partition table, NVS, global erase, OTP or eFuse writes.

Stop/reopen G1-G4 if the ELF cannot link within region budgets, runtime margins indicate exhaustion, a protocol integration failure requires streaming/new task/scheduling changes, or rollback safety changes. Do not mask failures by adjusting timeouts or capacities without new evidence and an accepted decision.
