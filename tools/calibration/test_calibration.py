"""Component tests: strict protocol boundaries, timing, unwrap and serial safety."""

import copy
import json
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

import calibration as cal


def fixture(raw_values=(4095, 0, 1), schema=1):
    begin = dict(schema=schema, type="begin", run_id=7, period_ms=10,
                 count=len(raw_values), at_rest=True, capacity=cal.SCHEMA_CAPACITIES[schema],
                 schedule="absolute_grid_no_catchup", wifi=False,
                 sdk_version="v6.1.1", cpu_mhz=160, tick_hz=100,
                 core=0, priority=1, bus_hz=100000, timeout_ms=100,
                 internal_pullup=True, source_sha256="a" * 64,
                 sdkconfig_sha256="B" * 64)
    samples = [dict(schema=schema, type="sample", run_id=7, index=i,
                    scheduled_us=str(10000 * (i + 1)),
                    start_us=str(10000 * (i + 1) + 10),
                    end_us=str(10000 * (i + 1) + 110), native_error=0,
                    raw=raw, status=0x20) for i, raw in enumerate(raw_values)]
    end = dict(schema=schema, type="end", run_id=7, requested=len(samples),
               retained=len(samples), lost=0, truncated=False,
               complete=True, skipped_slots=0)
    return [begin, *samples, end]


def encode(records):
    return b"SDK log\n" + b"".join(b"CAL " + json.dumps(r).encode() + b"\n" for r in records)


class ProtocolTests(unittest.TestCase):
    def test_schema_capacity_boundaries_and_analysis_version(self):
        for schema, capacity in ((1, 256), (2, 2048)):
            for count in (1, capacity):
                with self.subTest(schema=schema, count=count):
                    records = fixture((0,) * count, schema=schema)
                    dataset = cal.parse_dataset(encode(records))
                    self.assertEqual(len(dataset["samples"]), count)
                    self.assertEqual(cal.analyze(dataset)["schema"], schema)
            for count in (0, capacity + 1):
                with self.subTest(schema=schema, count=count), self.assertRaises(cal.ProtocolError):
                    cal.parse_dataset(encode(fixture((0,) * count, schema=schema)))
            records = fixture(schema=schema)
            records[0]["capacity"] = 2048 if schema == 1 else 256
            with self.assertRaises(cal.ProtocolError):
                cal.parse_dataset(encode(records))

    def test_mixed_and_unknown_schemas_including_control_records(self):
        for index in range(len(fixture(schema=2))):
            records = fixture(schema=2)
            records[index]["schema"] = 1
            if index == 0:
                records[index]["capacity"] = 256
            with self.subTest(index=index), self.assertRaisesRegex(cal.ProtocolError, "mixed"):
                cal.parse_dataset(encode(records))
        for kind in ("ready", "error"):
            for placement in ("before", "after"):
                record = dict(schema=1, type=kind, code="bad")
                records = ([record] + fixture(schema=2) if placement == "before" else
                           fixture(schema=2) + [record])
                with self.subTest(kind=kind, placement=placement), self.assertRaises(cal.ProtocolError):
                    cal.parse_dataset(encode(records))
        for schema in (0, 3, True, "2"):
            with self.subTest(schema=schema), self.assertRaises(cal.ProtocolError):
                cal.parse_record(encode([dict(schema=schema, type="ready")]).splitlines(keepends=True)[1])

    def test_missing_last_of_2048_and_calmem_preserved(self):
        records = fixture((0,) * 2048, schema=2)
        for incomplete in (records[:-2], records[:-2] + [records[-1]]):
            with self.assertRaises(cal.ProtocolError):
                cal.parse_dataset(encode(incomplete))
        raw = b'CALMEM {"phase":"before"}\n' + encode(records) + b'CALMEM {"phase":"after"}\n'
        with tempfile.TemporaryDirectory() as directory:
            cal.write_outputs(raw, Path(directory))
            self.assertEqual((Path(directory) / "raw.log").read_bytes(), raw)
            self.assertEqual(json.loads((Path(directory) / "analysis.json").read_bytes())["schema"], 2)

    def test_wrap_noise_and_exact_quantiles(self):
        result = cal.analyze(cal.parse_dataset(encode(fixture())))
        noise = result["noise"]
        self.assertEqual(noise["raw_counts"]["spread"], 2)
        self.assertAlmostEqual(noise["raw_counts"]["population_stddev"], (2 / 3) ** .5)
        self.assertAlmostEqual(noise["raw_counts"]["rms_about_mean"], (2 / 3) ** .5)
        self.assertAlmostEqual(noise["degrees"]["spread"], 2 * 360 / 4096)
        self.assertEqual(cal.summary(list(range(1, 21))),
                         dict(count=20, min=1, p50=10, p95=19, p99=20, max=20))
        self.assertIsNone(cal.summary([])["p50"])

    def test_native_error_and_successful_slow_separate(self):
        records = fixture()
        records[1]["end_us"] = "13011"  # ESP_OK and >2000 us.
        records[2].update(native_error=-1, raw=None, status=None, end_us="23020")
        result = cal.analyze(cal.parse_dataset(encode(records)))
        self.assertEqual(result["native_error_count"], 1)
        self.assertEqual(result["native_error_rate"], 1 / 3)
        self.assertEqual(result["successful_duration_gt_2000_us_count"], 1)
        self.assertEqual(result["sdk_duration_us"]["failure"]["max"], 3010)
        self.assertIsNone(result["noise"])

    def test_skipped_slots_deadline_and_measured_intervals(self):
        records = fixture((1, 2))
        records[1]["end_us"] = "25001"
        records[2].update(scheduled_us="30000", start_us="30020", end_us="30100")
        records[-1]["skipped_slots"] = 1
        result = cal.analyze(cal.parse_dataset(encode(records)))
        self.assertEqual(result["deadline_overrun_count"], 1)
        self.assertEqual(result["start_interval_us"]["max"], 20010)
        self.assertEqual(result["lateness_us"]["max"], 20)

    def test_noise_gates(self):
        for change in ("moving", "magnet", "halfturn"):
            with self.subTest(change=change):
                records = fixture((0, 1))
                if change == "moving":
                    records[0]["at_rest"] = False
                elif change == "magnet":
                    records[1]["status"] = 0x30
                else:
                    records[2]["raw"] = 2048
                result = cal.analyze(cal.parse_dataset(encode(records)))
                self.assertIsNone(result["noise"])
                self.assertIsNotNone(result["noise_unavailable_reason"])

    def test_strict_field_failures(self):
        cases = [(0, "count", True), (0, "at_rest", 1), (0, "wifi", True),
                 (0, "source_sha256", "bad"), (0, "capacity", 257),
                 (0, "schema", True), (0, "sdk_version", None),
                 (1, "raw", 4096), (1, "raw", True), (1, "status", 256),
                 (1, "native_error", 2 ** 31), (1, "native_error", True),
                 (1, "start_us", 10010), (1, "start_us", "-1"),
                 (1, "start_us", str(2 ** 64)), (1, "end_us", "0"),
                 (1, "index", 1), (1, "run_id", 8), (1, "native_error", -1),
                 (2, "scheduled_us", "20001"), (2, "start_us", "10000"),
                 (-1, "retained", 2), (-1, "lost", 1), (-1, "truncated", True),
                 (-1, "complete", False), (-1, "skipped_slots", 1)]
        for index, field, value in cases:
            with self.subTest(index=index, field=field, value=value):
                records = fixture()
                records[index][field] = value
                with self.assertRaises(cal.ProtocolError):
                    cal.parse_dataset(encode(records))

    def test_missing_fields_and_records(self):
        original = fixture()
        for index, record in enumerate(original):
            for key in record:
                records = copy.deepcopy(original)
                del records[index][key]
                with self.subTest(index=index, key=key), self.assertRaises(cal.ProtocolError):
                    cal.parse_dataset(encode(records))
        for records in (original[:-1], original[1:], original[:2] + original[3:],
                        original[:2] + [original[1]] + original[2:], original + original,
                        original[:2] + [dict(schema=1, type="ready")] + original[2:],
                        original + [dict(schema=1, type="error", code="bad")]):
            with self.assertRaises(cal.ProtocolError):
                cal.parse_dataset(encode(records))

    def test_json_and_line_failures(self):
        for raw in (encode(fixture()).rstrip(b"\n"), b"CAL {}\n", b"CAL []\n",
                    b'CAL {"schema":1,"schema":1,"type":"ready"}\n',
                    b'CAL {"schema":1,"type":"ready","x":NaN}\n',
                    b"CAL " + b" " * 2048 + b"\n", encode(fixture()) + b"rst:0x1\n"):
            with self.assertRaises(cal.ProtocolError):
                cal.parse_dataset(raw)

    def test_uint64_limit_and_single_sample(self):
        records = fixture((2,))
        records[1].update(scheduled_us=str(2 ** 64 - 1), start_us=str(2 ** 64 - 1),
                          end_us=str(2 ** 64 - 1))
        result = cal.analyze(cal.parse_dataset(encode(records)))
        self.assertEqual(result["noise"]["raw_counts"]["rms_about_mean"], 0)
        self.assertIsNone(result["start_interval_us"]["min"])

    def test_offline_outputs_and_failed_capture_retention(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source = root / "fixture.log"
            source.write_bytes(encode(fixture()))
            output = root / "result"
            self.assertEqual(cal.main(["analyze", str(source), "--output", str(output)]), 0)
            self.assertEqual({p.name for p in output.iterdir()},
                             {"raw.log", "dataset.json", "analysis.json", "samples.csv"})
            self.assertEqual(len((output / "samples.csv").read_text().splitlines()), 4)
            source.write_bytes(encode(fixture()[:-1]))
            with self.assertRaises(cal.ProtocolError):
                cal.write_outputs(source.read_bytes(), root / "failed")
            self.assertEqual((root / "failed/raw.log").read_bytes(), source.read_bytes())
            self.assertFalse((root / "failed/dataset.json").exists())


class FakeSerial:
    instances = []
    incoming = []

    def __init__(self, **kwargs):
        self.kwargs = kwargs
        self.writes = []
        self.closed = False
        self.incoming = list(type(self).incoming)
        type(self).instances.append(self)

    def open(self):
        assert self.dtr is False and self.rts is False

    def write(self, data):
        self.writes.append(data)
        return len(data)

    def read(self, size):
        return self.incoming.pop(0) if self.incoming else b""

    def close(self):
        self.closed = True


class CaptureTests(unittest.TestCase):
    def test_run_once_and_export_without_acquisition(self):
        for command, already, expected in (("capture", False, b"RUN 7 10 3 1\n"),
                                           ("export", True, b"EXPORT\n")):
            FakeSerial.incoming = ([b'CAL {"schema":1,"type":"ready"}\n'] if not already else []) + [encode(fixture())]
            with tempfile.TemporaryDirectory() as directory, patch.dict(sys.modules, {"serial": SimpleNamespace(Serial=FakeSerial)}):
                args = SimpleNamespace(command=command, already_ready=already, run_id=7,
                                       period_ms=10, count=3, at_rest=True, baud=115200,
                                       timeout=60, port="COM3", output=Path(directory))
                dataset = cal.parse_dataset(cal.capture(args))
                self.assertEqual(dataset["begin"]["run_id"], 7)
                connection = FakeSerial.instances[-1]
                self.assertEqual(connection.writes, [expected])
                self.assertTrue(connection.closed)
                self.assertIsNone(connection.kwargs["port"])

    def test_timeout_no_retry_and_raw_retained(self):
        FakeSerial.incoming = [b'CAL {"schema":1,"type":"ready"}\n']
        with tempfile.TemporaryDirectory() as directory, patch.dict(sys.modules, {"serial": SimpleNamespace(Serial=FakeSerial)}), patch.object(cal.time, "monotonic", side_effect=[0, 0, 61]):
            args = SimpleNamespace(command="capture", already_ready=False, run_id=7,
                                   period_ms=10, count=3, at_rest=True, baud=115200,
                                   timeout=60, port="COM3", output=Path(directory))
            with self.assertRaises(cal.ProtocolError):
                cal.capture(args)
            self.assertEqual(FakeSerial.instances[-1].writes, [b"RUN 7 10 3 1\n"])
            self.assertTrue(FakeSerial.instances[-1].closed)
            self.assertEqual((Path(directory) / "raw.log").read_bytes(), FakeSerial.incoming[0])

    def test_preflight_rejects_before_serial_creation_or_run(self):
        self.assertEqual(cal.required_timeout_seconds(10, 2048, 115200), 391)
        self.assertEqual(cal.required_timeout_seconds(50, 128, 115200), 36)
        for baud, timeout in ((115200, 180), (115200, 390), (9600, 3600)):
            with tempfile.TemporaryDirectory() as directory, patch.dict(sys.modules, {"serial": SimpleNamespace(Serial=FakeSerial)}):
                prior_instances = len(FakeSerial.instances)
                args = SimpleNamespace(command="capture", already_ready=True, run_id=7,
                                       period_ms=10, count=2048, at_rest=True, baud=baud,
                                       timeout=timeout, port="COM3", output=Path(directory) / "new")
                with self.subTest(baud=baud, timeout=timeout), self.assertRaisesRegex(cal.ProtocolError, "no port opened"):
                    cal.capture(args)
                self.assertEqual(len(FakeSerial.instances), prior_instances)
                self.assertFalse(args.output.exists())

    def test_schema2_run_once_at_maximum(self):
        FakeSerial.incoming = [b'CAL {"schema":2,"type":"ready"}\n',
                               encode(fixture((0,) * 2048, schema=2))]
        with tempfile.TemporaryDirectory() as directory, patch.dict(sys.modules, {"serial": SimpleNamespace(Serial=FakeSerial)}):
            args = SimpleNamespace(command="capture", already_ready=False, run_id=7,
                                   period_ms=10, count=2048, at_rest=True, baud=115200,
                                   timeout=600, port="COM3", output=Path(directory))
            self.assertEqual(len(cal.parse_dataset(cal.capture(args))["samples"]), 2048)
            self.assertEqual(FakeSerial.instances[-1].writes, [b"RUN 7 10 2048 1\n"])

    def test_legacy_ready_cannot_admit_2048(self):
        FakeSerial.incoming = [b'CAL {"schema":1,"type":"ready"}\n']
        with tempfile.TemporaryDirectory() as directory, patch.dict(sys.modules, {"serial": SimpleNamespace(Serial=FakeSerial)}):
            args = SimpleNamespace(command="capture", already_ready=False, run_id=7,
                                   period_ms=10, count=2048, at_rest=True, baud=115200,
                                   timeout=600, port="COM3", output=Path(directory))
            with self.assertRaisesRegex(cal.ProtocolError, "schema capacity"):
                cal.capture(args)
            self.assertEqual(FakeSerial.instances[-1].writes, [])


if __name__ == "__main__":
    unittest.main()
