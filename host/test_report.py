import unittest

from report import histogram_values, render_histogram, render_report


class ReportTests(unittest.TestCase):
    def test_histogram_requires_all_buckets(self):
        with self.assertRaises(ValueError):
            histogram_values({"hist": [1, 2]})

    def test_report_contains_offline_chart_and_escaped_evidence(self):
        result = {
            "elapsed": 60.0, "observed_modes": ["NORMAL"],
            "fault_events": [], "violations": [], "completed": True,
            "stats": {"p50_us": 4, "p99_us": 8, "max_us": 16,
                      "hist": [1] + [0] * 31},
        }
        report = render_report(
            {name: dict(result, scenario=name)
             for name in ("F{}".format(index) for index in range(8))},
            "explorer <passed>", "CAUGHT M01")
        self.assertIn("<svg", report)
        self.assertNotIn("https://", report)
        self.assertIn("explorer &lt;passed&gt;", report)
        self.assertIn("F7", report)


if __name__ == "__main__":
    unittest.main()
