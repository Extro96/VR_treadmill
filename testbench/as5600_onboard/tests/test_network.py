"""Owner component checks for bounded JSON1 and fixed deadline arithmetic.

All snapshots are synthetic host fixtures, never hardware evidence.
"""
import _ctypes
import ctypes as c
import json
from pathlib import Path
import subprocess
import sys
import threading
import unittest

CLANG = sys.argv[1]
import test_component as fixture

ROOT = Path(__file__).resolve().parents[1]
REPO = ROOT.parents[1]
DLL = Path(fixture.TEMP.name) / "network.dll"
subprocess.run([CLANG, "-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic", "-shared",
    "-I", str(ROOT / "main"), "-I", str(REPO / "firmware/components/bench_types/include"),
    "-I", str(REPO / "firmware/components/rotation_core/include"), "-I", str(REPO / "firmware/main/include"),
    str(ROOT / "main/onboard_json.c"), str(REPO / "firmware/main/bench_network_deadline.c"),
    "-o", str(DLL)], check=True)
LIB = c.CDLL(str(DLL))
LIB.onboard_json_encode.argtypes = [c.POINTER(fixture.Value), c.c_void_p, c.c_void_p,
    c.c_uint32, c.POINTER(c.c_uint32)]
LIB.bench_network_deadline_start.argtypes = [c.c_int64, c.POINTER(c.c_int64)]
LIB.bench_network_deadline_remaining.argtypes = [c.c_int64, c.c_int64, c.POINTER(c.c_uint32)]


class CloseMetrics(c.Structure):
    _fields_ = [(name, c.c_uint32) for name in ("last", "maximum", "errors")]


LIB.onboard_socket_budget.argtypes = [c.c_uint32, c.POINTER(c.c_uint32)]
SESSIONS = 3


class Session(c.Structure):
    _fields_ = [("deadline", c.c_int64), ("fd", c.c_int32), ("active", c.c_bool)]


class Sessions(c.Structure):
    _fields_ = [("slots", Session * SESSIONS)]


LIB.onboard_session_admit.argtypes = [c.POINTER(Sessions), c.c_int32, c.c_int64]
LIB.onboard_session_admit.restype = c.c_int32
LIB.onboard_session_deadline.argtypes = [c.POINTER(Sessions), c.c_int32, c.POINTER(c.c_int64)]
LIB.onboard_session_deadline.restype = c.c_int32
LIB.onboard_session_release.argtypes = [c.POINTER(Sessions), c.c_int32, c.POINTER(c.c_int64)]
LIB.onboard_session_release.restype = c.c_bool
LIB.onboard_session_expiring.argtypes = [c.POINTER(Sessions), c.c_uint32, c.c_int64, c.POINTER(c.c_int32)]
LIB.onboard_session_expiring.restype = c.c_bool
LIB.onboard_close_record.argtypes = [c.POINTER(CloseMetrics), c.c_int64, c.c_int64, c.c_int32]
LIB.onboard_close_read.argtypes = [c.POINTER(CloseMetrics), c.POINTER(fixture.Metrics)]


class NetworkTests(unittest.TestCase):
    def test_socket_quantization_never_selects_zero_timeout(self):
        timeout_ms = c.c_uint32(999)
        for remaining in (0, 1, 999, 1000, 1001, 30000, 30001, 30999):
            self.assertNotEqual(LIB.onboard_socket_budget(remaining, c.byref(timeout_ms)), 0)
            self.assertEqual(timeout_ms.value, 0)
        for remaining, expected in ((31000, 1), (31001, 1), (249999, 219), (250000, 220)):
            self.assertEqual(LIB.onboard_socket_budget(remaining, c.byref(timeout_ms)), 0)
            self.assertEqual(timeout_ms.value, expected)
            self.assertLessEqual(timeout_ms.value * 1000, remaining - 30000)
        self.assertNotEqual(LIB.onboard_socket_budget(1000, None), 0)

    def test_reserve_does_not_refresh_deadline_or_change_close_origin(self):
        deadline = c.c_int64()
        remaining = c.c_uint32()
        timeout_ms = c.c_uint32()
        metrics = CloseMetrics()
        self.assertEqual(LIB.bench_network_deadline_start(100, c.byref(deadline)), 0)
        for now, expected in ((100, 220), (100100, 120), (219100, 1)):
            self.assertEqual(LIB.bench_network_deadline_remaining(deadline, now, c.byref(remaining)), 0)
            self.assertEqual(LIB.onboard_socket_budget(remaining, c.byref(timeout_ms)), 0)
            self.assertEqual(timeout_ms.value, expected)
            self.assertEqual(deadline.value, 250100)
        self.assertEqual(LIB.bench_network_deadline_remaining(deadline, 220100, c.byref(remaining)), 0)
        self.assertEqual(remaining.value, 30000)
        self.assertNotEqual(LIB.onboard_socket_budget(remaining, c.byref(timeout_ms)), 0)
        LIB.onboard_close_record(c.byref(metrics), deadline, 230100, 0)
        self.assertEqual((metrics.last, metrics.maximum), (230000, 230000))
        self.assertEqual(deadline.value, 250100)

    def test_close_only_success_updates_ages_and_failures_saturate(self):
        metrics = CloseMetrics()
        copied = fixture.Metrics()
        LIB.onboard_close_record(c.byref(metrics), 250100, 200100, 0)
        self.assertEqual((metrics.last, metrics.maximum, metrics.errors), (200000, 200000, 0))
        LIB.onboard_close_record(c.byref(metrics), 250100, 100100, 0)
        self.assertEqual((metrics.last, metrics.maximum), (100000, 200000))
        LIB.onboard_close_record(c.byref(metrics), 250100, 300100, -1)
        self.assertEqual((metrics.last, metrics.maximum, metrics.errors), (100000, 200000, 1))
        metrics.errors = 2**32 - 1
        LIB.onboard_close_record(c.byref(metrics), 250100, 300100, -1)
        self.assertEqual(metrics.errors, 2**32 - 1)
        LIB.onboard_close_record(c.byref(metrics), 250100, 2**63 - 1, 0)
        LIB.onboard_close_read(c.byref(metrics), c.byref(copied))
        self.assertEqual((copied.close_last, copied.close_maximum, copied.close_errors), (2**32 - 1,) * 3)

    def test_invalid_close_clock_saturates_age_without_signed_overflow(self):
        metrics = CloseMetrics()
        for deadline, after in ((-2**63, 0), (250000, -1), (250100, 99)):
            LIB.onboard_close_record(c.byref(metrics), deadline, after, 0)
            self.assertEqual((metrics.last, metrics.maximum), (2**32 - 1,) * 2)
        LIB.onboard_close_record(None, 250000, 1, 0)
        LIB.onboard_close_read(None, None)

    def test_close_reader_can_run_concurrently_with_the_single_writer(self):
        metrics = CloseMetrics()
        copied = fixture.Metrics()
        def writer():
            for index in range(1, 20001):
                LIB.onboard_close_record(c.byref(metrics), 250000, index, 0)
        worker = threading.Thread(target=writer)
        worker.start()
        previous_maximum = 0
        for _ in range(20000):
            LIB.onboard_close_read(c.byref(metrics), c.byref(copied))
            self.assertGreaterEqual(copied.close_maximum, copied.close_last)
            self.assertGreaterEqual(copied.close_maximum, previous_maximum)
            previous_maximum = copied.close_maximum
        worker.join(timeout=10)
        self.assertFalse(worker.is_alive())
        LIB.onboard_close_read(c.byref(metrics), c.byref(copied))
        self.assertEqual((copied.close_last, copied.close_maximum, copied.close_errors), (20000, 20000, 0))

    def encode(self, value, capacity=2048):
        metrics = (c.c_uint32 * 4)(0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff)
        output = c.create_string_buffer(2048)
        length = c.c_uint32(999)
        result = LIB.onboard_json_encode(c.byref(value), metrics, output, capacity, c.byref(length))
        return result, length.value, output.raw[:length.value]

    def test_absent_fields_are_null_and_booleans_are_words(self):
        value = fixture.Value()
        value.rotation.phase = 6
        result, length, body = self.encode(value)
        self.assertEqual(result, 0)
        self.assertLessEqual(length, 2048)
        decoded = json.loads(body)
        self.assertEqual(decoded["source"], "REAL")
        self.assertEqual(decoded["schema"], 1)
        self.assertEqual(decoded["now_us"], "0")
        for key in ("sample_us", "age_us", "raw", "status", "angle_mdeg", "speed_mdeg_s",
                    "acceleration_mdeg_s2", "speed_center_us", "acceleration_center_us"):
            self.assertIsNone(decoded[key])
        self.assertTrue(all(value is False for value in decoded["valid"].values()))
        self.assertTrue(all(value is None for value in decoded["timing"].values()))

    def test_maximum_decimal_width_and_signed_minimum_fit(self):
        value = fixture.Value()
        value.copy = value.sample.time = value.rotation.speed_time = value.rotation.accel_time = 2**64 - 1
        value.counts.cycles = 0xffffffff
        for name, _ in fixture.Counts._fields_[:-1]:
            setattr(value.counts, name, 0xffffffff)
        value.counts.entries[:] = [0xffffffff] * 7
        value.sample.valid = value.diagnostic.present = True
        value.rotation.angle_valid = value.rotation.speed_valid = value.rotation.accel_valid = True
        value.rotation.speed = value.rotation.accel = value.native = value.admission = -2**31
        value.age = value.core_us = value.cycle_us = value.sample.duration = 0xffffffff
        value.rotation.angle = value.rotation.phase = 0xffffffff
        value.sample.raw = 0xffff
        value.diagnostic.status = 0xff
        result, length, body = self.encode(value)
        self.assertEqual(result, 0)
        self.assertLessEqual(length, 2048)
        decoded = json.loads(body)
        self.assertEqual(decoded["sample_us"], str(2**64 - 1))
        self.assertEqual(decoded["speed_mdeg_s"], -2**31)
        self.assertEqual(decoded["counts"]["phase_entries"], [0xffffffff] * 7)
        self.assertTrue(all(item is True for item in decoded["valid"].values()))

    def test_each_field_uses_its_own_validity(self):
        value = fixture.Value()
        value.counts.cycles = 1
        value.sample.valid = True
        value.rotation.angle_valid = False
        value.rotation.speed_valid = True
        value.rotation.speed = -42
        value.rotation.speed_time = 123
        value.diagnostic.present = True
        value.diagnostic.status = 103
        decoded = json.loads(self.encode(value)[2])
        self.assertEqual(decoded["raw"], 0)
        self.assertEqual(decoded["status"], 103)
        self.assertIsNone(decoded["angle_mdeg"])
        self.assertEqual(decoded["speed_mdeg_s"], -42)
        self.assertEqual(decoded["speed_center_us"], "123")
        self.assertIsNone(decoded["acceleration_center_us"])

    def test_small_output_fails_without_publishing_a_partial_body(self):
        value = fixture.Value()
        for capacity in (0, 1, 200, 2049):
            result, length, _ = self.encode(value, capacity)
            self.assertNotEqual(result, 0)
            self.assertEqual(length, 0)

    def test_null_arguments_fail_closed(self):
        value = fixture.Value()
        metrics = (c.c_uint32 * 4)()
        output = c.create_string_buffer(2048)
        for args in ((None, metrics, output), (c.byref(value), None, output),
                     (c.byref(value), metrics, None)):
            length = c.c_uint32(999)
            self.assertNotEqual(LIB.onboard_json_encode(*args, 2048, c.byref(length)), 0)
            self.assertEqual(length.value, 0)
        self.assertNotEqual(LIB.onboard_json_encode(c.byref(value), metrics, output, 2048, None), 0)

    def test_deadline_is_absolute_across_partial_operations(self):
        deadline = c.c_int64()
        remaining = c.c_uint32()
        self.assertEqual(LIB.bench_network_deadline_start(100, c.byref(deadline)), 0)
        self.assertEqual(deadline.value, 250100)
        for now, expected in ((100, 250000), (1000, 249100), (250099, 1)):
            self.assertEqual(LIB.bench_network_deadline_remaining(deadline, now, c.byref(remaining)), 0)
            self.assertEqual(remaining.value, expected)
        for now in (250100, 250101, 99):
            self.assertNotEqual(LIB.bench_network_deadline_remaining(deadline, now, c.byref(remaining)), 0)
            self.assertEqual(remaining.value, 0)

    def deadline_of(self, sessions, fd):
        deadline = c.c_int64(-1)
        result = LIB.onboard_session_deadline(c.byref(sessions), fd, c.byref(deadline))
        return result, deadline.value

    def test_session_table_admits_up_to_its_capacity_and_refuses_the_next(self):
        sessions = Sessions()
        for index, fd in enumerate((54, 55, 56)):
            self.assertEqual(LIB.onboard_session_admit(c.byref(sessions), fd, 1000 * index), 0)
            self.assertEqual(self.deadline_of(sessions, fd), (0, 1000 * index + 250000))
        before = bytes(sessions)
        self.assertEqual(LIB.onboard_session_admit(c.byref(sessions), 57, 5000), -12)
        self.assertEqual(LIB.onboard_session_admit(c.byref(sessions), 55, 5000), -2)
        self.assertEqual(bytes(sessions), before)
        self.assertEqual(self.deadline_of(sessions, 57), (-2, 0))

    def test_release_frees_only_the_closed_slot_and_keeps_original_deadlines(self):
        sessions = Sessions()
        for fd, now in ((54, 100), (55, 200), (56, 300)):
            self.assertEqual(LIB.onboard_session_admit(c.byref(sessions), fd, now), 0)
        original = c.c_int64(-1)
        self.assertTrue(LIB.onboard_session_release(c.byref(sessions), 55, c.byref(original)))
        self.assertEqual(original.value, 250200)
        self.assertFalse(LIB.onboard_session_release(c.byref(sessions), 55, c.byref(original)))
        self.assertEqual(original.value, 0)
        self.assertEqual(self.deadline_of(sessions, 55), (-2, 0))
        self.assertEqual(LIB.onboard_session_admit(c.byref(sessions), 57, 9000), 0)
        self.assertEqual(self.deadline_of(sessions, 57), (0, 259000))
        self.assertEqual(self.deadline_of(sessions, 54), (0, 250100))
        self.assertEqual(self.deadline_of(sessions, 56), (0, 250300))
        self.assertFalse(LIB.onboard_session_release(c.byref(sessions), 99, None))
        self.assertFalse(LIB.onboard_session_release(None, 54, c.byref(original)))

    def test_each_slot_expires_at_its_own_termination_reserve(self):
        sessions = Sessions()
        for fd, now in ((54, 0), (55, 100000)):
            self.assertEqual(LIB.onboard_session_admit(c.byref(sessions), fd, now), 0)
        fd = c.c_int32(-1)
        expiring = lambda index, now: LIB.onboard_session_expiring(c.byref(sessions), index, now, c.byref(fd))
        self.assertFalse(expiring(0, 219999))
        self.assertTrue(expiring(0, 220000))
        self.assertEqual(fd.value, 54)
        fd.value = -1
        self.assertFalse(expiring(1, 220000))
        self.assertEqual(fd.value, -1)
        self.assertTrue(expiring(1, 320000))
        self.assertEqual(fd.value, 55)
        self.assertTrue(expiring(0, 999999))
        self.assertTrue(expiring(0, -1))
        self.assertFalse(expiring(2, 999999))
        self.assertFalse(expiring(3, 999999))
        self.assertFalse(LIB.onboard_session_expiring(c.byref(sessions), 0, 999999, None))
        self.assertTrue(LIB.onboard_session_release(c.byref(sessions), 54, None))
        self.assertFalse(expiring(0, 999999))

    def test_session_table_rejects_invalid_arguments(self):
        sessions = Sessions()
        deadline = c.c_int64()
        self.assertEqual(LIB.onboard_session_admit(None, 54, 0), -1)
        self.assertEqual(LIB.onboard_session_admit(c.byref(sessions), -1, 0), -1)
        self.assertNotEqual(LIB.onboard_session_admit(c.byref(sessions), 54, 2**63 - 1), 0)
        self.assertEqual(bytes(sessions), bytes(Sessions()))
        self.assertEqual(LIB.onboard_session_deadline(None, 54, c.byref(deadline)), -1)
        self.assertEqual(LIB.onboard_session_deadline(c.byref(sessions), 54, None), -1)

    def test_deadline_rejects_bad_clock_storage_and_overflow(self):
        deadline = c.c_int64()
        remaining = c.c_uint32()
        self.assertNotEqual(LIB.bench_network_deadline_start(-1, c.byref(deadline)), 0)
        self.assertNotEqual(LIB.bench_network_deadline_start(2**63 - 1, c.byref(deadline)), 0)
        self.assertNotEqual(LIB.bench_network_deadline_start(1, None), 0)
        self.assertNotEqual(LIB.bench_network_deadline_remaining(1, -1, c.byref(remaining)), 0)
        self.assertNotEqual(LIB.bench_network_deadline_remaining(-1, 0, c.byref(remaining)), 0)
        self.assertNotEqual(LIB.bench_network_deadline_remaining(250000, 0, None), 0)


if __name__ == "__main__":
    result = unittest.main(exit=False).result
    _ctypes.FreeLibrary(LIB._handle)
    _ctypes.FreeLibrary(fixture.LIB._handle)
    fixture.TEMP.cleanup()
    sys.exit(0 if result.wasSuccessful() else 1)
