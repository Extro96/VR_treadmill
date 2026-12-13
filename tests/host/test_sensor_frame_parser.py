"""Independent SDF1 tests derived from the wire agreement."""

import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


DECODER = Path(__file__).resolve().parents[2] / "tools/build/sensor-serial.py"
SPEC = importlib.util.spec_from_file_location("test_target", DECODER)
SERIAL = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(SERIAL)
GOOD = b"SENSOR bus=1"


def frame(identifier, index, count, payload, ending=b"\n", length=None):
    advertised = len(payload) if length is None else length
    return f"SDF1 {identifier:08X} {index:02X} {count:02X} {advertised:02X} ".encode() + payload + ending


def frames(identifier, record):
    parts = [record[start:start + 40] for start in range(0, len(record), 40)]
    return [frame(identifier, index, len(parts), part) for index, part in enumerate(parts)]


def collect(parser, lines):
    return [result for line in lines if (result := parser.feed(line)) is not None]


class ReassemblerTest(unittest.TestCase):
    def test_maximum_record_with_interleaved_logs_and_wrap(self):
        record = GOOD + b"A" * (767 - len(GOOD) - 1) + b" "
        parts = frames(0xFFFFFFFF, record)
        self.assertEqual(len(parts), 20)
        self.assertEqual(len(parts[0]), 64)
        stream = [line for part in parts for line in (
            part.replace(b"\n", b"\r\n"), b"E (101) i2c.master: I2C software timeout\r\n",
        )]
        decoder = SERIAL.Reassembler()
        self.assertEqual(collect(decoder, stream), [record])
        self.assertEqual(decoder.stats["other_lines"], 20)
        self.assertEqual(decoder.feed(frame(0, 0, 1, GOOD)), GOOD)

    def test_loss_reorder_and_cross_id(self):
        source = GOOD + b"A" * 75
        first, second, last = frames(10, source)
        next_first, next_second, next_last = frames(11, GOOD + b"B" * 75)
        for invalid in (
            [first, last, second], [second, last],
            [first, next_second, next_last], [next_first, second, last],
        ):
            with self.subTest(invalid=invalid):
                decoder = SERIAL.Reassembler()
                self.assertEqual(collect(decoder, invalid), [])
                self.assertEqual(decoder.feed(frame(12, 0, 1, GOOD)), GOOD)

    def test_identical_and_conflicting_duplicate(self):
        record = GOOD + b"A" * 69
        first, second, last = frames(10, record)
        decoder = SERIAL.Reassembler()
        self.assertEqual(collect(decoder, [first, first, second, second, last]), [record])
        self.assertEqual(decoder.stats["duplicate_frames"], 2)
        self.assertIsNone(decoder.feed(last))
        decoder = SERIAL.Reassembler()
        conflict = frame(10, 1, 3, b"B" * 40)
        self.assertEqual(collect(decoder, [first, second, conflict, last]), [])
        self.assertEqual(decoder.stats["sequence_errors"], 1)
        self.assertEqual(decoder.stats["partial_records"], 1)
        self.assertEqual(decoder.feed(frame(11, 0, 1, GOOD)), GOOD)

    def test_malformed_wire_domain(self):
        legal = frame(0xA, 0, 1, GOOD)
        for invalid in (
            legal.replace(b"SDF1", b"SDF2"), legal.replace(b"0000000A", b"0000000a"),
            legal.replace(b" 00 01 ", b" 0 01 "), frame(0xA, 1, 1, GOOD),
            frame(0xA, 0, 0, GOOD), frame(0xA, 0, 21, b"A" * 40),
            frame(0xA, 0, 1, b""), frame(0xA, 0, 1, b"A" * 41),
            frame(0xA, 0, 2, b"A" * 39), frame(0xA, 0, 1, GOOD, length=len(GOOD) + 1),
            frame(0xA, 0, 1, GOOD + b"\n"), frame(0xA, 0, 1, GOOD + b"\r"),
            frame(0xA, 0, 1, GOOD + b"\x1f"), frame(0xA, 0, 1, GOOD + b"\x7f"),
            legal[:-1],
        ):
            with self.subTest(invalid=invalid):
                decoder = SERIAL.Reassembler()
                self.assertIsNone(decoder.feed(invalid))
                self.assertEqual(
                    decoder.stats["malformed_frames"] + decoder.stats["unsupported_frames"], 1,
                )
                self.assertEqual(decoder.feed(legal), GOOD)

    def test_oversized_record_and_confirmed_boot(self):
        decoder = SERIAL.Reassembler()
        oversized = GOOD + b"A" * (768 - len(GOOD))
        self.assertEqual(collect(decoder, frames(10, oversized)), [])
        self.assertEqual(decoder.feed(frame(11, 0, 1, GOOD)), GOOD)
        self.assertIsNone(decoder.feed(frame(0, 0, 1, GOOD)))
        self.assertEqual(decoder.stats["stale_frames"], 1)
        self.assertIsNone(decoder.feed(b"rst:0x1 (POWERON_RESET),boot:0x13\r\n"))
        self.assertEqual(decoder.feed(frame(0, 0, 1, GOOD)), GOOD)
        self.assertEqual(decoder.stats["resets"], 1)

    def test_partial_write_and_truncated_end_of_stream(self):
        first, last = frames(8, GOOD + b"A" * 40)
        damaged = first[:37] + b"E (200) i2c.master: I2C software timeout\r\n"
        decoder = SERIAL.Reassembler()
        self.assertEqual(collect(decoder, [damaged, last]), [])
        self.assertEqual(decoder.stats["malformed_frames"], 1)
        self.assertEqual(decoder.stats["orphan_frames"], 1)
        self.assertEqual(decoder.feed(frame(9, 0, 1, GOOD)), GOOD)
        self.assertIsNone(decoder.feed(frames(10, GOOD + b"A" * 40)[0]))
        decoder.finish()
        decoder.finish()
        self.assertEqual(decoder.stats["partial_records"], 1)

    def test_decode_preserves_capture_order_and_reports_loss(self):
        first_record = GOOD + b" field=19" * 7
        pending = frames(4, GOOD + b"A" * 40)[0]
        next_record = frame(5, 0, 1, GOOD + b" status_valid=0")
        good = frames(3, first_record)
        stream = b"".join([good[0], b"W (100) i2c.common: GPIO notice\r\n", good[1], pending, next_record])
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "capture.bin"
            path.write_bytes(stream)
            process = subprocess.run(
                [sys.executable, str(DECODER), "decode", str(path)], capture_output=True, check=True,
            )
            self.assertEqual(process.stdout.splitlines(), [first_record, GOOD + b" status_valid=0"])
            self.assertEqual(path.read_bytes(), stream)
            stats = json.loads(process.stderr)
            self.assertEqual(stats["complete_records"], 2)
            self.assertEqual(stats["partial_records"], 1)
            self.assertEqual(stats["other_lines"], 1)


if __name__ == "__main__":
    unittest.main()
