"""Regression cases for the Classic dialog leak gate."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'docs/procedural/smoke'))
from g1_leak_metrics import MIB, evaluate_trend


class LeakTrendTest(unittest.TestCase):
    def setUp(self):
        self.rows = [dict(working_set=0, private_bytes=0, gdi_objects=10, user_objects=10, handles=10)
                     for _ in range(121)]

    def test_warmup_and_transient_resources(self):
        for row in self.rows[:31]:
            row['private_bytes'] = 500 * MIB
        for row in self.rows[61:]:
            row['user_objects'] += 1
        self.rows[-1]['handles'] += 2
        trend, passed = evaluate_trend(self.rows, 30)
        self.assertTrue(passed)
        self.assertEqual(trend['private_bytes_slope_mib_per_cycle'], 0)
        self.assertEqual(trend['handles_growth_after_warmup'], 2)
        self.assertEqual(trend['user_objects_medians'], [10, 11, 11])

    def test_memory_limit(self):
        for key in ('working_set', 'private_bytes'):
            with self.subTest(key=key):
                rows = [dict(row, **{key: i * MIB}) for i, row in enumerate(self.rows)]
                self.assertTrue(evaluate_trend(rows, 30)[1])
                for i, row in enumerate(rows):
                    row[key] += i
                self.assertFalse(evaluate_trend(rows, 30)[1])

    def test_sustained_resource_growth_despite_last_sample(self):
        for key in ('gdi_objects', 'user_objects', 'handles'):
            with self.subTest(key=key):
                rows = [dict(row, **{key: 10 + i // 10}) for i, row in enumerate(self.rows)]
                rows[-1][key] = 10
                trend, passed = evaluate_trend(rows, 30)
                self.assertFalse(passed)
                self.assertGreater(trend[key + '_slope_per_cycle'], 0)


if __name__ == '__main__':
    unittest.main()
