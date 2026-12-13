"""Independent G6 checks derived from frozen AS5600 protocol 1.

Run with: python -m unittest discover -s tests/calibration -v
No hardware is opened. Fixtures do not import developer tests.
"""

import copy
import ctypes
import importlib.util
import json
import math
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location("calibration_g6", ROOT / "tools/calibration/calibration.py")
cal = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(cal)


def records(values=(4094, 4095, 0, 1)):
    begin = {"schema": 1, "type": "begin", "run_id": 4294967295,
             "period_ms": 10, "count": len(values), "at_rest": True,
             "capacity": 256, "schedule": "absolute_grid_no_catchup", "wifi": False,
             "sdk_version": "v6.1.1", "cpu_mhz": 160, "tick_hz": 100,
             "core": 0, "priority": 1, "bus_hz": 100000, "timeout_ms": 100,
             "internal_pullup": True, "source_sha256": "a" * 64,
             "sdkconfig_sha256": "F" * 64}
    samples = [{"schema": 1, "type": "sample", "run_id": begin["run_id"],
                "index": i, "scheduled_us": str(30000 + 10000 * i),
                "start_us": str(30000 + 10000 * i),
                "end_us": str(30100 + 10000 * i), "native_error": 0,
                "raw": value, "status": 32} for i, value in enumerate(values)]
    end = {"schema": 1, "type": "end", "run_id": begin["run_id"],
           "requested": len(values), "retained": len(values), "lost": 0,
           "truncated": False, "complete": True, "skipped_slots": 0}
    return [begin, *samples, end]


def wire(items):
    return b"I (0) SDK native logging\n" + b"".join(
        b"CAL " + json.dumps(item, separators=(",", ":")).encode("ascii") + b"\r\n"
        for item in items)


class IndependentMetrics(unittest.TestCase):
    def test_exact_nearest_rank_on_unsorted_101_values(self):
        self.assertEqual(cal.summary(list(range(101, 0, -1))),
                         {"count": 101, "min": 1, "p50": 51, "p95": 96, "p99": 100, "max": 101})
        self.assertEqual(cal.summary([]),
                         {"count": 0, "min": None, "p50": None, "p95": None, "p99": None, "max": None})

    def test_duration_threshold_and_native_failures_are_independent(self):
        data = records((1, 1, 1, 1))
        for sample, duration in zip(data[1:-1], (1999, 2000, 2001, 9000)):
            sample["end_us"] = str(int(sample["start_us"]) + duration)
        data[4].update(native_error=-2147483648, raw=None, status=None)
        result = cal.analyze(cal.parse_dataset(wire(data)))
        self.assertEqual(result["sdk_duration_us"]["success"],
                         {"count": 3, "min": 1999, "p50": 2000, "p95": 2001, "p99": 2001, "max": 2001})
        self.assertEqual(result["sdk_duration_us"]["failure"]["p50"], 9000)
        self.assertEqual(result["successful_duration_gt_2000_us_count"], 1)
        self.assertEqual(result["native_error_count"], 1)
        self.assertEqual(result["native_error_rate"], .25)
        self.assertIsNone(result["noise"])

    def test_both_wrap_directions_exact_stationary_fluctuation(self):
        for values in ((4094, 4095, 0, 1), (1, 0, 4095, 4094)):
            noise = cal.analyze(cal.parse_dataset(wire(records(values))))["noise"]
            self.assertEqual(noise["raw_counts"]["spread"], 3)
            for key in ("population_stddev", "rms_about_mean"):
                self.assertAlmostEqual(noise["raw_counts"][key], math.sqrt(1.25))
                self.assertAlmostEqual(noise["degrees"][key], math.sqrt(1.25) * 360 / 4096)

    def test_all_magnetic_fault_combinations_and_half_turn(self):
        for status in (0, 8, 16, 24, 40, 48, 56):
            data = records()
            data[2]["status"] = status
            self.assertIsNone(cal.analyze(cal.parse_dataset(wire(data)))["noise"], status)
        for values in ((0, 2048), (2048, 0)):
            self.assertIsNone(cal.analyze(cal.parse_dataset(wire(records(values))))["noise"])
        data = records()
        data[0]["at_rest"] = False
        self.assertIsNone(cal.analyze(cal.parse_dataset(wire(data)))["noise"])

    def test_grid_origin_skips_lateness_deadline_strict_boundary(self):
        data = records((0, 0))
        data[1]["end_us"] = "40000"  # Equality is not an overrun.
        data[2].update(scheduled_us="60000", start_us="60003", end_us="70001")
        data[-1]["skipped_slots"] = 2
        result = cal.analyze(cal.parse_dataset(wire(data)))
        self.assertEqual(result["skipped_slots"], 2)
        self.assertEqual(result["deadline_overrun_count"], 1)
        self.assertEqual(result["start_interval_us"]["p50"], 30003)
        self.assertEqual(result["lateness_us"]["max"], 3)

    def test_minimum_and_maximum_dataset_boundaries(self):
        for count, period in ((1, 5000), (256, 10)):
            data = records(tuple([0] * count))
            data[0]["period_ms"] = period
            result = cal.analyze(cal.parse_dataset(wire(data)))
            self.assertEqual(result["retained"], count)
            self.assertEqual(result["noise"]["raw_counts"]["spread"], 0)


class IndependentProtocol(unittest.TestCase):
    def test_required_metadata_types_and_integer_limits(self):
        for location, key, value in ((0, "run_id", 2**32), (0, "period_ms", 9),
                                    (0, "period_ms", 5001), (0, "count", 257),
                                    (0, "priority", True), (0, "internal_pullup", 1),
                                    (1, "native_error", -2147483649), (1, "raw", -1),
                                    (1, "status", True), (1, "scheduled_us", 30000),
                                    (1, "start_us", "18446744073709551616"),
                                    (1, "end_us", "3e4"), (1, "index", False),
                                    (-1, "complete", 1), (-1, "skipped_slots", 2**32)):
            with self.subTest(key=key, value=value):
                data = records()
                data[location][key] = value
                with self.assertRaises(cal.ProtocolError):
                    cal.parse_dataset(wire(data))

    def test_corruption_restart_order_and_incomplete_rejection(self):
        data = records()
        alternatives = [data[:-1], data[:2] + data[3:], data[:2] + [data[1]] + data[2:],
                        [data[0], data[2], data[1], *data[3:]], data + data,
                        data[:2] + [{"schema": 1, "type": "ready"}] + data[2:]]
        for field, value in (("requested", 3), ("lost", 1), ("truncated", True),
                             ("complete", False), ("skipped_slots", 1)):
            broken = copy.deepcopy(data)
            broken[-1][field] = value
            alternatives.append(broken)
        for broken in alternatives:
            with self.assertRaises(cal.ProtocolError):
                cal.parse_dataset(wire(broken))
        for suffix in (b"rst:0x1\n", b"ESP-ROM:restart\n", b"ets Jun 8 2016\n",
                       b'CAL {"schema":1,"type":"error","code":"terminal_sdk"}\n'):
            with self.assertRaises(cal.ProtocolError):
                cal.parse_dataset(wire(data) + suffix)

    def test_failed_calls_must_be_null_and_schedules_must_be_consistent(self):
        for field, value in (("raw", 0), ("status", 0)):
            data = records()
            data[1].update(native_error=263, raw=None, status=None)
            data[1][field] = value
            with self.assertRaises(cal.ProtocolError):
                cal.parse_dataset(wire(data))
        for updates in ({"scheduled_us": "40001"}, {"start_us": "30099"},
                        {"end_us": "39999"}, {"run_id": 1}):
            data = records()
            data[2].update(updates)
            with self.assertRaises(cal.ProtocolError):
                cal.parse_dataset(wire(data))


class SerialFailure(unittest.TestCase):
    def test_error_record_sends_only_one_run_and_preserves_raw(self):
        incoming = b'CAL {"schema":1,"type":"error","code":"invalid_command"}\n'

        class Serial:
            writes = []
            closed = False

            def __init__(self, **kwargs):
                pass

            def open(self):
                pass

            def write(self, payload):
                self.writes.append(payload)
                return len(payload)

            def read(self, length):
                return incoming

            def close(self):
                type(self).closed = True

        with tempfile.TemporaryDirectory() as temporary, patch.dict(sys.modules, {"serial": SimpleNamespace(Serial=Serial)}):
            args = SimpleNamespace(command="capture", already_ready=True, run_id=5,
                                   period_ms=50, count=128, at_rest=True, baud=115200,
                                   timeout=600, port="NEVER_OPEN_REAL_PORT", output=Path(temporary))
            with self.assertRaises(cal.ProtocolError):
                cal.capture(args)
            self.assertEqual(Serial.writes, [b"RUN 5 50 128 1\n"])
            self.assertTrue(Serial.closed)
            self.assertEqual((Path(temporary) / "raw.log").read_bytes(), incoming)


class IndependentC(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temporary = tempfile.TemporaryDirectory(prefix="calibration-g6-")
        library = Path(cls.temporary.name) / "core.dll"
        local_clang = Path.home() / "Documents/Codex/work/treadmill-etape02/work/tools/llvm-mingw-20240619-ucrt-x86_64/bin/clang.exe"
        compiler = os.environ.get("CALIBRATION_TEST_CC") or (str(local_clang) if local_clang.is_file() else None)
        if compiler is None:
            raise RuntimeError("set CALIBRATION_TEST_CC to a native host compiler supporting Windows shared DLLs; SDK cross-clang is unsuitable")
        subprocess.run([compiler, "-std=c11", "-Wall", "-Wextra",
                        "-Werror", "-pedantic", "-shared",
                        str(ROOT / "testbench/as5600_calibration/main/calibration_core.c"),
                        "-o", str(library)], check=True, capture_output=True)
        cls.lib = ctypes.CDLL(str(library))

        class Command(ctypes.Structure):
            _fields_ = [("run_id", ctypes.c_uint32), ("period_ms", ctypes.c_uint32),
                        ("count", ctypes.c_uint32), ("at_rest", ctypes.c_bool),
                        ("export_run", ctypes.c_bool)]

        cls.command = Command
        cls.lib.cal_parse.argtypes = [ctypes.c_void_p, ctypes.c_uint32, ctypes.POINTER(Command)]
        cls.lib.cal_parse.restype = ctypes.c_int32
        cls.lib.cal_due_slot.argtypes = [ctypes.c_uint64, ctypes.c_uint64, ctypes.c_uint32,
                                         ctypes.POINTER(ctypes.c_uint32)]
        cls.lib.cal_due_slot.restype = ctypes.c_uint64

    @classmethod
    def tearDownClass(cls):
        # Windows keeps the loaded DLL mapped; TemporaryDirectory handles cleanup warning.
        import _ctypes
        _ctypes.FreeLibrary(cls.lib._handle)
        cls.temporary.cleanup()

    def test_line_limit_crlf_binary_and_each_numeric_field_overflow(self):
        for payload in (b"RUN " + b"0" * 68 + b" 10 1 0",
                        b"RUN " + b"0" * 67 + b" 10 1 0\r"):
            self.assertEqual(len(payload), 79)
            command = self.command()
            self.assertEqual(self.lib.cal_parse(payload, len(payload), ctypes.byref(command)), 0)
        invalid = [b"RUN 1 10 1 0\r\r", b"RUN\t1 10 1 0", b"RUN 1 10 1 0\n",
                   b"RUN 1 10 1 0\xff", b"EXPORT\x00", b"0" * 80]
        fields = [b"1", b"10", b"1", b"0"]
        for i in range(4):
            changed = fields.copy()
            changed[i] = b"4294967296"
            invalid.append(b"RUN " + b" ".join(changed))
        for payload in invalid:
            command = self.command(91, 51, 128, True, True)
            before = bytes(command)
            self.assertNotEqual(self.lib.cal_parse(payload, len(payload), ctypes.byref(command)), 0, payload)
            self.assertEqual(bytes(command), before)
        self.assertNotEqual(self.lib.cal_parse(None, 1, ctypes.byref(command)), 0)
        self.assertNotEqual(self.lib.cal_parse(b"EXPORT", 6, None), 0)

    def test_grid_selects_latest_due_and_saturates_instead_of_wrapping(self):
        for now, expected, skipped in ((9999, 10000, 0), (19999, 10000, 0),
                                       (20000, 20000, 1), (99999, 90000, 8),
                                       (2**64 - 1, 18446744073709550000, 2**32 - 1)):
            count = ctypes.c_uint32(123)
            self.assertEqual(self.lib.cal_due_slot(10000, now, 10000, ctypes.byref(count)), expected)
            self.assertEqual(count.value, skipped)


if __name__ == "__main__":
    unittest.main()
