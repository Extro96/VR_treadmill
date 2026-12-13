"""Read-only G6 inspection using the unchanged strict SDF1 decoder; no serial I/O."""

import argparse
import collections
import hashlib
import importlib.util
import json
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location("onboard_wire", ROOT / "tools/build/sensor-serial.py")
wire = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(wire)

U32 = (1 << 32) - 1
U64 = (1 << 64) - 1
TIME_FIELDS = {"copy", "scheduled", "start", "end"}
SIGNED_FIELDS = {"speed", "accel", "native", "admit"}
ARRAY_FIELDS = {"counts": 8, "entries": 7, "heap": 3, "stacks": 2}
U32_FIELDS = {"age", "raw", "status", "angle", "phase", "flags", "read_us", "core_us", "cycle_us",
              "txdrop", "busy", "copy_cost", "encode_prev", "tx_prev"}


def parse_body(body):
    tokens = body.decode("ascii").split(" ")
    if tokens[0] != "SENSOR":
        raise ValueError("unexpected record marker")
    result = {}
    for token in tokens[1:]:
        key, value = token.split("=", 1)
        if key in result:
            raise ValueError("duplicate field " + key)
        result[key] = value
    array_fields = {**ARRAY_FIELDS, **({"close": 3} if "close" in result else {})}
    expected = TIME_FIELDS | SIGNED_FIELDS | set(array_fields) | U32_FIELDS | {"bus", "profile", "source"}
    if set(result) != expected or (result["bus"], result["profile"], result["source"]) != ("100000", "ONB1", "REAL"):
        raise ValueError("unexpected field set/profile/source")

    def integer(value, low=0, high=U32):
        if re.fullmatch(r"-?[0-9]+", value) is None or not low <= int(value) <= high:
            raise ValueError("integer outside wire domain")
        return int(value)

    for key in TIME_FIELDS:
        result[key] = integer(result[key], high=U64)
    for key in SIGNED_FIELDS:
        result[key] = integer(result[key], -(1 << 31), (1 << 31) - 1)
    for key in U32_FIELDS:
        result[key] = integer(result[key])
    for key, count in array_fields.items():
        values = result[key].split(",")
        if len(values) != count:
            raise ValueError("wrong tuple length " + key)
        result[key] = [integer(value) for value in values]
    if result["raw"] > 65535 or result["status"] > 255 or result["phase"] > 6 or result["flags"] > 15:
        raise ValueError("sensor/phase/flag domain")
    expected_age = min(U32, result["copy"] - result["end"]) if result["copy"] >= result["end"] else U32
    if result["age"] != expected_age:
        raise ValueError("copy age does not match ESP timestamps")
    if result["age"] > 20000 or result["admit"] != 0:
        if result["flags"] != 0 or result["phase"] != 6:
            raise ValueError("rejected/stale value presented valid")
    if result["flags"]:
        if not result["scheduled"] <= result["start"] <= result["end"] <= result["copy"]:
            raise ValueError("valid observation has inconsistent timestamps")
        if result["native"] != 0 or result["read_us"] > 2000 or result["status"] & 0x38 != 0x20:
            raise ValueError("valid observation violates admission")
    if result["flags"] & 1 and (result["raw"] >= 4096 or result["angle"] > 360000):
        raise ValueError("valid angle outside sensor domain")
    return result


def inspect(path, decoded=False):
    raw = path.read_bytes()
    receiver = wire.Reassembler()
    records = []
    for line in raw.splitlines(keepends=True):
        body = line.rstrip(b'\r\n') if decoded else receiver.feed(line)
        if body is not None:
            records.append(parse_body(body))
    receiver.finish()
    if not records:
        raise ValueError("no complete onboard records")
    previous = None
    for record in records:
        if previous is not None:
            if record["copy"] - previous["copy"] < 1000000:
                raise ValueError("report copies less than one second apart")
            for key in ("counts", "entries"):
                if any(after < before for before, after in zip(previous[key], record[key])):
                    raise ValueError("counter decreased without reset separation")
        previous = record
    closes = [record['close'] for record in records if 'close' in record]
    return {"sha256": hashlib.sha256(raw).hexdigest(), "complete_records": len(records),
            "input_kind": "previously decoded bodies; consult original framing evidence" if decoded else "raw SDF1 stream",
            "framing_stats": dict(receiver.stats),
            "server_close_observations": None if not closes else {
                "last_us": closes[-1][0], "maximum_us": max(row[1] for row in closes),
                "errors": max(row[2] for row in closes), "observed_tuples": len(closes)},
            "observed_report_phases": dict(collections.Counter(record["phase"] for record in records)),
            "copy_age_min_max_us": [min(r["age"] for r in records), max(r["age"] for r in records)],
            "read_duration_min_max_us": [min(r["read_us"] for r in records), max(r["read_us"] for r in records)],
            "core_duration_min_max_us": [min(r["core_us"] for r in records), max(r["core_us"] for r in records)],
            "cycle_duration_min_max_us": [min(r["cycle_us"] for r in records), max(r["cycle_us"] for r in records)],
            "first": records[0], "last": records[-1],
            "note": "Only reported snapshots are observed; no inference of unseen sample timings or transition order. Validity is at ESP copy time."}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("raw_log", type=Path)
    parser.add_argument("--decoded", action="store_true", help="input consists of already reassembled ONB1 bodies")
    arguments = parser.parse_args()
    print(json.dumps(inspect(arguments.raw_log, arguments.decoded), indent=2))
