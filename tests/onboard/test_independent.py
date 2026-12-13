"""G6 requirement-driven checks of the actual portable onboard integration."""

import copy
import ctypes as c
import importlib.util
import threading
import unittest

from native import Counts, Input, Metrics, Native, ROOT, Service, Store, Value, Writer
from inspect_capture import parse_body

SPEC = importlib.util.spec_from_file_location("onboard_decoder", ROOT / "tools/build/sensor-serial.py")
decoder = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(decoder)


def transaction(index, duration=700, **changes):
    scheduled = 1000000 + index * 10000
    fields = dict(scheduled_us=scheduled, start_us=scheduled + 3, end_us=scheduled + 3 + duration,
                  raw=100 + index * 2, status=0x20, native_error=0, skipped=0)
    fields.update(changes)
    return Input(**fields)


class OnboardIndependent(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.native = Native()
        cls.lib = cls.native.lib

    @classmethod
    def tearDownClass(cls):
        cls.native.close()

    def owner(self):
        owner = self.native.Owner()
        self.assertEqual(self.lib.onboard_init(owner), 0)
        return owner

    def step(self, owner, source):
        value = Value()
        self.assertEqual(self.lib.onboard_step(owner, c.byref(source), c.byref(value)), 0)
        return value

    def seeded(self):
        owner = self.owner()
        for index in range(30):
            value = self.step(owner, transaction(index))
        self.assertTrue(value.rotation.speed_valid)
        self.assertTrue(value.rotation.acceleration_valid)
        return owner, value

    def test_native_error_and_inclusive_duration_admission(self):
        for duration, admission in ((1999, 0), (2000, 0), (2001, -4)):
            value = self.step(self.owner(), transaction(0, duration))
            self.assertEqual(value.admission_error, admission)
            self.assertEqual(value.native_error, 0)
            self.assertEqual(value.sample.bus_duration_us, duration)
            self.assertEqual(value.counts.slow_reads, int(duration > 2000))
            self.assertEqual(value.rotation.angle_valid, duration <= 2000)
        for duration in (700, 2001):
            value = self.step(self.owner(), transaction(0, duration, native_error=263))
            self.assertEqual((value.admission_error, value.native_error), (-3, 263))
            self.assertEqual(value.counts.native_errors, 1)
            self.assertEqual(value.counts.slow_reads, int(duration > 2000))
            self.assertFalse(value.rotation.speed_valid)

    def test_faults_cut_history_and_next_healthy_reference_requalifies(self):
        faults = [dict(duration=2001), dict(native_error=-1)]
        faults += [dict(status=status) for status in (0, 8, 16, 24, 40, 48, 56)]
        for fault in faults:
            with self.subTest(fault=fault):
                owner, _ = self.seeded()
                failed = self.step(owner, transaction(30, **fault))
                self.assertNotEqual(failed.admission_error, 0)
                self.assertFalse(failed.rotation.speed_valid)
                self.assertFalse(failed.rotation.acceleration_valid)
                self.assertEqual(failed.rotation.phase, 6)
                for index in range(31, 39):
                    rebased = self.step(owner, transaction(index))
                    self.assertEqual(rebased.admission_error, 0)
                    self.assertFalse(rebased.rotation.speed_valid)
                    self.assertFalse(rebased.rotation.acceleration_valid)
                self.assertTrue(self.step(owner, transaction(39)).rotation.speed_valid)

    def test_skipped_grid_long_gap_and_backwards_clock_rebase(self):
        for scheduled, skipped in ((1300000, 1), (1320000, 2), (1280000, 0)):
            owner, _ = self.seeded()
            failed = self.step(owner, transaction(30, scheduled_us=scheduled, start_us=scheduled + 3,
                                                   end_us=scheduled + 703, skipped=skipped))
            self.assertEqual(failed.admission_error, -7)
            self.assertEqual(failed.counts.timing_errors, 1)
            next_input = transaction(31, scheduled_us=scheduled + 10000, start_us=scheduled + 10003,
                                    end_us=scheduled + 10703)
            first = self.step(owner, next_input)
            self.assertEqual(first.admission_error, 0)
            self.assertTrue(first.rotation.angle_valid)
            self.assertFalse(first.rotation.speed_valid)
            self.assertFalse(first.rotation.acceleration_valid)

    def test_autonomous_reader_freshness_and_busy_fallback(self):
        _, original = self.seeded()
        end = original.sample.sample_us
        for age in (19999, 20000, 20001):
            value = Value.from_buffer_copy(bytes(original))
            self.lib.onboard_project(c.byref(value), end + age)
            self.assertEqual(value.age_us, age)
            self.assertEqual(value.copy_us, end + age)
            self.assertEqual(self.lib.onboard_flags(c.byref(value)), 15 if age <= 20000 else 0)
            if age > 20000:
                self.assertEqual(value.rotation.phase, 6)
        store = Store(word=1)
        value = Value.from_buffer_copy(bytes(original))
        before = bytes(value)
        self.assertEqual(self.lib.onboard_copy(c.byref(store), c.byref(value)), -12)
        self.assertEqual(bytes(value), before)
        # No acquisition call occurs while the independent reader clock advances.
        self.lib.onboard_project(c.byref(value), end + 100000)
        self.assertEqual(self.lib.onboard_flags(c.byref(value)), 0)
        self.assertEqual(value.age_us, 100000)
        self.lib.onboard_project(c.byref(value), end - 1)
        self.assertEqual(self.lib.onboard_flags(c.byref(value)), 0)

    def test_busy_publication_preserves_store_and_null_arguments(self):
        store = Store(word=1)
        store.value.counts.cycles = 99
        value = Value()
        before = bytes(store)
        self.assertEqual(self.lib.onboard_publish(c.byref(store), c.byref(value)), -12)
        self.assertEqual(bytes(store), before)
        self.assertEqual(self.lib.onboard_copy(None, c.byref(value)), -1)
        self.assertEqual(self.lib.onboard_publish(c.byref(store), None), -1)

    def test_concurrent_linked_motifs_are_never_torn(self):
        store = Store()
        barrier = threading.Barrier(3)
        failures = []
        copied = [[], []]

        def writer():
            barrier.wait()
            for number in range(1, 15001):
                value = Value()
                value.counts.cycles = number
                value.sample.sample_us = number * 100000
                value.scheduled_us = number * 100000 - 1
                value.rotation.speed_mdeg_per_second = -number
                value.rotation.acceleration_mdeg_per_second_squared = number * 2
                ret = self.lib.onboard_publish(c.byref(store), c.byref(value))
                if ret not in (0, -12):
                    failures.append(("publish", ret))

        def reader(identity):
            barrier.wait()
            value = Value()
            for _ in range(15000):
                before = bytes(value)
                ret = self.lib.onboard_copy(c.byref(store), c.byref(value))
                if ret == -12:
                    if bytes(value) != before:
                        failures.append("BUSY modified destination")
                elif ret == 0:
                    number = value.counts.cycles
                    if number:
                        if (value.sample.sample_us, value.scheduled_us, value.rotation.speed_mdeg_per_second,
                            value.rotation.acceleration_mdeg_per_second_squared) != (number * 100000, number * 100000 - 1, -number, number * 2):
                            failures.append(("torn", number))
                        copied[identity].append(number)
                else:
                    failures.append(("copy", ret))

        # Two independent readers model serial and HTTP sharing only the value store.
        threads = [threading.Thread(target=writer), threading.Thread(target=reader, args=(0,)),
                   threading.Thread(target=reader, args=(1,))]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join(10)
            self.assertFalse(thread.is_alive(), "single-attempt API failed to finish")
        self.assertTrue(all(copied), "one reader observed no successful concurrent copy")
        self.assertEqual(failures, [])

    def test_no_catchup_and_saturating_observations(self):
        for now, expected, skipped in ((9999, 10000, 0), (19999, 10000, 0), (20000, 20000, 1),
                                       (105001, 100000, 9), (2**64 - 1, 18446744073709550000, 2**32 - 1)):
            count = c.c_uint32()
            self.assertEqual(self.lib.onboard_due(10000, now, c.byref(count)), expected)
            self.assertEqual(count.value, skipped)
        for count, increment, expected in ((0, 0, 0), (2**32 - 2, 1, 2**32 - 1),
                                            (2**32 - 2, 2, 2**32 - 1), (2**32 - 1, 2**32 - 1, 2**32 - 1)):
            self.assertEqual(self.lib.onboard_count_add(count, increment), expected)

    def test_brief_phase_entries_survive_busy_publication_and_reader_expiry(self):
        owner = self.owner()
        store = Store(word=1)
        for index in range(30):
            value = self.step(owner, transaction(index, raw=100))
        self.assertEqual(value.rotation.phase, 1)
        self.assertEqual(list(value.counts.phase_entries), [1, 1, 0, 0, 0, 0, 0])
        fault = self.step(owner, transaction(30, native_error=263))
        self.assertEqual(fault.rotation.phase, 6)
        self.assertEqual(self.lib.onboard_publish(c.byref(store), c.byref(fault)), -12)
        next_value = self.step(owner, transaction(31, raw=100))
        self.assertEqual(list(next_value.counts.phase_entries), [2, 1, 0, 0, 0, 0, 1])
        store.word = 0
        self.assertEqual(self.lib.onboard_publish(c.byref(store), c.byref(next_value)), 0)
        observed = Value()
        self.assertEqual(self.lib.onboard_copy(c.byref(store), c.byref(observed)), 0)
        counts = bytes(observed.counts)
        self.lib.onboard_project(c.byref(observed), observed.sample.sample_us + 20001)
        self.assertEqual(observed.rotation.phase, 6)
        self.assertEqual(bytes(observed.counts), counts)
        # A phase too brief for the 1Hz report remains in the next coherent copy.
        self.assertEqual(list(observed.counts.phase_entries), [2, 1, 0, 0, 0, 0, 1])

    def test_phase_entry_counter_saturates_without_wrap(self):
        owner = self.owner()
        counts = Counts.from_address(c.addressof(owner) + self.native.owner_counts_offset)
        counts.phase_entries[0] = 2**32 - 2
        first = self.step(owner, transaction(0))
        self.assertEqual(first.counts.phase_entries[0], 2**32 - 1)
        self.step(owner, transaction(1, native_error=-1))
        next_value = self.step(owner, transaction(2))
        self.assertEqual(next_value.counts.phase_entries[0], 2**32 - 1)
        self.assertEqual(next_value.counts.phase_entries[6], 1)

    def test_service_one_frame_immutable_body_and_legacy_decoder(self):
        _, value = self.seeded()
        service, metrics = Service(), Metrics()
        lines = []

        @Writer
        def write(pointer, length):
            lines.append(c.string_at(pointer, length))
            return length

        now = value.sample.sample_us
        self.assertEqual(self.lib.onboard_service_tick(c.byref(service), now, c.byref(value), c.byref(metrics), write), 0)
        frozen = bytes(service.record)
        frozen_length = service.frame.length
        self.assertLessEqual(frozen_length, 767)
        value.sample.raw_angle = 4000
        while service.frame.length:
            before = len(lines)
            now += 1000
            self.assertEqual(self.lib.onboard_service_tick(c.byref(service), now, c.byref(value), c.byref(metrics), write), 0)
            self.assertEqual(len(lines) - before, 1)
            self.assertEqual(bytes(service.record), frozen)
        self.assertTrue(all(len(line) <= 64 for line in lines))
        receiver = decoder.Reassembler()
        completed = []
        for line in lines:
            result = receiver.feed(line)
            receiver.feed(b"W (1) i2c.master: SDK log\n")
            if result is not None:
                completed.append(result)
        self.assertEqual(completed, [frozen[:frozen_length]])
        self.assertTrue(completed[0].startswith(b"SENSOR bus=100000 profile=ONB1 source=REAL "))
        self.assertIn(b" raw=158 ", completed[0])
        parsed = parse_body(completed[0])
        self.assertEqual((parsed["raw"], parsed["age"], parsed["flags"]), (158, 0, 15))
        before = len(lines)
        self.assertEqual(self.lib.onboard_service_tick(c.byref(service), service.next_report_us - 1,
                                                     c.byref(value), c.byref(metrics), write), 0)
        self.assertEqual(len(lines), before)

    def test_partial_error_and_overdue_reports_abandon_once(self):
        _, value = self.seeded()
        metrics = Metrics()
        for result in (-1, 0, 12):
            service = Service()
            calls = []

            @Writer
            def partial(pointer, length):
                calls.append(length)
                return result

            now = value.sample.sample_us
            self.assertEqual(self.lib.onboard_service_tick(c.byref(service), now, c.byref(value), c.byref(metrics), partial), -3)
            self.assertEqual((service.frame.length, service.frame.dropped, len(calls)), (0, 1, 1))
            self.assertEqual(self.lib.onboard_service_tick(c.byref(service), now + 10000, c.byref(value), c.byref(metrics), partial), 0)
            self.assertEqual(len(calls), 1)
        service = Service()
        calls = []

        @Writer
        def full(pointer, length):
            calls.append(c.string_at(pointer, length))
            return length

        now = value.sample.sample_us
        self.lib.onboard_service_tick(c.byref(service), now, c.byref(value), c.byref(metrics), full)
        first_sequence = service.frame.sequence
        self.lib.onboard_service_tick(c.byref(service), now + 1000000, c.byref(value), c.byref(metrics), full)
        self.assertEqual(len(calls), 2)
        self.assertEqual(service.frame.dropped, 1)
        self.assertEqual(service.frame.sequence, first_sequence + 1)
        service.frame.dropped = 2**32 - 1
        self.lib.onboard_service_tick(c.byref(service), now + 2000000, c.byref(value), c.byref(metrics), full)
        self.assertEqual(service.frame.dropped, 2**32 - 1)

    def test_onboard_body_fits_with_all_counters_at_maximum(self):
        value = Value()
        value.sample.sample_us = 2**63 - 1001
        value.scheduled_us = value.sample.sample_us - 703
        value.start_us = value.sample.sample_us - 700
        value.sample.raw_angle = 4095
        value.sample.bus_duration_us = 2**32 - 1
        value.diagnostic.status = 255
        value.rotation.angle_mdeg = 359912
        value.rotation.speed_mdeg_per_second = -(2**31)
        value.rotation.acceleration_mdeg_per_second_squared = -(2**31)
        value.rotation.phase = 6
        value.native_error = value.admission_error = -(2**31)
        value.core_us = value.cycle_us = 2**32 - 1
        for field, _ in Counts._fields_:
            if field == "phase_entries":
                for index in range(7):
                    value.counts.phase_entries[index] = 2**32 - 1
            else:
                setattr(value.counts, field, 2**32 - 1)
        metrics = Metrics(**{name: 2**32 - 1 for name, _ in Metrics._fields_})
        service = Service()
        calls = []

        @Writer
        def write(pointer, length):
            calls.append(c.string_at(pointer, length))
            return length

        self.assertEqual(self.lib.onboard_service_tick(c.byref(service), value.sample.sample_us,
                                                     c.byref(value), c.byref(metrics), write), 0)
        self.assertLessEqual(service.frame.length, 767)
        self.assertIn(b" entries=" + b",".join([b"4294967295"] * 7), bytes(service.record))
        self.assertEqual(len(calls), 1)

    def test_encoder_maximum_and_partial_log_damage_rejected(self):
        record = b"SENSOR bus=100000 " + b"A" * (767 - 18)
        self.assertEqual(len(record), 767)
        lines = []
        for index in range(20):
            output = c.create_string_buffer(64)
            length = c.c_uint32()
            self.assertEqual(self.lib.bench_sensor_frame_encode(record, len(record), 10, index,
                                                               output, 64, c.byref(length)), 0)
            lines.append(output.raw[:length.value])
        for damaged in ([lines[0][:30] + b"E (1) I2C error\n", *lines[1:]],
                        [lines[0], *lines[2:]], [lines[1], lines[0], *lines[2:]]):
            receiver = decoder.Reassembler()
            self.assertEqual([result for line in damaged if (result := receiver.feed(line)) is not None], [])
        output = c.create_string_buffer(b"Q" * 64, 64)
        length = c.c_uint32(55)
        before = output.raw
        self.assertNotEqual(self.lib.bench_sensor_frame_encode(record + b"B", 768, 10, 0,
                                                              output, 64, c.byref(length)), 0)
        self.assertEqual((output.raw, length.value), (before, 55))


if __name__ == "__main__":
    unittest.main()
