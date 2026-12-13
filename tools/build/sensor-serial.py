"""Capture the bench UART unchanged and decode complete SDF1 records."""

import argparse
from collections import Counter
import json
from pathlib import Path
import re
import sys
import time


PAYLOAD_BYTES = 40
RECORD_BYTES = 767
MAX_FRAGMENTS = (RECORD_BYTES + PAYLOAD_BYTES - 1) // PAYLOAD_BYTES
SEQUENCE_MASK = (1 << 32) - 1
FRAME = re.compile(rb"SDF1 ([0-9A-F]{8}) ([0-9A-F]{2}) ([0-9A-F]{2}) ([0-9A-F]{2}) ([ -~]{1,40})\r?\n")
BOOT = re.compile(rb"rst:0x[0-9A-Fa-f]+\s*\(")
READ_LIMIT = 1024


class Reassembler:
    """Accept ordered fragments for at most one in-flight snapshot."""

    def __init__(self) -> None:
        self.stats: Counter[str] = Counter()
        self.sequence: int | None = None
        self.record: bytearray | None = None
        self.count = 0
        self.next_index = 0

    def finish(self) -> None:
        if self.record is not None:
            self.stats["partial_records"] += 1
            self.record = None

    def feed(self, line: bytes) -> bytes | None:
        if BOOT.match(line):
            self.finish()
            self.sequence = None
            self.stats["resets"] += 1
            return None

        if not line.startswith(b"SDF"):
            self.stats["other_lines"] += 1
            return None
        if not line.startswith(b"SDF1 "):
            self.stats["unsupported_frames"] += 1
            return None
        match = FRAME.fullmatch(line)
        if match is None:
            self.stats["malformed_frames"] += 1
            return None

        seq, index, count, length = (int(value, 16) for value in match.groups()[:4])
        payload = match[5]
        if not (index < count <= MAX_FRAGMENTS and length == len(payload)):
            self.stats["malformed_frames"] += 1
            return None
        if (index + 1 < count and length != PAYLOAD_BYTES) or index * PAYLOAD_BYTES + length > RECORD_BYTES:
            self.stats["malformed_frames"] += 1
            return None

        if self.sequence != seq:
            delta = 1 if self.sequence is None else (seq - self.sequence) & SEQUENCE_MASK
            if delta > 1 << 31:
                self.stats["stale_frames"] += 1
                return None
            if index:
                self.stats["orphan_frames"] += 1
                return None
            self.finish()
            self.stats["missing_sequences"] += delta - 1
            self.sequence = seq
            self.record = bytearray()
            self.count = count
            self.next_index = 0

        if self.record is None:
            self.stats["ignored_frames"] += 1
            return None
        if index < self.next_index and count == self.count:
            start = index * PAYLOAD_BYTES
            if self.record[start : start + len(payload)] == payload:
                self.stats["duplicate_frames"] += 1
                return None
        if count != self.count or index != self.next_index:
            self.stats["sequence_errors"] += 1
            self.finish()
            return None

        self.record.extend(payload)
        self.next_index += 1
        if self.next_index != self.count:
            return None

        record = bytes(self.record)
        self.record = None
        if not record.startswith(b"SENSOR bus="):
            self.stats["invalid_records"] += 1
            return None
        self.stats["complete_records"] += 1
        return record


def decode(source: Path) -> int:
    decoder = Reassembler()
    with source.open("rb") as stream:
        while line := stream.readline(READ_LIMIT):
            if not line.endswith(b"\n") and len(line) == READ_LIMIT:
                while line and not line.endswith(b"\n"):
                    line = stream.readline(READ_LIMIT)
                decoder.stats["oversize_lines"] += 1
                continue
            record = decoder.feed(line)
            if record is not None:
                sys.stdout.buffer.write(record + b"\n")
    decoder.finish()
    print(json.dumps(decoder.stats, sort_keys=True), file=sys.stderr)
    return 0 if decoder.stats["complete_records"] else 1


def capture(port_name: str, seconds: int, output: Path) -> int:
    import serial

    if output.exists():
        raise FileExistsError(output)
    port = serial.Serial(port=None, baudrate=115200, timeout=0.1)
    port.port = port_name
    port.dtr = False
    port.rts = False
    length = 0
    with output.open("xb") as stream, port:
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            length += stream.write(port.read(max(1, min(port.in_waiting, READ_LIMIT))))
    print(f"Captured {length} bytes.", file=sys.stderr)
    return 0 if length else 1


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    capture_args = commands.add_parser("capture", help="Save the complete UART stream")
    capture_args.add_argument("--port", required=True)
    capture_args.add_argument("--seconds", required=True, type=int, choices=range(1, 61), metavar="1..60")
    capture_args.add_argument("output", type=Path)
    decode_args = commands.add_parser("decode", help="Write complete records and report framing errors")
    decode_args.add_argument("source", type=Path)
    args = parser.parse_args()
    if args.command == "capture":
        return capture(args.port, args.seconds, args.output)
    return decode(args.source)


if __name__ == "__main__":
    raise SystemExit(main())
