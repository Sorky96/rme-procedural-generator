import unittest

from g8_benchmark import compare_reports, summarize


def row(ms=10, fingerprint="abc", **changes):
    return dict(dict(map="empty", side=100, floors="one", seed=1729, candidates=1,
                     x=100, y=100, status="PASS", actual_seed=1729, preview_ms=ms,
                     fingerprint=fingerprint), **changes)


class BenchmarkSummaryTest(unittest.TestCase):
    def test_median_range_and_noisy_ratio(self):
        metrics, ratio, identical = summarize([row(10), row(16), row(100, status="FAILED")])
        self.assertEqual(metrics["preview_ms"], (13, 10, 16))
        self.assertEqual(ratio, 1.6)
        self.assertTrue(identical)

    def test_insufficient_runs_and_mismatch(self):
        self.assertIsNone(summarize([row()])[2])
        self.assertEqual(summarize([row(status="REFUSED")]), ({}, None, None))
        self.assertFalse(summarize([row(), row(fingerprint="def")])[2])

    def test_compare_ignores_timings_and_repetitions_but_matches_all_cases(self):
        previous = [row(), row(side=500)]
        self.assertTrue(compare_reports([row(8), row(12), row(20, side=500)], previous))
        self.assertFalse(compare_reports([row()], previous))
        self.assertFalse(compare_reports([row(x=101), row(side=500)], previous))
        self.assertFalse(compare_reports([row(fingerprint="def"), row(side=500)], previous))
        self.assertFalse(compare_reports([row(), row(side=500, status="FAILED")], previous))


if __name__ == "__main__":
    unittest.main()
