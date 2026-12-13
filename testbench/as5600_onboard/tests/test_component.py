"""Owner component checks; all injected sensor inputs are SIMULATED host fixtures."""
import _ctypes
import ctypes as c
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
REPO = ROOT.parents[1]
CLANG = sys.argv.pop(1)
TEMP = tempfile.TemporaryDirectory(prefix="onboard-component-")
DLL = Path(TEMP.name) / "onboard.dll"
subprocess.run([CLANG, "-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic", "-shared",
    "-I", str(ROOT / "main"), "-I", str(REPO / "firmware/components/bench_types/include"),
    "-I", str(REPO / "firmware/components/rotation_core/include"), "-I", str(REPO / "firmware/main/include"),
    str(ROOT / "main/onboard.c"), str(REPO / "firmware/components/rotation_core/rotation_core.c"),
    str(REPO / "firmware/main/bench_sensor_diag_frame.c"), "-o", str(DLL)], check=True)
LIB = c.CDLL(str(DLL))


class Sample(c.Structure):
    _fields_ = [("time", c.c_uint64), ("duration", c.c_uint32), ("raw", c.c_uint16), ("valid", c.c_bool)]


class Diagnostic(c.Structure):
    _fields_ = [("status_time", c.c_uint64), ("quality_time", c.c_uint64), ("magnitude", c.c_uint16),
        ("status", c.c_uint8), ("gain", c.c_uint8), ("present", c.c_bool), ("quality", c.c_bool), ("ok", c.c_bool)]


class Rotation(c.Structure):
    _fields_ = [("speed_time", c.c_uint64), ("accel_time", c.c_uint64), ("angle", c.c_uint32),
        ("phase", c.c_uint32), ("speed", c.c_int32), ("accel", c.c_int32), ("angle_valid", c.c_bool),
        ("speed_valid", c.c_bool), ("accel_valid", c.c_bool), ("updated", c.c_bool)]


class Counts(c.Structure):
    _fields_ = [(name, c.c_uint32) for name in ("cycles", "native", "slow", "magnet", "timing", "core", "drops", "skipped")]
    _fields_ += [("entries", c.c_uint32 * 7)]


class Value(c.Structure):
    _fields_ = [("sample", Sample), ("diagnostic", Diagnostic), ("rotation", Rotation), ("counts", Counts),
        ("scheduled", c.c_uint64), ("start", c.c_uint64), ("copy", c.c_uint64),
        ("age", c.c_uint32), ("core_us", c.c_uint32), ("cycle_us", c.c_uint32),
        ("native", c.c_int32), ("admission", c.c_int32)]


class Input(c.Structure):
    _fields_ = [("scheduled", c.c_uint64), ("start", c.c_uint64), ("end", c.c_uint64),
        ("native", c.c_int32), ("skipped", c.c_uint32), ("raw", c.c_uint16), ("status", c.c_uint8)]


class Frame(c.Structure):
    _fields_ = [(name, c.c_uint32) for name in ("sequence", "length", "index", "dropped")]


class Service(c.Structure):
    _fields_ = [("frame", Frame), ("next", c.c_uint64), ("last", c.c_uint64),
        ("record", c.c_uint8 * 768), ("scratch", c.c_uint8 * 64)]


class Metrics(c.Structure):
    _fields_ = [(name, c.c_uint32) for name in ("free", "minimum", "largest", "main_stack", "service_stack", "copy_cost", "encode", "tx", "busy", "close_last", "close_maximum", "close_errors")]


WRITE = c.CFUNCTYPE(c.c_int32, c.c_void_p, c.c_uint32)
LIB.onboard_init.argtypes = [c.c_void_p]
LIB.onboard_step.argtypes = [c.c_void_p, c.POINTER(Input), c.POINTER(Value)]
LIB.onboard_project.argtypes = [c.POINTER(Value), c.c_uint64]
LIB.onboard_service_tick.argtypes = [c.POINTER(Service), c.c_uint64, c.POINTER(Value), c.POINTER(Metrics), WRITE]
LIB.onboard_count_add.argtypes = [c.c_uint32, c.c_uint32]
LIB.onboard_count_add.restype = c.c_uint32


class ComponentTests(unittest.TestCase):
    def test_existing_core_trace_and_fault_rebase(self):
        owner = c.create_string_buffer(2048)
        value = Value()
        self.assertEqual(LIB.onboard_init(owner), 0)
        for index in range(100):
            at = 10000 * (index + 1)
            observation = Input(at, at, at + 500, 0, 0, index, 0x20)
            self.assertEqual(LIB.onboard_step(owner, c.byref(observation), c.byref(value)), 0)
            self.assertEqual(value.admission, 0)
        self.assertTrue(value.rotation.speed_valid)
        self.assertGreater(value.rotation.speed, 8000)
        self.assertLess(value.rotation.speed, 9000)
        observation = Input(1010000, 1010000, 1012001, 0, 0, 100, 0x20)
        LIB.onboard_step(owner, c.byref(observation), c.byref(value))
        self.assertEqual(value.admission, -4)
        self.assertFalse(value.rotation.angle_valid)
        self.assertEqual(value.counts.entries[6], 1)
        observation = Input(1020000, 1020000, 1020500, 0, 0, 101, 0x20)
        LIB.onboard_step(owner, c.byref(observation), c.byref(value))
        self.assertEqual(value.admission, 0)
        self.assertFalse(value.rotation.speed_valid)
        self.assertEqual(value.counts.entries[0], 2)

    def test_reader_age_and_saturation(self):
        for age, expected in ((19999, True), (20000, True), (20001, False)):
            value = Value()
            value.sample.time = 100000
            value.sample.valid = True
            value.rotation.angle_valid = True
            LIB.onboard_project(c.byref(value), 100000 + age)
            self.assertEqual(value.rotation.angle_valid, expected)
        self.assertEqual(LIB.onboard_count_add(0xFFFFFFFE, 2), 0xFFFFFFFF)

    def test_activation_tracking_survives_argument_and_clock_failures(self):
        value = Value()
        metrics = Metrics()
        service = Service()
        calls = []
        @WRITE
        def write(pointer, length):
            calls.append(length)
            return length
        self.assertNotEqual(LIB.onboard_service_tick(c.byref(service), 100, None, c.byref(metrics), write), 0)
        self.assertEqual(service.last, 100)
        self.assertNotEqual(LIB.onboard_service_tick(c.byref(service), 101, c.byref(value), None, write), 0)
        self.assertEqual(service.last, 101)
        self.assertNotEqual(LIB.onboard_service_tick(c.byref(service), 99, c.byref(value), c.byref(metrics), write), 0)
        self.assertEqual(service.last, 99)
        self.assertEqual(calls, [])

    def test_maximum_numeric_body_and_partial_abandon(self):
        value = Value()
        value.sample = Sample(2**64 - 1, 2**32 - 1, 65535, True)
        value.diagnostic.status = 255
        value.diagnostic.present = True
        value.rotation = Rotation(0, 0, 2**32 - 1, 6, -(2**31), -(2**31), True, True, True, True)
        value.scheduled = value.start = 2**64 - 1
        value.age = value.core_us = value.cycle_us = 2**32 - 1
        value.native = value.admission = -(2**31)
        for name, _ in Counts._fields_[:-1]:
            setattr(value.counts, name, 2**32 - 1)
        value.counts.entries[:] = [2**32 - 1] * 7
        metrics = Metrics(*([2**32 - 1] * 12))
        service = Service()
        service.frame.dropped = 2**32 - 1
        calls = []
        @WRITE
        def partial(pointer, length):
            calls.append(c.string_at(pointer, length))
            return length - 1
        result = LIB.onboard_service_tick(c.byref(service), 2**64 - 1, c.byref(value), c.byref(metrics), partial)
        self.assertEqual(result, -3)
        self.assertEqual(len(calls), 1)
        body = bytes(service.record).split(b"\0", 1)[0]
        self.assertLessEqual(len(body), 767)
        self.assertIn(b"profile=ONB1 source=REAL", body)
        self.assertIn(b"entries=4294967295,", body)
        self.assertIn(b" close=4294967295,4294967295,4294967295", body)
        self.assertEqual(service.frame.length, 0)
        self.assertEqual(service.last, 2**64 - 1)


if __name__ == "__main__":
    result = unittest.main(exit=False).result
    _ctypes.FreeLibrary(LIB._handle)
    TEMP.cleanup()
    sys.exit(0 if result.wasSuccessful() else 1)
