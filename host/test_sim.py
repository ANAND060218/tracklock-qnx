import unittest

from sim import (
    Simulation, observer_violations, operator_guidance, parse_output,
    parse_stats, reset_bridge,
)


class ScriptedBridge:
    def __init__(self, responses):
        self.responses = iter(responses)
        self.requests = []

    def request(self, line):
        self.requests.append(line)
        return next(self.responses)


class BridgeProtocolTests(unittest.TestCase):
    def test_parse_output_checks_sequence_and_ranges(self):
        self.assertEqual(
            parse_output("OUT 42 1 1 1 1 0", 42),
            {"seq": 42, "mode": 1, "green": 1,
             "point_cmd": 1, "locked": 1, "fault": 0})
        self.assertIsNone(parse_output("OUT 42 1 4 1 1 0", 42))
        self.assertIsNone(parse_output("OUT 41 1 1 1 1 0", 42))
        self.assertIsNone(parse_output("garbage", 42))

    def test_parse_stats_preserves_all_histogram_buckets(self):
        counts = ",".join(str(value) for value in range(32))
        stats = parse_stats("mode=NORMAL p50_us=2 hist={}".format(counts))
        self.assertEqual(stats["p50_us"], 2)
        self.assertEqual(stats["hist"], list(range(32)))


class ResetPreflightTests(unittest.TestCase):
    def test_safe_reset_waits_for_five_matching_empty_rounds(self):
        bridge = ScriptedBridge(
            ["OUT 0 2 0 1 0 6", "ACK reset requested"] +
            ["OUT {} 2 0 1 0 6".format(sequence)
             for sequence in range(1, 5)] +
            ["OUT 5 1 0 1 0 0"])
        reset_bridge(bridge)
        self.assertEqual(
            bridge.requests,
            ["IN 0 0 1 0 0", "CMD reset"] +
            ["IN {} 0 1 0 0".format(sequence)
             for sequence in range(1, 6)])

    def test_init_preflight_waits_for_normal_without_reset(self):
        bridge = ScriptedBridge([
            "OUT 0 0 0 1 0 10",
            "OUT 1 0 0 1 0 10",
            "OUT 2 1 0 1 0 0",
        ])
        reset_bridge(bridge)
        self.assertEqual(
            bridge.requests,
            ["IN 0 0 1 0 0", "IN 1 0 1 0 0", "IN 2 0 1 0 0"])


class InteractiveRouteTests(unittest.TestCase):
    def test_ui_route_commands_request_only_the_selected_train(self):
        simulation = Simulation(ScriptedBridge([]))
        simulation.commands.put("request r1")
        simulation._run_commands()
        self.assertEqual(simulation.request_mask(), 1)
        self.assertEqual(simulation.last_command, "ACK R1 requested")

    def test_green_gated_command_is_applied_after_observed_green(self):
        simulation = Simulation(
            ScriptedBridge([]),
            events=[{"t": 1, "type": "cmd", "text": "kill b",
                     "when_green": 1}])
        simulation.elapsed = 1.0
        simulation._apply_events()
        self.assertEqual(simulation.event_index, 0)
        simulation.latest_output = {
            "mode": 1, "green": 1, "locked": 1, "point_cmd": 1}
        simulation._apply_events(after_output=True)
        self.assertEqual(simulation.event_index, 1)
        self.assertEqual(simulation.commands.get_nowait(), "kill b")


class SafetyObserverTests(unittest.TestCase):
    def test_detects_signal_conflict_and_occupied_route(self):
        output = {"green": 3, "mode": 1, "point_cmd": 1, "locked": 0}
        self.assertEqual(
            observer_violations(output, 4),
            ["O1 both signals green", "O2 R1 green with route occupancy",
             "O2 R2 green with route occupancy"])

    def test_detects_unsafe_point_change_and_safe_green(self):
        previous = {"locked": 1, "point_cmd": 1}
        output = {"green": 1, "mode": 2, "point_cmd": 2, "locked": 1}
        self.assertEqual(
            observer_violations(output, 0, previous),
            ["O3 points changed while a route was locked",
             "O5 SAFE with a green signal"])

    def test_detects_two_trains_in_one_section(self):
        output = {"green": 0, "mode": 1, "point_cmd": 1, "locked": 0}
        trains = {
            1: {"section": "J"},
            2: {"section": "J"},
        }
        self.assertEqual(
            observer_violations(output, 0, trains=trains),
            ["O4 two trains occupy the same section"])


class OperatorGuidanceTests(unittest.TestCase):
    def test_safe_latched_mode_explains_manual_reset(self):
        output = {"mode": 2}
        self.assertIn("request reset", operator_guidance(output, True))
        self.assertIn("track is clear", operator_guidance(output, True))

    def test_normal_mode_explains_route_controls(self):
        self.assertIn(
            "request R1 or R2",
            operator_guidance({"mode": 1}, True))

    def test_disconnected_bridge_is_reported_as_red_output(self):
        self.assertIn(
            "held red", operator_guidance({"mode": 2}, False))


if __name__ == "__main__":
    unittest.main()
