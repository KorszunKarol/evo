"""Measurement-contract tests; no simulation subprocesses required."""
import sqlite3
import unittest

from benchmark_simulation import completed_frame_times, percentile


class CompletedFrameTimingTests(unittest.TestCase):
    def setUp(self):
        self.db = sqlite3.connect(":memory:")
        self.addCleanup(self.db.close)
        self.db.execute("CREATE TABLE frame_timings(tick INTEGER, duration_ms REAL)")

    def test_uses_completed_frames_and_exact_warmup_window(self):
        self.db.executemany("INSERT INTO frame_timings VALUES (?, ?)",
                            [(0, 999), (1, 12), (2, 18), (3, 15)])
        self.db.execute("CREATE TABLE ticks(tick INTEGER, wall_ms REAL)")
        self.db.executemany("INSERT INTO ticks VALUES (?, ?)",
                            [(0, 1), (1, 1), (2, 1), (3, 1)])
        times = completed_frame_times(self.db, [0, 1, 2, 3], 1)
        self.assertEqual(times, [12, 18, 15])
        self.assertEqual(percentile(times, .5), 15)
        self.assertEqual(percentile(times, .95), 18)

    def test_rejects_legacy_partial_measurement(self):
        self.db.execute("DROP TABLE frame_timings")
        with self.assertRaisesRegex(RuntimeError, "rebuild both A/B"):
            completed_frame_times(self.db, [0], 0)

    def test_rejects_missing_or_duplicate_frames(self):
        for rows in [[(0, 1)], [(0, 1), (0, 2)], [(1, 1), (2, 2)]]:
            with self.subTest(rows=rows):
                self.db.execute("DELETE FROM frame_timings")
                self.db.executemany("INSERT INTO frame_timings VALUES (?, ?)", rows)
                with self.assertRaisesRegex(RuntimeError, "every simulation tick"):
                    completed_frame_times(self.db, [0, 1], 0)

    def test_rejects_invalid_durations(self):
        for duration in [-1, float("inf"), None, "invalid"]:
            with self.subTest(duration=duration):
                self.db.execute("DELETE FROM frame_timings")
                self.db.execute("INSERT INTO frame_timings VALUES (0, ?)", (duration,))
                with self.assertRaisesRegex(RuntimeError, "finite and non-negative"):
                    completed_frame_times(self.db, [0], 0)


if __name__ == "__main__":
    unittest.main()
