"""Independent approved socket-quantization and close-observation checks."""

import ctypes as c
import threading
import unittest

from native import CloseMetrics, Metrics, Native


class SocketBudget(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.native = Native()
        cls.lib = cls.native.lib

    @classmethod
    def tearDownClass(cls):
        cls.native.close()

    def test_reserved_budget_floor_without_original_deadline_extension(self):
        admitted_io = []
        # Prospective G3: reserve30000us for close; never round the activity budget upward.
        for remaining, expected in ((0, None), (1, None), (999, None), (1000, None), (1001, None),
                                     (30000, None), (30001, None), (30999, None), (31000, 1),
                                     (31001, 1), (31999, 1), (40000, 10), (249999, 219), (250000, 220)):
            milliseconds = c.c_uint32(99)
            ret = self.lib.onboard_socket_budget(remaining, c.byref(milliseconds))
            if expected is None:
                self.assertEqual(ret, -7)
                self.assertEqual(milliseconds.value, 0)
            else:
                self.assertEqual(ret, 0)
                self.assertEqual(milliseconds.value, expected)
                self.assertLessEqual(milliseconds.value * 1000, remaining - 30000)
            if ret == 0:
                admitted_io.append(remaining)
        self.assertEqual(admitted_io, [31000, 31001, 31999, 40000, 249999, 250000])
        deadline = c.c_int64()
        self.assertEqual(self.lib.bench_network_deadline_start(100000, c.byref(deadline)), 0)
        for now, expected in ((319000, 1), (319001, None), (319999, None), (320000, None),
                              (349999, None), (350000, None)):
            remaining = c.c_uint32()
            ret = self.lib.bench_network_deadline_remaining(deadline.value, now, c.byref(remaining))
            milliseconds = c.c_uint32()
            if ret == 0:
                ret = self.lib.onboard_socket_budget(remaining.value, c.byref(milliseconds))
            self.assertEqual(ret == 0, expected is not None)
            self.assertEqual(deadline.value, 350000)
        self.assertEqual(self.lib.onboard_socket_budget(1000, None), -1)

    def test_successful_close_age_failure_separation_and_saturation(self):
        close = CloseMetrics()
        metrics = Metrics()
        self.lib.onboard_close_record(c.byref(close), 350000, 349999, 0)
        self.lib.onboard_close_read(c.byref(close), c.byref(metrics))
        self.assertEqual((metrics.close_last_us, metrics.close_maximum_us, metrics.close_errors), (249999, 249999, 0))
        self.lib.onboard_close_record(c.byref(close), 350000, 330000, 0)
        self.assertEqual(close.last_us, 230000, 'age must keep original admission, not the earlier activity cutoff')
        self.lib.onboard_close_record(c.byref(close), 350000, 350001, 0)
        self.assertEqual((close.last_us, close.maximum_us), (250001, 250001))
        self.lib.onboard_close_record(c.byref(close), 350000, 600000, -1)
        self.assertEqual((close.last_us, close.maximum_us, close.errors), (250001, 250001, 1))
        close.errors = 2**32 - 1
        self.lib.onboard_close_record(c.byref(close), 350000, 700000, -1)
        self.assertEqual(close.errors, 2**32 - 1)
        self.lib.onboard_close_record(c.byref(close), 250000, 2**63 - 1, 0)
        self.assertEqual((close.last_us, close.maximum_us), (2**32 - 1, 2**32 - 1))
        self.lib.onboard_close_record(c.byref(close), 350000, 90000, 0)
        self.assertEqual(close.last_us, 2**32 - 1, 'reversed clock must not manufacture a short successful age')
        self.lib.onboard_close_read(None, c.byref(metrics))
        self.lib.onboard_close_record(None, 350000, 350000, 0)

    def test_http_writer_and_service_reader_observe_monotonic_maximum(self):
        close = CloseMetrics()
        barrier = threading.Barrier(2)
        failures = []

        def writer():
            barrier.wait()
            for index in range(1, 6001):
                self.lib.onboard_close_record(c.byref(close), 350000, 100000 + (index * 37) % 300000,
                                              -1 if index % 13 == 0 else 0)

        def reader():
            barrier.wait()
            previous = 0
            observed = Metrics()
            for _ in range(6000):
                self.lib.onboard_close_read(c.byref(close), c.byref(observed))
                if observed.close_maximum_us < previous or observed.close_last_us > observed.close_maximum_us:
                    failures.append((observed.close_last_us, observed.close_maximum_us, previous))
                previous = observed.close_maximum_us

        threads = [threading.Thread(target=writer), threading.Thread(target=reader)]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join(10)
            self.assertFalse(thread.is_alive())
        self.assertEqual(failures, [])
        self.assertEqual(close.errors, 6000 // 13)
        self.assertEqual(close.last_us, 6000 * 37 % 300000)


if __name__ == '__main__':
    unittest.main()
