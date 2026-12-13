"""Independent host checks for the retained ESP32 capture export contract."""

import ctypes as c
import importlib.util
import json
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import threading
import unittest
from unittest import mock

from native import Input, ROOT


COLLECTOR_SPEC = importlib.util.spec_from_file_location(
    "collect_onboard", ROOT / "tools/calibration/collect_onboard.py"
)
collector = importlib.util.module_from_spec(COLLECTOR_SPEC)
COLLECTOR_SPEC.loader.exec_module(collector)


HEADER = struct.Struct("<4sQIIII")
ROW = struct.Struct("<IQIIIIiI")
CAPTURE_CAPACITY = 256
CAPTURE_PAGE_ROWS = 32
BENCH_ERROR_BUSY = -12


class CaptureNative:
    """Build only the capture module: no ESP-IDF, COM port, or network use."""

    def __init__(self):
        compiler = os.environ.get("CALIBRATION_TEST_CC") or str(
            Path.home() / "Documents/Codex/work/treadmill-etape02/work/tools/llvm-mingw-20240619-ucrt-x86_64/bin/clang.exe"
        )
        main = ROOT / "testbench/as5600_onboard/main"
        source = main / "onboard_capture.c"
        if not source.is_file():
            raise AssertionError("capture implementation is missing")
        self.temporary = tempfile.TemporaryDirectory(prefix="capture-export-independent-")
        library = Path(self.temporary.name) / "capture.dll"
        flags = ["-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic"]
        flags += ["-I" + str(ROOT / name) for name in (
            "testbench/as5600_onboard/main",
            "firmware/components/rotation_core/include",
            "firmware/components/bench_types/include",
            "firmware/main/include",
        )]
        try:
            subprocess.run([compiler, *flags, "-shared", str(source), "-o", str(library)],
                           check=True, capture_output=True, text=True)
        except subprocess.CalledProcessError as error:
            raise RuntimeError(error.stdout + error.stderr) from error
        self.lib = c.CDLL(str(library))
        self.lib.onboard_capture_init.argtypes = [c.c_uint64]
        self.lib.onboard_capture_init.restype = None
        self.lib.onboard_capture_record.argtypes = [c.POINTER(Input), c.c_int32]
        self.lib.onboard_capture_record.restype = None
        self.lib.onboard_capture_export.argtypes = [c.c_uint32, c.c_bool, c.c_void_p, c.c_uint32,
                                                    c.POINTER(c.c_uint32)]
        self.lib.onboard_capture_export.restype = c.c_int32

    def close(self):
        import _ctypes
        _ctypes.FreeLibrary(self.lib._handle)
        self.temporary.cleanup()


def transaction(marker):
    """Create a record whose every wire field is independently derivable."""
    scheduled = marker * 10000 + 1
    return Input(scheduled_us=scheduled, start_us=scheduled + 2, end_us=scheduled + 5,
                 native_error=marker, skipped=marker % 5, raw=marker & 0xffff,
                 status=marker & 0xff)


def packet(session, oldest, newest, first, records):
    """Encode a literal protocol packet for PC-side validation only."""
    rows = []
    for sequence, skipped in records:
        rows.append(ROW.pack(sequence, sequence * 10000, 3, 700,
                             (sequence & 0xffff) | (0x20 << 16), 0, 0, skipped))
    return HEADER.pack(b"CAP1", session, oldest, newest, first, len(rows)) + b"".join(rows)


class CaptureExportIndependent(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.native = CaptureNative()
        cls.lib = cls.native.lib

    @classmethod
    def tearDownClass(cls):
        cls.native.close()

    def setUp(self):
        self.lib.onboard_capture_init(0x0123456789ABCDEF)

    def record(self, marker, admission=None):
        if admission is None:
            admission = -marker
        source = transaction(marker)
        self.lib.onboard_capture_record(c.byref(source), admission)

    def export(self, after=0, initial=False):
        buffer = (c.c_uint8 * (HEADER.size + CAPTURE_PAGE_ROWS * ROW.size))()
        length = c.c_uint32(0)
        ret = self.lib.onboard_capture_export(after, initial, buffer, len(buffer), c.byref(length))
        self.assertEqual(ret, 0)
        self.assertGreaterEqual(length.value, HEADER.size)
        self.assertLessEqual(length.value, len(buffer))
        raw = bytes(buffer[:length.value])
        self.assertEqual((len(raw) - HEADER.size) % ROW.size, 0)
        header = HEADER.unpack_from(raw)
        rows = [ROW.unpack_from(raw, HEADER.size + index * ROW.size)
                for index in range((len(raw) - HEADER.size) // ROW.size)]
        self.assertEqual(header[-1], len(rows))
        self.assertLessEqual(len(rows), CAPTURE_PAGE_ROWS)
        return header, rows

    def assert_row(self, row, sequence):
        marker = sequence
        self.assertEqual(row[0], sequence)
        self.assertEqual(row[1], marker * 10000 + 1)
        self.assertEqual(row[2], 2)
        self.assertEqual(row[3], 3)
        self.assertEqual(row[4], (marker & 0xffff) | ((marker & 0xff) << 16))
        self.assertEqual(row[5], marker)
        self.assertEqual(row[6], -marker)
        self.assertEqual(row[7], marker % 5)

    def test_initial_export_is_little_endian_bounded_and_coherent(self):
        for marker in range(1, 41):
            self.record(marker)
        header, rows = self.export(initial=True)
        self.assertEqual(header, (b"CAP1", 0x0123456789ABCDEF, 1, 40, 1, 32))
        for row, sequence in zip(rows, range(1, 33)):
            self.assert_row(row, sequence)

    def test_ring_wrap_and_cursor_pages_recover_every_retained_capture(self):
        for marker in range(1, 301):
            self.record(marker)
        header, rows = self.export(initial=True)
        self.assertEqual(header[:4], (b"CAP1", 0x0123456789ABCDEF, 45, 300))
        recovered = list(rows)
        after = rows[-1][0]
        while after < 300:
            header, rows = self.export(after=after)
            self.assertEqual(header[:4], (b"CAP1", 0x0123456789ABCDEF, 45, 300))
            self.assertTrue(rows)
            self.assertEqual(rows[0][0], after + 1)
            recovered.extend(rows)
            after = rows[-1][0]
        self.assertEqual([row[0] for row in recovered], list(range(45, 301)))
        for row in recovered:
            self.assert_row(row, row[0])

    def test_stale_and_ahead_cursor_never_silently_skip(self):
        for marker in range(1, 261):
            self.record(marker)
        for cursor in (1, 261):
            with self.subTest(cursor=cursor):
                header, rows = self.export(after=cursor)
                self.assertEqual(header[:4], (b"CAP1", 0x0123456789ABCDEF, 5, 260))
                self.assertEqual(header[-1], 0)
                self.assertEqual(rows, [])
        header, rows = self.export(after=4)
        self.assertEqual(header[:4], (b"CAP1", 0x0123456789ABCDEF, 5, 260))
        self.assertEqual(rows[0][0], 5)

    def test_successful_concurrent_exports_never_contain_torn_rows(self):
        for marker in range(1, 33):
            self.record(marker)
        barrier = threading.Barrier(2)
        failures = []

        def writer():
            barrier.wait()
            for marker in range(33, 1001):
                self.record(marker)

        def reader():
            buffer = (c.c_uint8 * (HEADER.size + CAPTURE_PAGE_ROWS * ROW.size))()
            length = c.c_uint32(0)
            barrier.wait()
            for _ in range(3000):
                ret = self.lib.onboard_capture_export(0, True, buffer, len(buffer), c.byref(length))
                if ret == BENCH_ERROR_BUSY:
                    continue
                if ret != 0:
                    failures.append(("return", ret))
                    continue
                raw = bytes(buffer[:length.value])
                if length.value < HEADER.size or (length.value - HEADER.size) % ROW.size:
                    failures.append("invalid length")
                    continue
                header = HEADER.unpack_from(raw)
                if header[0] != b"CAP1" or header[-1] != (length.value - HEADER.size) // ROW.size:
                    failures.append("invalid header")
                    continue
                for index in range(header[-1]):
                    row = ROW.unpack_from(raw, HEADER.size + index * ROW.size)
                    marker = row[0]
                    expected = (marker * 10000 + 1, 2, 3,
                                (marker & 0xffff) | ((marker & 0xff) << 16), marker, -marker, marker % 5)
                    if row[1:] != expected:
                        failures.append(("torn row", row))
                        return

        threads = [threading.Thread(target=writer), threading.Thread(target=reader)]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join(10)
            self.assertFalse(thread.is_alive(), "single-attempt capture API failed to finish")
        self.assertEqual(failures, [])


class CaptureCollectorIndependent(unittest.TestCase):
    def test_decode_rejects_overwritten_cursor_and_reboot(self):
        overwritten = packet(0x12, 45, 300, 0, [])
        with self.assertRaises(collector.ContinuityError):
            collector.decode(overwritten, 0x12, 1)
        rebooted = packet(0x13, 1, 3, 3, [(3, 0)])
        with self.assertRaises(collector.ContinuityError):
            collector.decode(rebooted, 0x12, 2)

    def test_retry_after_wifi_gap_preserves_the_complete_order(self):
        first = packet(0x44, 1, 2, 1, [(1, 0), (2, 0)])
        third = packet(0x44, 1, 3, 3, [(3, 0)])
        ticks = iter((0.0, 0.0, 0.01, 0.02, 0.03, 0.04, 1.0))
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "captures.jsonl"
            with mock.patch.object(collector, "fetch", side_effect=(first, None, third)), \
                 mock.patch.object(collector.time, "monotonic", side_effect=ticks), \
                 mock.patch.object(collector.time, "sleep"):
                result = collector.collect("192.0.2.1", 80, output, 0.5)
            documents = [json.loads(line) for line in output.read_text(encoding="utf-8").splitlines()]
        self.assertEqual(result, {"records": 3, "last_sequence": 3, "interruptions": 1, "skipped_slots": 0})
        self.assertEqual(documents[0], {"schema": 1, "source": "REAL", "session": "0000000000000044", "period_us": 10000})
        self.assertEqual([document["sequence"] for document in documents[1:]], [1, 2, 3])


if __name__ == "__main__":
    unittest.main()
