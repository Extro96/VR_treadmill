"""Component checks against the actual portable C implementation (no hardware)."""
import ctypes
import _ctypes
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
CLANG = Path(sys.argv.pop(1)) if len(sys.argv) > 1 else Path("clang")
TEMP = tempfile.TemporaryDirectory(prefix="calibration-core-")
LIBRARY = Path(TEMP.name) / "calibration_core.dll"
subprocess.run([str(CLANG), "-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic",
                "-shared", str(ROOT / "main/calibration_core.c"), "-o", str(LIBRARY)], check=True)
LIB = ctypes.CDLL(str(LIBRARY))


class Command(ctypes.Structure):
    _fields_ = [("run_id", ctypes.c_uint32), ("period_ms", ctypes.c_uint32),
                ("count", ctypes.c_uint32), ("at_rest", ctypes.c_bool),
                ("export_run", ctypes.c_bool)]


LIB.cal_parse.argtypes = [ctypes.c_void_p, ctypes.c_uint32, ctypes.POINTER(Command)]
LIB.cal_parse.restype = ctypes.c_int32
LIB.cal_due_slot.argtypes = [ctypes.c_uint64, ctypes.c_uint64, ctypes.c_uint32,
                            ctypes.POINTER(ctypes.c_uint32)]
LIB.cal_due_slot.restype = ctypes.c_uint64


class CoreTests(unittest.TestCase):
    def test_numeric_boundaries(self):
        for line, expected in [(b"RUN 0 10 1 0", (0, 10, 1, False)),
                               (b"RUN 4294967295 5000 2048 1\r", (4294967295, 5000, 2048, True)),
                               (b"RUN 1 10 256 0", (1, 10, 256, False)),
                               (b"RUN 1 10 257 0", (1, 10, 257, False))]:
            value = Command()
            self.assertEqual(LIB.cal_parse(line, len(line), ctypes.byref(value)), 0)
            self.assertEqual((value.run_id, value.period_ms, value.count, value.at_rest), expected)
            self.assertFalse(value.export_run)

    def test_invalid_is_transactional(self):
        invalid = [b"", b"RUN", b"EXPORT ", b"export", b"RUN 1 9 1 0", b"RUN 1 5001 1 0",
                   b"RUN 1 10 0 0", b"RUN 1 10 2049 0", b"RUN 1 10 1 2", b"RUN 4294967296 10 1 0",
                   b"RUN -1 10 1 0", b"RUN +1 10 1 0", b"RUN 1 10 1", b"RUN 1 10 1 0 0",
                   b"RUN  1 10 1 0", b"RUN 1 10 1 0 ", b"RUN 1 10 1 0\x00", b"A" * 80,
                   b"RUN 999999999999999999999999999999999999999999999999999 10 1 0"]
        for line in invalid:
            value = Command(123, 123, 123, True, True)
            before = bytes(value)
            self.assertNotEqual(LIB.cal_parse(line, len(line), ctypes.byref(value)), 0, line)
            self.assertEqual(bytes(value), before)
        self.assertNotEqual(LIB.cal_parse(None, 1, None), 0)

    def test_export_and_line_limit(self):
        value = Command()
        for line in (b"EXPORT", b"EXPORT\r"):
            self.assertEqual(LIB.cal_parse(line, len(line), ctypes.byref(value)), 0)
            self.assertTrue(value.export_run)
        # 79 payload bytes plus LF is valid; leading zeroes do not overflow.
        line = b"RUN " + b"0" * 68 + b" 10 1 0"
        self.assertEqual(len(line), 79)
        self.assertEqual(LIB.cal_parse(line, len(line), ctypes.byref(value)), 0)

    def test_grid_without_tick_rounding(self):
        for next_us, now_us, period, expected, skipped in [
                (11000, 10999, 11000, 11000, 0), (11000, 11000, 11000, 11000, 0),
                (11000, 21999, 11000, 11000, 0), (11000, 22000, 11000, 22000, 1),
                (11000, 49999, 11000, 44000, 3), (2**32, 2**32 + 34000, 17000, 2**32 + 34000, 2)]:
            lost = ctypes.c_uint32()
            self.assertEqual(LIB.cal_due_slot(next_us, now_us, period, ctypes.byref(lost)), expected)
            self.assertEqual(lost.value, skipped)


if __name__ == "__main__":
    result = unittest.main(exit=False).result
    _ctypes.FreeLibrary(LIB._handle)
    TEMP.cleanup()
    sys.exit(0 if result.wasSuccessful() else 1)
