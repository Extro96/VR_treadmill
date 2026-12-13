"""Serial-only AS5600 protocol-1/2 capture and offline analysis (Python 3.11+)."""

from __future__ import annotations

import argparse
import csv
import hashlib
import json
import math
from pathlib import Path
import re
import statistics
import sys
import time
from typing import Any

MAX_LOG_BYTES = 8 * 1024 * 1024
MAX_LINE_BYTES = 2048
UINT64_MAX = (1 << 64) - 1
SCHEMA_CAPACITIES = {1: 256, 2: 2048}
MAX_TIMEOUT_SECONDS = 3600
CONTROL_LINE_ALLOWANCE = 5
TIMEOUT_MARGIN_SECONDS = 5


class ProtocolError(ValueError):
    """The input cannot represent a complete supported calibration dataset."""


def integer(obj: dict[str, Any], key: str, low: int, high: int) -> int:
    value = obj.get(key)
    if type(value) is not int or not low <= value <= high:
        raise ProtocolError(f"invalid integer {key}")
    return value


def boolean(obj: dict[str, Any], key: str, expected: bool | None = None) -> bool:
    value = obj.get(key)
    if type(value) is not bool or (expected is not None and value != expected):
        raise ProtocolError(f"invalid boolean {key}")
    return value


def timestamp(obj: dict[str, Any], key: str) -> int:
    value = obj.get(key)
    if not isinstance(value, str) or re.fullmatch(r"[0-9]{1,20}", value) is None:
        raise ProtocolError(f"invalid timestamp {key}")
    result = int(value)
    if result > UINT64_MAX:
        raise ProtocolError(f"timestamp overflow {key}")
    return result


def unique_object(pairs: list[tuple[str, Any]]) -> dict[str, Any]:
    result: dict[str, Any] = {}
    for key, value in pairs:
        if key in result:
            raise ProtocolError(f"duplicate JSON key {key}")
        result[key] = value
    return result


def reject_constant(value: str) -> None:
    raise ProtocolError(f"non-JSON numeric constant {value}")


def parse_record(line: bytes) -> dict[str, Any] | None:
    if not line.startswith(b"CAL "):
        return None
    if len(line) > MAX_LINE_BYTES or not line.endswith(b"\n"):
        raise ProtocolError("overlong or unterminated CAL record")
    try:
        obj = json.loads(line[4:].decode("ascii"), object_pairs_hook=unique_object,
                         parse_constant=reject_constant)
    except (UnicodeError, ValueError) as exc:
        raise ProtocolError(f"malformed CAL JSON: {exc}") from exc
    if not isinstance(obj, dict):
        raise ProtocolError("CAL record must be an object")
    integer(obj, "schema", 1, 2)
    if obj.get("type") not in ("ready", "begin", "sample", "end", "error"):
        raise ProtocolError("unknown record type")
    return obj


def parse_dataset(raw: bytes) -> dict[str, Any]:
    if len(raw) > MAX_LOG_BYTES:
        raise ProtocolError("raw log exceeds 8 MiB limit")
    begin: dict[str, Any] | None = None
    end: dict[str, Any] | None = None
    samples: list[dict[str, Any]] = []
    ready_seen = False
    skipped = 0
    previous: tuple[int, int, int] | None = None
    schema: int | None = None
    for line in raw.splitlines(keepends=True):
        record = parse_record(line)
        if record is None:
            if begin is not None and line.lstrip().startswith((b"rst:", b"ESP-ROM:", b"ets ")):
                raise ProtocolError("boot marker during/after run")
            continue
        if schema is not None and record["schema"] != schema:
            raise ProtocolError("mixed protocol schemas")
        schema = record["schema"]
        kind = record["type"]
        if kind == "error":
            raise ProtocolError("device reported error")
        if kind == "ready":
            if (begin is not None and end is None) or ready_seen:
                raise ProtocolError("unexpected ready/reboot")
            ready_seen = True
            continue
        if kind == "begin":
            if begin is not None:
                raise ProtocolError("duplicate begin/reboot")
            begin = record
            ready_seen = False
            integer(begin, "run_id", 0, (1 << 32) - 1)
            integer(begin, "period_ms", 10, 5000)
            capacity = SCHEMA_CAPACITIES[begin["schema"]]
            integer(begin, "count", 1, capacity)
            boolean(begin, "at_rest")
            for key, expected in {"capacity": capacity, "cpu_mhz": 160, "tick_hz": 100,
                                  "core": 0, "priority": 1, "bus_hz": 100000,
                                  "timeout_ms": 100}.items():
                integer(begin, key, expected, expected)
            boolean(begin, "wifi", False)
            boolean(begin, "internal_pullup", True)
            if begin.get("schedule") != "absolute_grid_no_catchup":
                raise ProtocolError("unsupported schedule")
            if not isinstance(begin.get("sdk_version"), str) or not begin["sdk_version"]:
                raise ProtocolError("missing SDK version")
            for key in ("source_sha256", "sdkconfig_sha256"):
                if not isinstance(begin.get(key), str) or re.fullmatch(
                    r"[a-fA-F0-9]{64}", begin[key]
                ) is None:
                    raise ProtocolError(f"invalid {key}")
            continue
        if begin is None or end is not None:
            raise ProtocolError("record out of order")
        integer(record, "run_id", begin["run_id"], begin["run_id"])
        if kind == "sample":
            integer(record, "index", len(samples), len(samples))
            if len(samples) >= begin["count"]:
                raise ProtocolError("too many samples")
            scheduled, start, finish = (timestamp(record, key) for key in
                                        ("scheduled_us", "start_us", "end_us"))
            if not scheduled <= start <= finish:
                raise ProtocolError("timestamp ordering")
            period = begin["period_ms"] * 1000
            if previous is not None:
                delta = scheduled - previous[0]
                if delta < period or delta % period or start < previous[2]:
                    raise ProtocolError("inconsistent schedule/start ordering")
                skipped += delta // period - 1
            previous = scheduled, start, finish
            error = integer(record, "native_error", -(1 << 31), (1 << 31) - 1)
            if error == 0:
                integer(record, "raw", 0, 4095)
                integer(record, "status", 0, 255)
            elif ("raw" not in record or "status" not in record or
                  record["raw"] is not None or record["status"] is not None):
                raise ProtocolError("failed SDK call must have null raw/status")
            samples.append(record)
        elif kind == "end":
            count = begin["count"]
            for key in ("requested", "retained"):
                integer(record, key, count, count)
            integer(record, "lost", 0, 0)
            if integer(record, "skipped_slots", 0, (1 << 32) - 1) != skipped:
                raise ProtocolError("skipped slot count inconsistent with grid")
            boolean(record, "truncated", False)
            boolean(record, "complete", True)
            if len(samples) != count:
                raise ProtocolError("missing samples")
            end = record
    if begin is None or end is None:
        raise ProtocolError("missing begin/end; truncated capture")
    return {"begin": begin, "samples": samples, "end": end}


def summary(values: list[int]) -> dict[str, int | None]:
    ordered = sorted(values)
    result: dict[str, int | None] = {"count": len(values)}
    for name, fraction in (("min", 0), ("p50", .50), ("p95", .95),
                           ("p99", .99), ("max", 1)):
        result[name] = ordered[max(0, math.ceil(len(values) * fraction) - 1)] if values else None
    return result


def analyze(dataset: dict[str, Any]) -> dict[str, Any]:
    begin, samples, end = dataset["begin"], dataset["samples"], dataset["end"]
    durations = [int(s["end_us"]) - int(s["start_us"]) for s in samples]
    errors = sum(s["native_error"] != 0 for s in samples)
    starts = [int(s["start_us"]) for s in samples]
    result: dict[str, Any] = {
        "schema": begin["schema"], "run_id": begin["run_id"],
        "sdk_duration_us": {
            "all": summary(durations),
            "success": summary([d for d, s in zip(durations, samples) if s["native_error"] == 0]),
            "failure": summary([d for d, s in zip(durations, samples) if s["native_error"] != 0]),
        },
        "native_error_count": errors, "native_error_rate": errors / len(samples),
        "successful_duration_gt_2000_us_count": sum(
            d > 2000 and s["native_error"] == 0 for d, s in zip(durations, samples)),
        "start_interval_us": summary([b - a for a, b in zip(starts, starts[1:])]),
        "lateness_us": summary([int(s["start_us"]) - int(s["scheduled_us"]) for s in samples]),
        "deadline_overrun_count": sum(int(s["end_us"]) > int(s["scheduled_us"]) +
                                      begin["period_ms"] * 1000 for s in samples),
        "requested": end["requested"], "retained": end["retained"], "lost": end["lost"],
        "complete": True,
        "skipped_slots": end["skipped_slots"], "truncated": False, "reboots": 0,
        "noise": None, "noise_unavailable_reason": None,
    }
    if not begin["at_rest"]:
        result["noise_unavailable_reason"] = "moving run"
    elif errors:
        result["noise_unavailable_reason"] = "SDK failures"
    elif any(s["status"] & 0x38 != 0x20 for s in samples):
        result["noise_unavailable_reason"] = "magnetic status requires MD1/ML0/MH0"
    else:
        unwrapped = [samples[0]["raw"]]
        for prior, current in zip(samples, samples[1:]):
            delta = (current["raw"] - prior["raw"]) % 4096
            if delta == 2048:
                result["noise_unavailable_reason"] = "ambiguous half-turn delta"
                break
            unwrapped.append(unwrapped[-1] + (delta - 4096 if delta > 2048 else delta))
        else:
            mean = statistics.mean(unwrapped)
            rms = math.sqrt(sum((value - mean) ** 2 for value in unwrapped) / len(unwrapped))
            counts = {"spread": max(unwrapped) - min(unwrapped),
                      "population_stddev": statistics.pstdev(unwrapped), "rms_about_mean": rms}
            result["noise"] = {
                "label": "observed stationary fluctuation; not calibrated accuracy or acceleration",
                "raw_counts": counts,
                "degrees": {key: value * 360 / 4096 for key, value in counts.items()},
            }
    return result


def write_outputs(raw: bytes, output: Path, manifest: Path | None = None) -> None:
    output.mkdir(parents=True, exist_ok=True)
    (output / "raw.log").write_bytes(raw)
    dataset = parse_dataset(raw)
    if manifest is not None:
        content = manifest.read_bytes()
        manifest_data = json.loads(content, object_pairs_hook=unique_object,
                                   parse_constant=reject_constant)
        if not isinstance(manifest_data, dict):
            raise ProtocolError("host manifest must be a JSON object")
        dataset["host_manifest"] = {"sha256": hashlib.sha256(content).hexdigest(),
                                    "content": manifest_data}
    (output / "dataset.json").write_text(json.dumps(dataset, indent=2) + "\n", encoding="utf-8")
    analysis = analyze(dataset)
    (output / "analysis.json").write_text(json.dumps(analysis, indent=2) + "\n", encoding="utf-8")
    with (output / "samples.csv").open("w", encoding="utf-8", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=["run_id", "index", "scheduled_us", "start_us",
                                                   "end_us", "native_error", "raw", "status"],
                                extrasaction="ignore")
        writer.writeheader()
        writer.writerows(dataset["samples"])
    duration = analysis["sdk_duration_us"]["all"]
    interval = analysis["start_interval_us"]
    print(f"Run {analysis['run_id']}: {analysis['retained']} samples; "
          f"native SDK errors {analysis['native_error_count']} "
          f"({analysis['native_error_rate']:.2%})")
    print(f"SDK duration: p95 {duration['p95']} us; p99 {duration['p99']} us")
    if interval["count"]:
        print(f"Actual start period: p50 {interval['p50']} us; "
              f"min {interval['min']} us; max {interval['max']} us")
    else:
        print("Actual start period: unavailable (one sample)")
    if analysis["noise"] is None:
        print(f"Stationary fluctuation: unavailable ({analysis['noise_unavailable_reason']})")
    else:
        noise = analysis["noise"]
        print(f"Observed stationary fluctuation: spread {noise['raw_counts']['spread']} counts "
              f"({noise['degrees']['spread']:.6g} deg); "
              f"population stddev {noise['raw_counts']['population_stddev']:.6g} counts; "
              f"RMS about mean {noise['raw_counts']['rms_about_mean']:.6g} counts")
        print("Observed noise only; not calibrated accuracy or an acceleration reference.")


def required_timeout_seconds(period_ms: int, count: int, baud: int) -> int:
    """Conservative nominal RUN budget, not an SDK-fault wall-time guarantee.

    Allow one nominal period per sample, maximum-length sample lines and five
    control/CALMEM lines at 8N1 (ten bits per byte), plus five seconds margin.
    Round upward using integer arithmetic.
    """
    denominator = 1000 * baud
    numerator = (count * period_ms * baud +
                 (count + CONTROL_LINE_ALLOWANCE) * MAX_LINE_BYTES * 10 * 1000 +
                 TIMEOUT_MARGIN_SECONDS * denominator)
    return (numerator + denominator - 1) // denominator


def capture(args: argparse.Namespace) -> bytes:
    if args.command == "capture":
        required = required_timeout_seconds(args.period_ms, args.count, args.baud)
        if required > MAX_TIMEOUT_SECONDS or args.timeout < required:
            raise ProtocolError(f"RUN needs an estimated timeout of at least {required} s; "
                                f"supplied {args.timeout} s, CLI ceiling {MAX_TIMEOUT_SECONDS} s; "
                                "no port opened and no RUN sent")
    try:
        import serial  # Optional pyserial is confined to the serial I/O edge.
    except ImportError as exc:
        raise ProtocolError("capture requires pyserial; offline analysis uses stdlib only") from exc
    raw = bytearray()
    pending = bytearray()
    args.output.mkdir(parents=True, exist_ok=True)
    deadline = time.monotonic() + args.timeout
    command = "EXPORT\n" if args.command == "export" else (
        f"RUN {args.run_id} {args.period_ms} {args.count} {int(args.at_rest)}\n")
    sent = False
    schema: int | None = None
    # Configure control lines before opening: never intentionally flash/reset.
    connection = serial.Serial(port=None, baudrate=args.baud, timeout=.2, write_timeout=1)
    connection.dtr = False
    connection.rts = False
    connection.port = args.port

    def send_once() -> None:
        encoded = command.encode("ascii")
        if connection.write(encoded) != len(encoded):
            raise ProtocolError("incomplete command write; no retry")

    try:
        connection.open()
        if args.already_ready:
            send_once()
            sent = True
        while time.monotonic() < deadline:
            chunk = connection.read(1024)
            if len(raw) + len(chunk) > MAX_LOG_BYTES:
                raise ProtocolError("capture exceeds raw log limit")
            raw.extend(chunk)
            pending.extend(chunk)
            while b"\n" in pending:
                line, _, rest = pending.partition(b"\n")
                pending = bytearray(rest)
                record = parse_record(bytes(line) + b"\n")
                if record is None:
                    continue
                if schema is not None and record["schema"] != schema:
                    raise ProtocolError("mixed protocol schemas")
                schema = record["schema"]
                if record["type"] == "error":
                    raise ProtocolError("device rejected capture")
                if not sent and record["type"] == "ready":
                    if args.command == "capture" and args.count > SCHEMA_CAPACITIES[schema]:
                        raise ProtocolError("requested count exceeds ready firmware schema capacity; no RUN sent")
                    send_once()
                    sent = True
                elif record["type"] == "begin" and not sent:
                    raise ProtocolError("unexpected active run before command")
                elif record["type"] == "begin" and args.command == "capture":
                    expected = {"run_id": args.run_id, "period_ms": args.period_ms,
                                "count": args.count, "at_rest": args.at_rest}
                    if any(type(record.get(key)) is not type(value) or record[key] != value
                           for key, value in expected.items()):
                        raise ProtocolError("begin metadata does not match RUN request")
                elif record["type"] == "end" and sent:
                    # Preserve any bytes already received; validation rejects extra runs.
                    return bytes(raw)
            if len(pending) > MAX_LINE_BYTES:
                raise ProtocolError("serial line exceeds limit")
        raise ProtocolError("bounded capture timeout; no command retry")
    finally:
        connection.close()
        (args.output / "raw.log").write_bytes(raw)


def bounded(low: int, high: int):
    def convert(value: str) -> int:
        parsed = int(value)
        if not low <= parsed <= high:
            raise argparse.ArgumentTypeError(f"must be {low}..{high}")
        return parsed
    return convert


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    offline = commands.add_parser("analyze", help="validate raw CAL JSONL and export metrics")
    offline.add_argument("input", type=Path)
    for name in ("capture", "export"):
        command = commands.add_parser(name, help="send RUN once" if name == "capture" else "repeat retained run via EXPORT")
        command.add_argument("--port", required=True)
        command.add_argument("--baud", type=bounded(1, 4000000), default=115200)
        command.add_argument("--timeout", type=bounded(1, MAX_TIMEOUT_SECONDS), default=60,
                             help="whole-operation timeout in seconds (default: 60)")
        command.add_argument("--already-ready", action="store_true", help="operator confirms idle board; skip initial ready wait")
        if name == "capture":
            command.add_argument("--run-id", type=bounded(0, (1 << 32) - 1), required=True)
            command.add_argument("--period-ms", type=bounded(10, 5000), default=50,
                                 help="scheduled period in ms (default: 50)")
            command.add_argument("--count", type=bounded(1, 2048), default=128,
                                 help="sample count (default: 128)")
            command.add_argument("--at-rest", action="store_true")
    for command in (offline, *[commands.choices[name] for name in ("capture", "export")]):
        command.add_argument("--output", type=Path, required=True, help="new output directory")
        command.add_argument("--manifest", type=Path, help="optional external build manifest JSON (may include binary hash)")
    args = parser.parse_args(argv)
    try:
        if args.output.exists():
            raise ProtocolError("output directory already exists; choose a fresh path")
        if args.command == "analyze":
            with args.input.open("rb") as stream:
                raw = stream.read(MAX_LOG_BYTES + 1)
            if len(raw) > MAX_LOG_BYTES:
                raise ProtocolError("input exceeds raw log limit")
        else:
            raw = capture(args)
        write_outputs(raw, args.output, args.manifest)
    except (OSError, ValueError) as exc:
        print(f"calibration: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
