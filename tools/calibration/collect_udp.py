"""Measure reception of sequenced AS5600 UDP datagrams on a PC."""

import argparse
import ipaddress
import json
import math
import socket
import struct
import sys
import time
from contextlib import ExitStack
from pathlib import Path

from collect_onboard import ROW
from collect_stream import distribution


HEADER = struct.Struct("<4sIQ")
MAGIC = b"UD01"
SUBSCRIBE = b"US01"
PORT = 8082
PERIOD_US = 10_000
MAX_SEQUENCE = 2**32 - 1
MAX_DATAGRAM_BYTES = 65_536
MAX_TRACKED_SEQUENCES = 200_000
MAX_SESSIONS = 32
MAX_REPORTED_MISSING_RANGES = 32
MAX_DURATION_SECONDS = 1_200
NS_PER_MS = 1_000_000
NS_PER_SECOND = 1_000_000_000


class ArrivalTiming:
    """Track gaps on the PC monotonic clock, including observation boundaries."""

    def __init__(self):
        self.first = None
        self.last = None
        self.intervals_ms = []

    def observe(self, arrival):
        if self.last is None:
            self.first = arrival
        else:
            self.intervals_ms.append((arrival - self.last) / NS_PER_MS)
        self.last = arrival

    def report(self, start, end):
        initial = None if self.first is None else (self.first - start) / NS_PER_MS
        final = None if self.last is None else (end - self.last) / NS_PER_MS
        interior = max(self.intervals_ms, default=None)
        longest = (end - start) / NS_PER_MS if initial is None else max(initial, final, interior or 0)
        return {
            "interarrival_ms": distribution(self.intervals_ms),
            "initial_gap_ms": round(initial, 3) if initial is not None else None,
            "final_gap_ms": round(final, 3) if final is not None else None,
            "longest_interior_gap_ms": round(interior, 3) if interior is not None else None,
            "longest_gap_including_edges_ms": round(longest, 3),
        }


class Session:
    """Count sequence events for one boot, independent of packet arrival timing."""

    def __init__(self):
        self.seen = set()
        self.low = self.high = None
        self.duplicates = self.reordered = self.recovered = self.invalid = 0
        self.native_errors = self.admission_errors = self.skipped = 0

    def observe(self, sequence, native, admission, skipped):
        if sequence in self.seen:
            self.duplicates += 1
            return "duplicate"
        disposition = "forward"
        if self.high is None:
            self.low = self.high = sequence
        elif sequence < self.high:
            self.reordered += 1
            if sequence > self.low:
                self.recovered += 1
            self.low = min(self.low, sequence)
            disposition = "reordered"
        else:
            self.high = sequence
        self.seen.add(sequence)
        self.invalid += bool(native or admission)
        self.native_errors += bool(native)
        self.admission_errors += bool(admission)
        self.skipped += skipped
        return disposition

    def report(self, session_id, expected_first, expected_last):
        received = len(self.seen)
        first = self.low if expected_first is None else expected_first
        last = self.high if expected_last is None else expected_last
        expected = last - first + 1
        missing = expected - received
        missing_ranges = []
        cursor = first
        for sequence in sorted(self.seen):
            if cursor < sequence:
                missing_ranges.append([cursor, sequence - 1])
                if len(missing_ranges) == MAX_REPORTED_MISSING_RANGES:
                    break
            cursor = sequence + 1
        else:
            if cursor <= last:
                missing_ranges.append([cursor, last])
        represented = sum(last - first + 1 for first, last in missing_ranges)
        return {
            "session": f"{session_id:016x}",
            "first_observed_sequence": self.low,
            "last_observed_sequence": self.high,
            "counted_first_sequence": first,
            "counted_last_sequence": last,
            "expected_sequence_count": expected,
            "received_unique": received,
            "duplicates": self.duplicates,
            "duplicate_rate": self.duplicates / (received + self.duplicates),
            "reordered_unique": self.reordered,
            "reorder_rate": self.reordered / received,
            "recovered_gaps": self.recovered,
            "reordered_before_observed_range": self.reordered - self.recovered,
            "missing": missing,
            "missing_at_known_edges": (self.low - first) + (last - self.high),
            "missing_ranges": missing_ranges,
            "missing_ranges_truncated": represented < missing,
            "loss_rate": missing / expected,
            "invalid_tentatives_received": self.invalid,
            "native_errors_received": self.native_errors,
            "admission_errors_received": self.admission_errors,
            "skipped_slots_reported_by_received_rows": self.skipped,
        }


def decode_datagram(payload):
    if len(payload) != HEADER.size + ROW.size:
        raise ValueError("incorrect datagram size")
    magic, reserved, session = HEADER.unpack_from(payload)
    if magic != MAGIC or reserved or not session:
        raise ValueError("invalid datagram header")
    row = ROW.unpack_from(payload, HEADER.size)
    if not row[0] or row[4] >> 24:
        raise ValueError("invalid CAP1 row")
    return session, row


def record_packet(trace, arrival, source, session, row, disposition):
    sequence, scheduled, delay, duration, raw_status, native, admission, skipped = row
    observation = {
        "host_received_ns": arrival,
        "source_address": source[0],
        "source_port": source[1],
        "session": f"{session:016x}",
        "sequence": sequence,
        "disposition": disposition,
        "scheduled_us": scheduled,
        "start_delay_us": delay,
        "duration_us": duration,
        "raw": raw_status & 0xFFFF if not native else None,
        "status": (raw_status >> 16) & 0xFF if not native else None,
        "native_error": native if native < 2**31 else native - 2**32,
        "admission_error": admission,
        "skipped": skipped,
    }
    trace.write(json.dumps(observation, separators=(",", ":")) + "\n")


def receive(sock, args, trace):
    sessions = {}
    unique_arrivals = ArrivalTiming()
    forward_arrivals = ArrivalTiming()
    malformed = filtered = unique = 0
    subscription_sent = subscription_errors = 0
    status = "ok"
    started = time.perf_counter_ns()
    deadline = started + int(args.duration * NS_PER_SECOND)
    next_subscription = started
    end = deadline
    print(f"Listening for UDP captures on {args.bind}:{args.port}", file=sys.stderr, flush=True)

    while (now := time.perf_counter_ns()) < deadline:
        wake = deadline
        if args.device is not None:
            if now >= next_subscription:
                try:
                    sock.sendto(SUBSCRIBE, (args.device, args.device_port))
                    subscription_sent += 1
                except OSError:
                    subscription_errors += 1
                next_subscription = now + NS_PER_SECOND
            wake = min(wake, next_subscription)
        remaining = wake - time.perf_counter_ns()
        if remaining <= 0:
            continue
        sock.settimeout(remaining / NS_PER_SECOND)
        try:
            payload, source = sock.recvfrom(MAX_DATAGRAM_BYTES)
        except TimeoutError:
            continue
        except ConnectionResetError as error:
            if args.device is None or getattr(error, "winerror", None) != 10054:
                raise
            subscription_errors += 1
            continue
        arrival = time.perf_counter_ns()
        if arrival >= deadline:
            break
        if ((args.peer is not None and source[0] != args.peer)
                or (args.device is not None and source != (args.device, args.device_port))):
            filtered += 1
            continue
        try:
            session_id, row = decode_datagram(payload)
        except ValueError:
            malformed += 1
            continue
        if session_id not in sessions:
            if len(sessions) >= MAX_SESSIONS:
                status = "session_limit"
                end = arrival
                break
            sessions[session_id] = Session()
        session = sessions[session_id]
        sequence = row[0]
        if unique >= MAX_TRACKED_SEQUENCES and sequence not in session.seen:
            status = "sequence_limit"
            end = arrival
            break
        disposition = session.observe(sequence, *row[5:])
        if disposition != "duplicate":
            unique_arrivals.observe(arrival)
            unique += 1
        if disposition == "forward":
            forward_arrivals.observe(arrival)
        if trace is not None:
            record_packet(trace, arrival, source, session_id, row, disposition)

    expected_status = "not_requested"
    expected_first = expected_last = None
    if args.expected_first is not None or args.expected_last is not None:
        if len(sessions) == 1 and status == "ok":
            session = next(iter(sessions.values()))
            if ((args.expected_first is None or args.expected_first <= session.low)
                    and (args.expected_last is None or args.expected_last >= session.high)):
                expected_first = args.expected_first
                expected_last = args.expected_last
                expected_status = "applied"
            else:
                expected_status = "received_outside_bounds"
        else:
            expected_status = "requires_complete_single_session"

    if status == "ok":
        if not unique:
            status = "no_packets"
        elif expected_status not in ("applied", "not_requested"):
            status = "expected_bounds_unusable"
    elapsed = (end - started) / NS_PER_SECOND
    return {
        "status": status,
        "duration_seconds": round(elapsed, 6),
        "bind": args.bind,
        "port": args.port,
        "peer": args.peer,
        "device": args.device,
        "device_port": args.device_port if args.device is not None else None,
        "subscriptions_sent": subscription_sent,
        "subscription_errors": subscription_errors,
        "source_period_us": PERIOD_US,
        "expected_first": args.expected_first,
        "expected_last": args.expected_last,
        "expected_bounds_status": expected_status,
        "received_unique": unique,
        "unique_delivery_hz": round(unique / elapsed, 3),
        "duplicates": sum(session.duplicates for session in sessions.values()),
        "malformed": malformed,
        "filtered_peer": filtered,
        "unique_arrivals": unique_arrivals.report(started, end),
        "forward_arrivals": forward_arrivals.report(started, end),
        "sessions": [session.report(session_id, expected_first, expected_last)
                     for session_id, session in sessions.items() if session.seen],
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bind", type=ipaddress.IPv4Address,
                        help="local IPv4 address (default: loopback when passive, any with --device)")
    parser.add_argument("--port", type=int, default=PORT)
    parser.add_argument("--peer", type=ipaddress.IPv4Address, help="accept only this source IPv4 address")
    parser.add_argument("--device", type=ipaddress.IPv4Address, help="subscribe to this ESP32 IPv4 address")
    parser.add_argument("--device-port", type=int, default=PORT, help="ESP32 UDP port (default: 8082)")
    parser.add_argument("--duration", "--seconds", type=float, default=66,
                        help="seconds from socket bind (default: 66)")
    parser.add_argument("--expected-first", type=int, help="known first sequence of a single-session test")
    parser.add_argument("--expected-last", type=int, help="known last sequence of a single-session test")
    parser.add_argument("--output", type=Path, help="new file for the summary JSON")
    parser.add_argument("--trace", type=Path, help="new JSON Lines file in receive order")
    args = parser.parse_args()
    args.bind = str(args.bind) if args.bind is not None else ("0.0.0.0" if args.device else "127.0.0.1")
    args.peer = str(args.peer) if args.peer is not None else None
    args.device = str(args.device) if args.device is not None else None
    if not 1 <= args.port <= 65535:
        parser.error("--port must be between 1 and 65535")
    if not 1 <= args.device_port <= 65535:
        parser.error("--device-port must be between 1 and 65535")
    if args.device is not None and args.peer not in (None, args.device):
        parser.error("--peer must match --device when subscribing")
    if not math.isfinite(args.duration) or not 0.001 <= args.duration <= MAX_DURATION_SECONDS:
        parser.error(f"--duration must be between 0.001 and {MAX_DURATION_SECONDS} seconds")
    for bound in (args.expected_first, args.expected_last):
        if bound is not None and not 1 <= bound <= MAX_SEQUENCE:
            parser.error("expected sequences must be between 1 and 4294967295")
    if args.expected_first is not None and args.expected_last is not None and args.expected_first > args.expected_last:
        parser.error("--expected-first cannot exceed --expected-last")
    try:
        with ExitStack() as stack:
            sock = stack.enter_context(socket.socket(socket.AF_INET, socket.SOCK_DGRAM))
            sock.bind((args.bind, args.port))
            trace = stack.enter_context(args.trace.open("x", encoding="utf-8")) if args.trace else None
            output = stack.enter_context(args.output.open("x", encoding="utf-8")) if args.output else None
            summary = receive(sock, args, trace)
            report = json.dumps(summary, indent=2)
            if output is not None:
                output.write(report + "\n")
    except OSError as error:
        print(f"UDP collection stopped: {error}", file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        return 130
    print(report)
    return 0 if summary["status"] == "ok" else 2


if __name__ == "__main__":
    raise SystemExit(main())
