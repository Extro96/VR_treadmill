"""Export sequenced AS5600 captures to a new JSON Lines file."""

import argparse
import http.client
import json
import struct
import sys
import time
from pathlib import Path


HEADER = struct.Struct("<4sQIIII")
ROW = struct.Struct("<IQIIIIiI")
CAPACITY = 256
BATCH = 32
RETRY_SECONDS = 0.1
HTTP_TIMEOUT = 0.35


class ContinuityError(ValueError):
    """The device can no longer supply a continuous trace."""


def decode(body, session, after):
    if len(body) < HEADER.size:
        raise ValueError("truncated capture header")
    magic, current, oldest, newest, first, count = HEADER.unpack_from(body)
    if magic != b"CAP1" or current == 0 or count > BATCH:
        raise ValueError("invalid capture header")
    if len(body) != HEADER.size + count * ROW.size:
        raise ValueError("incorrect capture body length")
    if oldest != (max(1, newest - CAPACITY + 1) if newest else 0):
        raise ValueError("inconsistent retention bounds")
    if session is not None and current != session:
        raise ContinuityError("the ESP32 changed acquisition session")
    if after is not None and (after > newest or (oldest and after + 1 < oldest)):
        raise ContinuityError(
            f"cursor {after} is outside the recoverable range {oldest}..{newest}"
        )
    expected = oldest if after is None else after + 1
    expected_count = min(BATCH, newest - expected + 1) if expected and expected <= newest else 0
    if count != expected_count or (count and first != expected):
        raise ValueError("inconsistent capture batch bounds")

    records = []
    for index, row in enumerate(ROW.iter_unpack(body[HEADER.size:])):
        sequence, planned, delay, duration, raw_status, native, admission, skipped = row
        if sequence != first + index or raw_status >> 24:
            raise ValueError("invalid capture record")
        status_valid = native == 0
        records.append({
            "sequence": sequence,
            "scheduled_us": planned,
            "start_delay_us": delay,
            "duration_us": duration,
            "raw": raw_status & 0xFFFF if status_valid else None,
            "status": (raw_status >> 16) & 0xFF if status_valid else None,
            "native_error": native if native < 2**31 else native - 2**32,
            "admission_error": admission,
            "skipped": skipped,
        })
    return current, records


def fetch(host, port, after):
    headers = {"Connection": "close"}
    if after is not None:
        headers["X-Capture-After"] = str(after)
    connection = http.client.HTTPConnection(host, port, timeout=HTTP_TIMEOUT)
    try:
        connection.request("GET", "/api/captures", headers=headers)
        response = connection.getresponse()
        if response.status == 503:
            return None
        if response.status != 200:
            raise ContinuityError(f"capture route returned HTTP {response.status}")
        if response.getheader("Content-Type") != "application/octet-stream":
            raise ValueError("unexpected capture media type")
        if response.length is None or not HEADER.size <= response.length <= HEADER.size + BATCH * ROW.size:
            raise ValueError("unexpected capture response size")
        return response.read()
    finally:
        connection.close()


def collect(host, port, output, seconds):
    started = time.monotonic()
    session = after = previous_timestamp = None
    written = interruptions = skipped = 0
    last_outage = None
    with output.open("x", encoding="utf-8") as stream:
        while seconds is None or time.monotonic() - started < seconds:
            try:
                body = fetch(host, port, after)
            except (OSError, http.client.IncompleteRead):
                body = None
            if body is None:
                if session is not None and last_outage is None:
                    last_outage = time.monotonic()
                    interruptions += 1
                time.sleep(RETRY_SECONDS)
                continue
            current, rows = decode(body, session, after)
            if last_outage is not None:
                recovered_after = time.monotonic() - last_outage
                first = rows[0]["sequence"] if rows else None
                print(f"Capture route recovered after {recovered_after:.3f} s; "
                      f"last committed sequence {after}, first recovered sequence {first}",
                      file=sys.stderr, flush=True)
                last_outage = None
            if session is None:
                stream.write(json.dumps({"schema": 1, "source": "REAL", "session": f"{current:016x}",
                                         "period_us": 10000}) + "\n")
                session = current
            for record in rows:
                if previous_timestamp is not None:
                    expected_step = (record["skipped"] + 1) * 10000
                    if record["scheduled_us"] - previous_timestamp != expected_step:
                        raise ContinuityError(f"acquisition grid changed at sequence {record['sequence']}")
                stream.write(json.dumps(record, separators=(",", ":")) + "\n")
                previous_timestamp = record["scheduled_us"]
                after = record["sequence"]
                skipped += record["skipped"]
                written += 1
            stream.flush()
            if after == 2**32 - 1:
                raise ContinuityError("the acquisition sequence reached its session limit")
            if len(rows) < BATCH:
                time.sleep(RETRY_SECONDS)
    if not written or last_outage is not None:
        raise ContinuityError("collection ended before a capture or recovery was verified")
    return {"records": written, "last_sequence": after, "interruptions": interruptions, "skipped_slots": skipped}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", default="192.168.1.22")
    parser.add_argument("--port", type=int, default=80)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--seconds", type=float)
    args = parser.parse_args()
    if args.seconds is not None and not 0 < args.seconds < float("inf"):
        parser.error("--seconds must be a positive finite duration")
    try:
        print(json.dumps(collect(args.host, args.port, args.output, args.seconds)))
    except KeyboardInterrupt:
        return 0
    except (OSError, ValueError, http.client.HTTPException) as error:
        print(f"Capture stopped: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
