#!/usr/bin/env python3
"""Build the offline M5 report from saved scenario and proof evidence."""

import csv
import html
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
EVIDENCE = ROOT / "docs" / "evidence"
SCENARIOS = tuple("F{}".format(index) for index in range(8))
BUCKETS = 32


def load_result(path):
    with path.open("r", encoding="utf-8") as evidence_file:
        for line in evidence_file:
            if line.startswith("RESULT_JSON "):
                result = json.loads(line[len("RESULT_JSON "):])
                if not isinstance(result, dict):
                    raise ValueError("{} has invalid result JSON".format(path))
                return result
    raise ValueError("{} has no RESULT_JSON output".format(path))


def histogram_values(stats):
    values = stats.get("hist")
    if isinstance(values, str):
        values = [int(value, 10) for value in values.split(",")]
    if (not isinstance(values, list) or len(values) != BUCKETS or
            any(not isinstance(value, int) or value < 0 for value in values)):
        raise ValueError("F6 must contain all 32 non-negative histogram buckets")
    return values


def render_histogram(values):
    width = 800
    height = 220
    plot_height = 170
    max_count = max(values) or 1
    bars = []
    for index, count in enumerate(values):
        bar_height = int(count * plot_height / max_count)
        x = 36 + index * 23
        y = 185 - bar_height
        bars.append(
            '<rect x="{}" y="{}" width="15" height="{}" '
            'aria-label="bucket {}: {} samples"><title>bucket {}: '
            '{} samples</title></rect>'.format(
                x, y, bar_height, index, count, index, count))
    return (
        '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {} {}" '
        'role="img" aria-label="F6 voter round-time histogram">'
        '<style>rect{{fill:#2864a5}} line{{stroke:#555}} '
        'text{{font:11px sans-serif;fill:#222}}</style>'
        '<line x1="30" y1="185" x2="780" y2="185"/>{}'
        '<text x="36" y="210">log2 bucket (microseconds)</text>'
        '<text x="36" y="14">samples; largest bucket: {}</text>'
        '</svg>'.format(width, height, "".join(bars), max_count))


def write_histogram_csv(path, values):
    with path.open("w", encoding="utf-8", newline="") as output_file:
        writer = csv.writer(output_file, lineterminator="\n")
        writer.writerow(("bucket", "minimum_us", "maximum_us", "samples"))
        for index, count in enumerate(values):
            minimum = 0 if index == 0 else 1 << (index - 1)
            maximum = 1 << index
            writer.writerow((index, minimum, maximum, count))


def scenario_verdict(scenario, result):
    """Return a concise scenario-specific pass/fail summary."""
    violations = len(result.get("violations", []))
    if violations:
        return "FAIL ({} observer violations)".format(violations)
    if scenario == "F4":
        checks = result.get("event_checks", [])
        ghost_ok = bool(checks) and all(
            c.get("passed") and c.get("hold_passed") and c.get("reset_seen")
            for c in checks)
        if ghost_ok:
            return "PASS (ghost forced S1 red; R1 held locked until reset; partial run expected)"
        return "FAIL (ghost hold check did not pass)"
    if scenario == "F7":
        inj = len(result.get("injections", []))
        faults = len(result.get("fault_events", []))
        return "PASS ({} scheduled injections, {} SAFE entries, 0 violations)".format(
            inj, faults)
    if scenario == "F6":
        max_us = result.get("stats", {}).get("max_us", "n/a")
        return "PASS (4-vCPU load soak; max={} us; QEMU TCG)".format(max_us)
    if result.get("completed"):
        return "PASS (completed, 0 violations)"
    return "PASS (0 violations)"


def render_report(results, explorer_text, mutant_text):
    rows = []
    for scenario in SCENARIOS:
        result = results[scenario]
        stats = result.get("stats", {})
        rows.append(
            "<tr><th scope=\"row\">{}</th><td>{:.2f}s</td>"
            "<td>{}</td><td>{}</td><td>{}</td><td>{}</td>"
            "<td>{}/{}/{}</td><td>{}</td></tr>".format(
                html.escape(scenario), result.get("elapsed", 0.0),
                html.escape(",".join(result.get("observed_modes", []))),
                len(result.get("fault_events", [])),
                len(result.get("violations", [])),
                "yes" if result.get("completed") else "no (partial)",
                stats.get("p50_us", "n/a"), stats.get("p99_us", "n/a"),
                stats.get("max_us", "n/a"),
                html.escape(scenario_verdict(scenario, result))))
    values = histogram_values(results["F6"].get("stats", {}))
    explorer_text = html.escape(explorer_text.strip())
    mutant_text = html.escape(mutant_text.strip())
    return """<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>TrackLock M5 evidence report</title>
<style>
body{{font:16px/1.5 system-ui,sans-serif;max-width:1100px;margin:2rem auto;padding:0 1rem;color:#17212b}}
table{{border-collapse:collapse;width:100%}}th,td{{border:1px solid #8794a1;padding:.45rem;text-align:left}}
th{{background:#e8eef4}}pre{{overflow:auto;background:#f2f4f6;padding:1rem}}
svg{{width:100%;height:auto;max-height:260px;background:#fff}}
.note{{border-left:4px solid #b7791f;padding:.5rem 1rem}}
</style>
</head>
<body>
<h1>TrackLock M5 scenario report</h1>
<p>Generated from the saved F0–F7 terminal evidence and the QNX voter statistics.
QEMU TCG timing is noisy and these measurements are observational, not hard
real-time guarantees or safety certification.</p>
<h2>Scenarios</h2>
<table><thead><tr><th>ID</th><th>Elapsed</th><th>Observed modes</th>
<th>Fault events</th><th>Observer violations</th><th>Completed</th>
<th>p50 / p99 / max (us)</th><th>Scenario-specific verdict</th></tr></thead><tbody>{}</tbody></table>
<h2>F6 round-time histogram</h2>
<p>Counts are the voter’s 32 log2 microsecond buckets. The matching raw counts
are in <code>F6-hist.csv</code>.</p>
{}
<h2>Host proof evidence</h2>
<h3>Explorer</h3><pre>{}</pre>
<h3>Mutation tests</h3><pre>{}</pre>
<p class="note">TrackLock is a hackathon prototype; it is not certified for
railway use and makes no SIL claim.</p>
</body>
</html>
""".format("".join(rows), render_histogram(values), explorer_text,
           mutant_text)


def main():
    results = {}
    for scenario in SCENARIOS:
        path = EVIDENCE / "{}.txt".format(scenario)
        result = load_result(path)
        if result.get("scenario") != scenario:
            raise ValueError("{} contains the wrong scenario result".format(
                path))
        results[scenario] = result
    explorer = (EVIDENCE / "M1-explore.txt").read_text(encoding="utf-8")
    mutants = (EVIDENCE / "M1-mutants.txt").read_text(encoding="utf-8")
    if "violations=0" not in explorer or "ab_equal=yes" not in explorer:
        raise ValueError("saved explorer evidence does not pass its checks")
    if mutants.count("CAUGHT ") != 10:
        raise ValueError("saved mutation evidence does not catch all 10 mutants")
    report = render_report(results, explorer, mutants)
    write_histogram_csv(
        EVIDENCE / "F6-hist.csv",
        histogram_values(results["F6"].get("stats", {})))
    output = EVIDENCE / "report.html"
    output.write_text(report, encoding="utf-8")
    print("Wrote {}".format(output.relative_to(ROOT)))
    print("Scenarios={} histogram_buckets={}".format(
        len(results), len(histogram_values(results["F6"].get("stats", {})))))


if __name__ == "__main__":
    main()
