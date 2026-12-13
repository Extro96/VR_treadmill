# Independent AS5600 calibration validation — G6

Date: 2026-12-06. Validator: `calibration_validation`, independent of the C and Python owners. Scope: the isolated serial calibration bench and host analysis. No production source, acceptance threshold, COM3 state, sensor configuration or flash was changed by the validator.

Conclusion: **PASS for the scoped calibration tool**, including independent software checks and the short target RUN/EXPORT integration. State: **tested**, **validated**. Physical sensor accuracy, stationary noise qualification, production I2C acceptance and endurance remain outside this conclusion.

## Criteria and history

The oracle is the accepted [protocol 1](../testbench/as5600_calibration/protocol.md), including its dated first-retained-slot clarification. The first retained scheduled timestamp anchors the grid; only gaps between retained samples count as skips. Existing production requirements and historical I2C failures remain unchanged. In particular, native SDK failure and a successful transfer taking more than 2000 µs are separate observations. A calibration run is not proof of the production driver's 2000 µs admission criterion or of physical angular/acceleration accuracy.

The supplied project rules, `design-test-strategy` and canonical governance were read. No criterion was weakened or rewritten after a failure. The initial local clang18 attempt could not launch its configured MinGW linker because of Windows DLL relocation; the owner-specified native llvm-mingw compiler ran the same strict C11 public-API tests successfully. This was an environment failure, not a production defect. Review identified the skipped-counter wrap risk; the C owner added saturation/overflow rejection before completion. A later delivery check in the final repository failed because the test's staging-relative native-compiler lookup missed the tool and fell back to the SDK cross-clang on PATH. The test infrastructure now selects explicit `CALIBRATION_TEST_CC` first, then the known native llvm-mingw installation below the user's Documents/Codex directory, otherwise fails with a clear setup instruction; it never silently chooses SDK cross-clang. The corrected 12-test suite passed in plain PowerShell without a profile and with `CALIBRATION_TEST_CC` removed. The original delivery failure remains recorded here. The validator changed tests only.

## Executed software evidence

From the staging repository root, Python 3.11 in the pinned IDF environment:

```powershell
& C:/Espressif/tools/python/v6.1.1/venv/Scripts/python.exe -m unittest discover -s tests/calibration -v
& C:/Espressif/tools/python/v6.1.1/venv/Scripts/python.exe -m unittest discover -s tools/calibration -v
& C:/Espressif/tools/python/v6.1.1/venv/Scripts/python.exe testbench/as5600_calibration/tests/test_core.py C:/Users/{utilisateur}/Documents/Codex/work/treadmill-etape02/work/tools/llvm-mingw-20240619-ucrt-x86_64/bin/clang.exe
```

Results: **12 independent checks, 11 host component checks, 4 portable-C component checks PASS**. Independent C checks compile and load the actual `calibration_core.c` with `-std=c11 -Wall -Wextra -Werror -pedantic`. Set `CALIBRATION_TEST_CC` to the complete native host compiler path for another installation; this host's deterministic fallback is `~/Documents/Codex/work/treadmill-etape02/work/tools/llvm-mingw-20240619-ucrt-x86_64/bin/clang.exe`. Test definitions: [test_validation.py](../tests/calibration/test_validation.py).

Final G5 ESP-IDF 6.1.1 build succeeded with strict application warnings; the validator independently reran clang-format 21 dry-run/error checks for all four C files and verified every source-manifest input, manifest SHA and effective sdkconfig SHA against compiled provenance. The binary is 153,888 bytes, SHA256 `6d62d4bfb049284714e3357f8efc2792a754a00d04f87feda305d69e98246b99`; source identity `3cf8325aabcb423b37bc560978d2b10bdcbb2f697bbf809e331f3a6120c7608b`; effective config identity `abcab16d67f9bc8449fbc68227acab62c24b86163ee22ec44bb2acde4e27737a`. The local `testbench/as5600_calibration/build/implementation-evidence.json` retains the owner's ELF section inventory. SDK compatibility exceptions are narrow and documented in the firmware README, including vendor header treatment and the required `asm` spelling mapping; they do not disable application warnings.

| Risk | Independent evidence |
| --- | --- |
| Numeric metrics | Unsorted 101-value nearest-rank oracle: p50=51, p95=96, p99=100; empty subsets explicit. SDK durations 1999/2000/2001 µs separate strict >2000 success count from a 9000 µs native failure. |
| Stationary noise | Both 12-bit wrap directions yield spread 3 counts, population standard deviation and centered RMS √1.25, with exact degree conversion. MD/ML/MH fault combinations, both half-turn directions and moving declaration suppress noise. |
| Timing | Nonzero grid origin, exact skipped gaps, actual start intervals, lateness, deadline equality versus one µs overrun; scheduler selects latest due slot and saturates its uint32 skip output without wrapping. |
| Bounds and malformed data | 1/256 records, maximum run ID, integer overflow and boolean confusion, uint64 timestamp strings, invalid timestamp/order/grid, null failure outputs, wrong IDs, missing/duplicate/reordered samples, missing end, loss/truncation flags and reboot markers. Developer checks complement missing-field, malformed JSON, duplicate-key, NaN and line-length cases. |
| Command safety | Actual C parser: 79-byte payload including optional CR plus LF, one byte over limit, overflow in each field, binary/NUL/tab/newline/trailing input, null pointers, transactional rejection. Mock serial error sends one RUN, closes connection and preserves raw evidence without automatic retry. |
| Regressions | Developer host and portable C suites independently rerun; all pass. |

## Firmware review

Reviewed the public parser/scheduler and SDK binding against the frozen interface. One SDK main task owns the static context and retained records. UART output/flush happens before capture and after the last SDK transaction; native SDK logging remains enabled. Each observation performs exactly one STATUS/RAW three-byte combined read at 100 kHz with the 100 ms native wait. SDK failures export null raw/status; ESP_OK preserves actual status and masked 12-bit RAW without the production 2 ms rejection. `EXPORT` serializes immutable retained data and performs no I2C call. Invalid commands do not overwrite retained metadata. Overlong commands drain through LF. Busy input is flushed before the end marker.

The target inventory supplied by the owner is 10,376 bytes own writable static context, including 256 × 32-byte records, below 20 KiB. Bounded parser and transfer temporaries use the SDK main stack; its configured 3584 bytes and SDK UART/I2C/RTOS allocations are separately inventoried under D-09. No application allocator, task creation, VLA or recursion is present. Skipped-counter saturation or accumulation overflow terminates without retained completion. Runtime driver-init/UART failures cannot masquerade as a successful dataset. The parser arithmetic prevents uint32 overflow before multiplication.

## Short target integration

The root/COM3 owner supplied raw evidence for run `6120601`, 64 observations requested at 50 ms, `at_rest=false`, and a separate `EXPORT`. The validator independently parsed both raw files, compared the full begin/samples/end datasets for equality, checked captured source/config hashes against the verified build manifest, recomputed nearest-rank duration values directly from timestamp differences, and checked both stored analysis files against the result.

| Observation | Result |
| --- | --- |
| Completeness | 64 requested/retained; zero lost, truncation, reboots or skipped slots |
| Native SDK errors | 0/64 |
| SDK duration, µs | min/p50 706; p95 707; p99/max 1079 |
| Successful duration >2000 µs | 0 |
| Actual consecutive start intervals, µs | min 49988; max 50000 |
| Lateness, µs | min 3; max 15 |
| Deadline overruns | 0 |
| EXPORT | Exact immutable begin/samples/end equality; original timestamps retained |
| Noise | Unavailable: declared mobile; no stationary-noise conclusion |

Evidence: delivered `work/calibration-20261206/results/run-50ms/` and `export-50ms/` retain raw log, dataset, CSV and metrics; the original staging evidence remains in `work/calibration-evidence-20261206/run-50ms/` and `export-50ms/`. Run raw-log SHA256: `a26085fc6a308ab79df99a74a4aa13d3af4a8dd2d867c70aa95931130e041469`. Source and configuration identities match those recorded above. The target owner reports an app-only install at `0x10000` with verified write hash and restoration of the freshly backed-up current 1 MiB `as5600_test` app; the validator reviewed the successful `Hash of data verified` restore log. Restoration is independently verified: the fresh 1,048,576-byte readback from `0x10000` completed, and hashes of private `current-app-region.bin` and `restored-app-readback.bin` both equal SHA256 `ff3ec2998a0a62576f14a17aaf068d48978412828dcf8494b29c4e875c86ba77`. The readback log was reviewed; no COM3 operation was performed by the validator. Private backup images are not delivery artifacts.

## Remaining gaps

Source review does not inject native UART/I2C allocation/write/flush failures or execute all SDK fatal paths. SDK heap capability peaks/fragmentation, stack high-water, electrical pullups, magnet placement, clock accuracy, load/endurance, physical motion and acceleration reference remain unqualified. Short nominal target integration and synthetic fault tests do not close those gaps. Wi-Fi/HTTP saturation is outside this Wi-Fi-off tool's scope. Stationary mechanical runs, other sample periods and a motion-reference campaign remain future calibration work; this run provides no evidence that earlier production I2C criteria or failures changed state.
