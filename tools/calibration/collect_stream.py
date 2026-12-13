"""Measure and record the onboard AS5600 persistent TCP capture stream."""

import argparse
import json
import math
import socket
import statistics
import struct
import time
from pathlib import Path

from collect_onboard import BATCH, CAPACITY, HEADER, ROW, decode


CLOCK = struct.Struct("<Q")
CURSOR = struct.Struct("<I")
LIVE = 2**32 - 1
PORT = 8081
POLL_SECONDS = 0.1
CONNECT_SECONDS = 1
READY_SECONDS = 10
GAP_MS = 20
NS_PER_MS = 1_000_000
NS_PER_SECOND = 1_000_000_000


class Stream:
    """Keep partial TCP frames across receive timeouts."""

    def __init__(self, host, port, source, after, deadline):
        remaining = max(0.001, (deadline - time.perf_counter_ns()) / NS_PER_SECOND)
        self.socket = socket.create_connection((host, port), min(CONNECT_SECONDS, remaining), (source, 0))
        self.buffer = bytearray()
        try:
            self.source_port = self.socket.getsockname()[1]
            self.socket.settimeout(POLL_SECONDS)
            self.request_ns = time.perf_counter_ns()
            self.socket.sendall(CURSOR.pack(after))
        except OSError:
            self.close()
            raise

    def close(self):
        self.socket.close()

    def receive(self, deadline):
        frame_header = CLOCK.size + HEADER.size
        while time.perf_counter_ns() < deadline:
            try:
                chunk = self.socket.recv(8192)
            except TimeoutError:
                continue
            arrival = time.perf_counter_ns()
            if not chunk:
                raise ConnectionError("TCP peer closed the connection")
            self.buffer.extend(chunk)
            frames = []
            while len(self.buffer) >= frame_header:
                _, _, _, _, _, count = HEADER.unpack_from(self.buffer, CLOCK.size)
                if count > BATCH:
                    raise ValueError("invalid TCP frame length")
                size = frame_header + count * ROW.size
                if len(self.buffer) < size:
                    break
                stamp, = CLOCK.unpack_from(self.buffer)
                frames.append((stamp, bytes(self.buffer[CLOCK.size:size])))
                del self.buffer[:size]
            if frames:
                return arrival, frames
        return deadline, []


def live_stream(host, port, source, seconds=READY_SECONDS):
    """Open a live stream and bracket the device timestamp of its initial marker."""
    deadline = time.perf_counter_ns() + int(seconds * NS_PER_SECOND)
    last_error = "no first frame"
    while time.perf_counter_ns() < deadline:
        stream = None
        try:
            stream = Stream(host, port, source, LIVE, deadline)
            exchange_deadline = min(deadline, time.perf_counter_ns() + NS_PER_SECOND)
            arrival, frames = stream.receive(exchange_deadline)
            if frames:
                stamp, body = frames[0]
                magic, session, oldest, newest, first, count = HEADER.unpack(body)
                if (magic, count, first) != (b"CAP1", 0, 0) or not session:
                    raise ValueError("invalid live marker")
                if oldest != (max(1, newest - CAPACITY + 1) if newest else 0):
                    raise ValueError("invalid live marker retention bounds")
                lower = stream.request_ns - stamp * 1000
                upper = arrival - stamp * 1000
                return stream, session, newest, arrival, frames[1:], (stamp, lower, upper)
            last_error = "no live marker"
        except OSError as exc:
            last_error = str(exc)
        except BaseException:
            if stream is not None:
                stream.close()
            raise
        if stream is not None:
            stream.close()
        time.sleep(POLL_SECONDS)
    raise ConnectionError(f"unable to start TCP capture stream: {last_error}")


def distribution(values):
    if not values:
        return None
    values = sorted(values)
    return {
        "p50": round(statistics.median(values), 3),
        "p95": round(values[math.ceil(0.95 * len(values)) - 1], 3),
        "max": round(values[-1], 3),
    }


def clock_interval(device_us, first, last):
    if last is None:
        return first[1:]
    portion = min(1, max(0, (device_us - first[0]) / (last[0] - first[0])))
    return tuple(start + (end - start) * portion for start, end in zip(first[1:], last[1:]))


def collect(args, output):
    stream, session, cursor, start, frames, first_clock = live_stream(args.host, args.port, args.source)
    starting_cursor = cursor
    deadline = start + int(args.seconds * NS_PER_SECOND)
    connections = [stream.source_port]
    disconnects = []
    gaps = []
    timing = []
    first_scheduled = last_scheduled = first_sequence = last_sequence = None
    delivery = start
    arrival = start
    missing = skips = sensor_errors = session_changes = 0
    last_clock = None

    print(f"TCP {args.source}:{stream.source_port} -> {args.host}:{args.port}, "
          f"measuring {args.seconds:g} seconds from capture {cursor + 1}", flush=True)
    try:
        while arrival < deadline and time.perf_counter_ns() < deadline:
            try:
                if stream is None:
                    stream = Stream(args.host, args.port, args.source, cursor, deadline)
                    connections.append(stream.source_port)
                if not frames:
                    arrival, frames = stream.receive(deadline)
            except OSError as exc:
                disconnects.append({"offset_ms": round((time.perf_counter_ns() - start) / NS_PER_MS, 3),
                                    "port": stream.source_port if stream else None, "error": str(exc)})
                if stream is not None:
                    stream.close()
                    stream = None
                time.sleep(min(POLL_SECONDS, max(0, (deadline - time.perf_counter_ns()) / NS_PER_SECOND)))
                continue
            if arrival >= deadline:
                break

            got_records = False
            for stamp, body in frames:
                _, current, oldest, newest, first, count = HEADER.unpack_from(body)
                after = cursor
                if current != session:
                    after = (first - 1) if count else 0
                elif newest < cursor:
                    raise ValueError("device cursor moved backwards in the same session")
                elif oldest and cursor + 1 < oldest:
                    after = oldest - 1
                _, records = decode(body, current, after)
                if current != session:
                    session_changes += 1
                    session = current
                    cursor = after
                else:
                    missing += after - cursor
                if records:
                    cursor = records[-1]["sequence"]
                    got_records = True
                for record in records:
                    scheduled = record["scheduled_us"]
                    completion = scheduled + record["start_delay_us"] + record["duration_us"]
                    timing.append((session, stamp, completion, arrival))
                    if first_scheduled is None:
                        first_scheduled = scheduled
                        first_sequence = record["sequence"]
                    last_scheduled = scheduled
                    last_sequence = record["sequence"]
                    skips += record["skipped"]
                    sensor_errors += bool(record["native_error"] or record["admission_error"])
                    output.write(json.dumps({**record, "session": session, "device_send_us": stamp,
                                             "host_received_ns": arrival}) + "\n")
            if got_records:
                gaps.append((arrival - delivery) / NS_PER_MS)
                delivery = arrival
            frames = []
    finally:
        if stream is not None:
            stream.close()

    gaps.append((deadline - delivery) / NS_PER_MS)
    if session_changes == 0:
        try:
            probe, end_session, _, _, _, candidate = live_stream(args.host, args.port, args.source, 2)
            probe.close()
            if end_session == session and candidate[0] > first_clock[0]:
                last_clock = candidate
        except OSError:
            pass

    stage_ms = [(stamp - completion) / 1000 for _, stamp, completion, _ in timing]
    latency_ms = []
    clock_error_ms = []
    if session_changes == 0:
        for _, stamp, completion, received in timing:
            lower, upper = clock_interval(stamp, first_clock, last_clock)
            latency_ms.append((received - completion * 1000 - (lower + upper) / 2) / NS_PER_MS)
            clock_error_ms.append((upper - lower) / (2 * NS_PER_MS))

    return {
        "duration_seconds": args.seconds,
        "starting_cursor": starting_cursor,
        "ending_cursor": cursor,
        "captures_received": len(timing),
        "acquisition_hz": (round((last_sequence - first_sequence) * 1_000_000 /
                                 (last_scheduled - first_scheduled), 4)
                           if session_changes == 0 and len(timing) > 1 else None),
        "delivery_hz": round(len(timing) / args.seconds, 3),
        "missing_from_retention": missing,
        "skipped_acquisition_slots": skips,
        "sensor_errors": sensor_errors,
        "session_changes": session_changes,
        "source_ports": connections,
        "connection_errors": disconnects,
        "delivery_intervals_ms": distribution(gaps),
        "delivery_gap_threshold_ms": GAP_MS,
        "delivery_gaps_above_threshold": sum(gap > GAP_MS for gap in gaps),
        "final_interval_without_delivery_ms": round(gaps[-1], 3),
        "capture_to_device_send_ms": distribution(stage_ms),
        "capture_to_pc_estimated_ms": distribution(latency_ms),
        "clock_exchange_half_interval_max_ms": round(max(clock_error_ms), 3) if clock_error_ms else None,
        "clock_brackets_ns": {"start": first_clock, "end": last_clock},
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", required=True, help="ESP32 IPv4 address")
    parser.add_argument("--source", default="0.0.0.0", help="local IPv4 address to bind")
    parser.add_argument("--port", type=int, default=PORT)
    parser.add_argument("--seconds", type=float, default=66)
    parser.add_argument("--output", type=Path, required=True, help="new directory for the trace and summary")
    args = parser.parse_args()
    if not math.isfinite(args.seconds) or args.seconds <= 0:
        parser.error("--seconds must be finite and positive")
    args.output.mkdir(parents=True)
    with (args.output / "captures.jsonl").open("x", encoding="utf-8") as output:
        summary = collect(args, output)
    report = json.dumps(summary, indent=2)
    (args.output / "summary.json").write_text(report + "\n", encoding="utf-8")
    print(report)
    if not summary["captures_received"]:
        raise SystemExit("the test did not receive any capture")


if __name__ == "__main__":
    main()
