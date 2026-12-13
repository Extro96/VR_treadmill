"""Independent prospective protocol-2 capacity, preflight and legacy checks."""

import copy
import hashlib
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

import test_validation as baseline

cal = baseline.cal
records = baseline.records
wire = baseline.wire


def versioned(count, schema):
    result = records(tuple([0] * count))
    for record in result:
        record["schema"] = schema
    result[0]["capacity"] = {1: 256, 2: 2048}[schema]
    return result


class LongProtocol(unittest.TestCase):
    def test_capacity_is_explicit_and_versioned(self):
        for schema, count in ((1, 1), (1, 256), (2, 1), (2, 2048)):
            data = cal.parse_dataset(wire(versioned(count, schema)))
            self.assertEqual(len(data["samples"]), count)
            self.assertEqual(cal.analyze(data)["retained"], count)
        for schema, count in ((1, 257), (2, 2049)):
            with self.assertRaises(cal.ProtocolError):
                cal.parse_dataset(wire(versioned(count, schema)))
        for schema, capacity in ((1, 2048), (2, 256), (2, True)):
            data = versioned(1, schema)
            data[0]["capacity"] = capacity
            with self.assertRaises(cal.ProtocolError):
                cal.parse_dataset(wire(data))

    def test_missing_last_duplicate_and_mixed_records_rejected(self):
        original = versioned(2048, 2)
        for data in (original[:-2] + [original[-1]], original[:-1],
                     original[:1025] + [original[1024]] + original[1025:]):
            with self.assertRaises(cal.ProtocolError):
                cal.parse_dataset(wire(data))
        for index in (0, 1, 2048, -1):
            data = copy.deepcopy(original)
            data[index]["schema"] = 1
            with self.assertRaises(cal.ProtocolError):
                cal.parse_dataset(wire(data))
        for schema in (True, 0, 3):
            data = versioned(1, 2)
            data[1]["schema"] = schema
            with self.assertRaises(cal.ProtocolError):
                cal.parse_dataset(wire(data))

    def test_all_saved_actual_v1_logs_still_parse_without_mutation(self):
        folder = Path.home() / "Documents/Projet/Treadmill_VR/work/calibration"
        paths = sorted(folder.rglob("raw.log"))
        self.assertGreaterEqual(len(paths), 7, "legacy target fixture evidence missing")
        for path in paths:
            with self.subTest(path=path.parent.name):
                before = path.read_bytes()
                data = cal.parse_dataset(before)
                self.assertEqual(data["begin"]["schema"], 1)
                self.assertLessEqual(len(data["samples"]), 256)
                self.assertEqual(hashlib.sha256(path.read_bytes()).digest(), hashlib.sha256(before).digest())

    def test_run_budget_rejected_before_serial_constructor(self):
        # Bound includes N*period plus (N+control)*2048*10/baud plus margin.
        for timeout, period, count in ((180, 10, 2048), (3600, 5000, 2048)):
            with tempfile.TemporaryDirectory() as temporary, patch.dict(
                    sys.modules, {"serial": SimpleNamespace(Serial=lambda **kwargs: self.fail("serial constructed before preflight"))}):
                args = SimpleNamespace(command="capture", already_ready=True, run_id=12,
                                       period_ms=period, count=count, at_rest=False,
                                       baud=115200, timeout=timeout, port="NEVER_OPEN_REAL_PORT",
                                       output=Path(temporary))
                with self.assertRaises(cal.ProtocolError):
                    cal.capture(args)

    def test_maximum_run_then_export_exact_wire_and_cal_memory_preserved(self):
        raw = (b'CALMEM {"run_id":4294967295,"phase":"before"}\n' +
               wire(versioned(2048, 2)) + b'CALMEM {"run_id":4294967295,"phase":"after"}\n')

        class Serial:
            writes = []

            def __init__(self, **kwargs):
                self.closed = False

            def open(self):
                pass

            def write(self, payload):
                type(self).writes.append(payload)
                return len(payload)

            def read(self, length):
                return raw

            def close(self):
                self.closed = True

        datasets = []
        for operation, expected in (("capture", b"RUN 4294967295 10 2048 0\n"), ("export", b"EXPORT\n")):
            with tempfile.TemporaryDirectory() as temporary, patch.dict(sys.modules, {"serial": SimpleNamespace(Serial=Serial)}):
                args = SimpleNamespace(command=operation, already_ready=True, run_id=4294967295,
                                       period_ms=10, count=2048, at_rest=False,
                                       baud=115200, timeout=600, port="NEVER_OPEN_REAL_PORT",
                                       output=Path(temporary))
                # Align the independent fixture's at_rest flag with the request.
                response = raw.replace(b'"at_rest":true', b'"at_rest":false')
                with patch.object(Serial, "read", return_value=response):
                    captured = cal.capture(args)
                self.assertEqual(captured, response)
                self.assertEqual(Serial.writes[-1], expected)
                self.assertEqual((Path(temporary) / "raw.log").read_bytes(), response)
                datasets.append(cal.parse_dataset(captured))
        self.assertEqual(datasets[0], datasets[1])


class LongC(baseline.IndependentC):
    # Inherit compilation/setup only; prior parser/scheduler checks remain in their suite.
    test_line_limit_crlf_binary_and_each_numeric_field_overflow = None
    test_grid_selects_latest_due_and_saturates_instead_of_wrapping = None

    def test_current_parser_2048_max_2049_rejects_transactionally(self):
        import ctypes
        for count in (1, 256, 2048):
            command = self.command()
            payload = f"RUN 4294967295 10 {count} 0".encode("ascii")
            self.assertEqual(self.lib.cal_parse(payload, len(payload), ctypes.byref(command)), 0)
            self.assertEqual(command.count, count)
        command = self.command(91, 51, 128, True, True)
        before = bytes(command)
        payload = b"RUN 1 10 2049 0"
        self.assertNotEqual(self.lib.cal_parse(payload, len(payload), ctypes.byref(command)), 0)
        self.assertEqual(bytes(command), before)


if __name__ == "__main__":
    unittest.main()
