"""Independent JSON1, actual-page and immutable deadline boundary checks."""

import copy
import ctypes as c
import json
from pathlib import Path
import subprocess
import unittest

from native import Counts, HttpMetrics, Native, ROOT, Value


class JsonContract(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.native = Native()
        cls.lib = cls.native.lib

    @classmethod
    def tearDownClass(cls):
        cls.native.close()

    def value(self):
        value = Value()
        value.copy_us = 2**64 - 1
        value.sample.sample_us = value.copy_us - 1000
        value.age_us = 1000
        value.sample.raw_angle = 4095
        value.sample.bus_duration_us = 2000
        value.sample.valid = True
        value.diagnostic.status = 103
        value.diagnostic.status_present = True
        value.diagnostic.magnet_ok = True
        value.rotation.angle_valid = value.rotation.speed_valid = value.rotation.acceleration_valid = True
        value.rotation.angle_mdeg = 359912
        value.rotation.speed_mdeg_per_second = -(2**31)
        value.rotation.acceleration_mdeg_per_second_squared = 2**31 - 1
        value.rotation.speed_center_us = value.sample.sample_us - 40000
        value.rotation.acceleration_center_us = value.sample.sample_us - 90000
        value.rotation.phase = 3
        for field, _ in Counts._fields_:
            if field == "phase_entries":
                for index in range(7):
                    value.counts.phase_entries[index] = 2**32 - 1
            else:
                setattr(value.counts, field, 2**32 - 1)
        return value

    def encoded(self, value):
        output = c.create_string_buffer(2048)
        length = c.c_uint32(55)
        metrics = HttpMetrics(*([2**32 - 1] * 4))
        ret = self.lib.onboard_json_encode(c.byref(value), c.byref(metrics), output, 2048, c.byref(length))
        self.assertEqual(ret, 0)
        self.assertLessEqual(length.value, 2048)
        return output.raw[:length.value]

    def page(self, cases):
        script = Path(__file__).with_name('validate_page.cjs')
        result = subprocess.run(['C:/Program Files/nodejs/node.exe', str(script)], input=json.dumps(cases),
                                text=True, capture_output=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_actual_c_to_page_uint64_signed_extremes_and_null_validity(self):
        cases = []
        for phase in range(6):
            value = self.value()
            value.rotation.phase = phase
            body = json.loads(self.encoded(value))
            self.assertEqual(body['now_us'], '18446744073709551615')
            self.assertEqual(body['speed_mdeg_s'], -2147483648)
            self.assertEqual(body['acceleration_mdeg_s2'], 2147483647)
            self.assertIs(type(body['valid']['raw']), bool)
            cases.append(dict(name=f'actual-C-phase-{phase}', body=body, accept=True))
        value = self.value()
        value.sample.sample_us = 1000000
        value.rotation.speed_center_us = 960000
        value.rotation.acceleration_center_us = 900000
        self.lib.onboard_project(c.byref(value), value.sample.sample_us + 20001)
        body = json.loads(self.encoded(value))
        self.assertEqual(body['phase'], 6)
        self.assertTrue(all(not flag for flag in body['valid'].values()))
        self.assertTrue(all(body[key] is None for key in ('raw', 'status', 'angle_mdeg', 'speed_mdeg_s', 'acceleration_mdeg_s2', 'speed_center_us', 'acceleration_center_us')))
        cases.append(dict(name='actual-C-stale', body=body, accept=True))
        empty = Value()
        empty.copy_us = 1000
        empty.rotation.phase = 6
        body = json.loads(self.encoded(empty))
        self.assertIsNone(body['sample_us'])
        self.assertIsNone(body['age_us'])
        self.assertTrue(all(value is None for value in body['timing'].values()))
        cases.append(dict(name='actual-C-before-first-read', body=body, accept=True))
        self.page(cases)

    def test_page_rejects_malformed_and_incoherent_snapshots(self):
        good = json.loads(self.encoded(self.value()))
        cases = []
        mutations = [('schema', True), ('source', 'SIMULATED'), ('now_us', 1000),
                     ('now_us', '18446744073709551616'), ('raw', True), ('raw', 4096),
                     ('speed_mdeg_s', None), ('phase', 7), ('age_us', 999),
                     ('speed_center_us', None)]
        for key, value in mutations:
            body = copy.deepcopy(good)
            body[key] = value
            cases.append(dict(name=f'bad-{key}-{value}', body=body, accept=False))
        for key in ('counts', 'resources', 'valid', 'errors', 'timing'):
            body = copy.deepcopy(good)
            del body[key]
            cases.append(dict(name='missing-' + key, body=body, accept=False))
        body = copy.deepcopy(good)
        body['counts']['phase_entries'] = [0] * 6
        cases.append(dict(name='six-phase-counters', body=body, accept=False))
        body = copy.deepcopy(good)
        body['errors']['native'] = 263
        cases.append(dict(name='native-failure-with-valid-measurements', body=body, accept=False))
        empty = Value()
        empty.copy_us = 1000
        empty.rotation.phase = 6
        body = json.loads(self.encoded(empty))
        body['timing']['bus_us'] = 0
        cases.append(dict(name='unmeasured-timing-must-be-null', body=body, accept=False))
        self.page(cases)

    def test_json_capacity_guard_and_error_length(self):
        value = self.value()
        metrics = HttpMetrics(*([2**32 - 1] * 4))
        actual = self.encoded(value)
        for capacity in (0, len(actual) - 1):
            guarded = c.create_string_buffer(b'Q' * 2050, 2050)
            length = c.c_uint32(55)
            ret = self.lib.onboard_json_encode(c.byref(value), c.byref(metrics), c.byref(guarded, 1), capacity, c.byref(length))
            self.assertNotEqual(ret, 0)
            self.assertEqual(length.value, 0)
            self.assertEqual(guarded.raw[0], ord('Q'))
            self.assertEqual(guarded.raw[capacity + 1], ord('Q'))
        length = c.c_uint32(55)
        output = c.create_string_buffer(2049)
        self.assertNotEqual(self.lib.onboard_json_encode(c.byref(value), c.byref(metrics), output, 2049, c.byref(length)), 0)
        self.assertEqual(length.value, 0)

    def test_absolute_250ms_budget_never_refreshes_on_partial_io(self):
        deadline = c.c_int64()
        self.assertEqual(self.lib.bench_network_deadline_start(100000, c.byref(deadline)), 0)
        self.assertEqual(deadline.value, 350000)
        for now, expected, success in ((100000, 250000, True), (200000, 150000, True),
                                       (349999, 1, True), (350000, 0, False), (350001, 0, False), (99999, 0, False)):
            remaining = c.c_uint32(99)
            ret = self.lib.bench_network_deadline_remaining(deadline.value, now, c.byref(remaining))
            self.assertEqual(ret == 0, success)
            self.assertEqual(remaining.value, expected)
            self.assertEqual(deadline.value, 350000)
        self.assertNotEqual(self.lib.bench_network_deadline_start(2**63 - 250000, c.byref(deadline)), 0)


if __name__ == '__main__':
    unittest.main()
