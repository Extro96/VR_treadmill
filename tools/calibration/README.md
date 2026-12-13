# AS5600 serial calibration host

Python 3.11+; offline analysis uses only the standard library. Serial capture
uses the existing optional `pyserial` in the ESP-IDF environment. No dependency
installation, flashing, Wi-Fi access, or production configuration change is
performed. The frozen contract is
[`protocol.md`](../../testbench/as5600_calibration/protocol.md).
The host accepts legacy protocol 1 (capacity 256) and protocol 2 (capacity 2048).
Every CAL record in one capture must use the same schema; begin capacity/count
must match that schema. Saved legacy evidence is read without migration.
`analysis.json` reports the accepted begin schema. Nonprotocol `CALMEM` lines
remain in raw evidence and are ignored by this analyzer.

Run these PowerShell commands from the repository root. The specified ESP-IDF
Python already includes pyserial:

```powershell
$cal_python = 'C:\Espressif\tools\python\v6.1.1\venv\Scripts\python.exe'
& $cal_python tools/calibration/calibration.py --help
& $cal_python tools/calibration/calibration.py capture --port COM3 --run-id 1 --period-ms 50 --count 128 --at-rest --timeout 60 --output work/calibration/run-001
& $cal_python tools/calibration/calibration.py export --port COM3 --already-ready --timeout 60 --output work/calibration/export-001
& $cal_python tools/calibration/calibration.py capture --port COM3 --already-ready --run-id 2 --period-ms 10 --count 2048 --at-rest --timeout 600 --output work/calibration/long-100hz-001
& $cal_python tools/calibration/calibration.py analyze work/calibration/run-001/raw.log --output work/calibration/offline-001
& $cal_python -m unittest discover -s tools/calibration -p 'test_*.py' -v
& $cal_python -m compileall -q tools/calibration
```

Capture waits for a `ready` record before sending exactly one `RUN`. For an
already idle board whose initial ready line was emitted before connecting, add
`--already-ready` after confirming the board is idle. No command is retried.
`export` sends exactly one `EXPORT`, repeats the retained run, and does not
acquire another run. End is the readiness boundary for the next command.
Choose a fresh output directory for each command; existing directories are
rejected to avoid mixing artifacts from separate runs.

Initial defaults are a 50 ms scheduled period and 128 samples. Successful
commands print sample/native-error counts, SDK-duration p95/p99, actual start
period p50/min/max, and stationary fluctuation values or their ineligibility
reason. This offline characterization does not provide a true speed or
acceleration reference.

The port is opened with DTR and RTS configured false beforehand; the tool never
intentionally resets the target. Drivers/adapters can still glitch control lines
when opening a port. A timeout does not abort firmware acquisition. Do not send
another command until the firmware has completed and is idle. CLI exit status
is 0 for a valid complete dataset and 1 for capture, file, or protocol failure.
No device was accessed as part of the component checks.

`--timeout` bounds the entire serial operation (1..3600 seconds, default 60),
including readiness and acquisition. Before opening the serial port or sending
any RUN, the host requires at least the following conservative estimate, rounded
up to whole seconds:

`count * period_ms / 1000 + (count + 5) * 2048 * 10 / baud + 5`

This allows a nominal period per sample, maximum-length exported sample lines,
five maximum-length control/CALMEM lines, ten wire bits per byte (8N1), and a
five-second readiness/control margin. Defaults need 36 seconds, so the default
timeout is 60. At 115200 baud, 2048 samples/10 ms need 391 seconds by this
conservative rule; use 600 seconds, not 180. The start-to-start nominal span is
20.47 seconds; the timeout includes the subsequent export and is not the
commanded movement duration. SDK failures/logs and readiness delays may still
exceed this estimate; it is not a guaranteed SDK-fault wall-time bound. Requests
whose estimate exceeds either the supplied timeout or the 3600-second CLI
ceiling fail before opening the port. EXPORT has unknown retained count and
keeps its explicitly selected timeout without initiating RUN. Serial read
polling is 200 ms and command writes have a one-second timeout. Logs are limited
to 8 MiB; serial pending lines and CAL records are limited to 2048 bytes. Raw
bytes received before failure remain in `raw.log`. A failed capture produces no
valid dataset. Offline inputs are also bounded to 8 MiB. Non-CAL SDK logs can
coexist; boot markers during/after a run and unexpected readiness are rejected.

Successful output contains:

- `raw.log`: original bytes including SDK logs and CAL records.
- `dataset.json`: validated original begin/sample/end objects, preserving decimal
  timestamp strings, source/configuration SHA-256 metadata, and native errors.
- `samples.csv`: one retained sample per row; null raw/status fields are empty.
- `analysis.json`: exact nearest-rank p50/p95/p99/min/max and sample counts for SDK
  call durations (all/success/failure), native SDK error count/rate, separate
  successful duration >2000 us count, measured start intervals, lateness,
  deadline overrun count, and explicit completeness/loss/skips/reboot results.

`--manifest path/to/build-manifest.json` optionally attaches an external JSON
object and its SHA-256 to the dataset. For example, the object may contain
`{"artifact_sha256":"<64 hex digits>","artifact":"build/as5600_calibration.bin"}`.
The host records this provenance without attesting that a binary was flashed or
that it matches the target. Firmware source/config hashes are required; a binary
must not embed its own hash. No PC clock is subtracted from ESP timestamps.

Malformed JSON (including duplicate keys/NaN), boolean-as-integer values,
missing required fields/records, inconsistent run metadata, index/count/order,
timestamps outside uint64 decimal strings, impossible schedules, errors,
truncation, and loss invalidate the dataset. The first retained scheduled time
anchors the grid; `skipped_slots` must equal the omitted grid slots between
retained samples. A `RUN` response must match the requested parameters.

Stationary noise is available only for complete at-rest runs with every SDK
call successful and magnetic status MD1/ML0/MH0. Samples unwrap using shortest
12-bit deltas; an exact half-turn makes noise unavailable. Spread, population
standard deviation and RMS about the mean are reported in raw counts and
degrees (360/4096 per count). The RMS is centered fluctuation, not absolute
angle RMS. These are **observed stationary fluctuations**, not metrological
accuracy or acceleration calibration. Slow ESP_OK reads remain successes.
None of these results automatically changes production thresholds.

There was no pre-existing Python packaging, formatter, lint, or type-checker
configuration in this repository at implementation time. The component checks
use unittest and compileall; no tooling dependency is added. Rollback consists
of removing `tools/calibration/`; generated capture directories are separate
operator evidence and need not be deleted.

## Sequenced UDP bench capture

Run the headless collector against an ESP32 with the experimental UDP profile.
Replace the example address with the ESP32 address on the same local network
and choose new output paths.

```powershell
python tools/calibration/collect_udp.py --device 10.20.55.119 --seconds 66 --output udp-summary.json --trace udp-arrivals.jsonl
```

The collector sends `US01` to UDP port 8082 from the receive socket and
refreshes the subscription once per second. It filters responses by device
address and port. Each `UD01` datagram carries a boot session and one numbered
CAP1 attempt. The optional JSON Lines trace preserves PC arrival order.

Use the per-session `missing`, `reordered_unique`, `recovered_gaps`, and
`duplicates` counts to characterize reception. A recovered gap is counted as
reordering and excluded from the final missing count. The default denominator
is the span between the lowest and highest sequence observed in a session.
Use `--expected-first` and `--expected-last` only with independent emitter
bounds from a controlled single-session trial. Gaps between captures measure
silence at the PC. They do not measure one-way latency or locate a loss at
the radio, the sender, or the receiving host. Invalid sensor attempts and
skipped acquisition slots reported by received rows have separate counters.

For comparison with TCP, run both collectors for the same duration, Wi-Fi
path and load. Compare the longest interior gap as well as startup and
end-of-run silence. The CAP1 HTTP archive is available with the UDP profile.
