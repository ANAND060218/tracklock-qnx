#!/usr/bin/env python3
"""TrackLock real-time train simulator and local operator view server."""

import argparse
import json
import queue
import random
import socket
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

SECTIONS = ("T1", "T2", "J", "T3")
SECTION_BITS = {name: 1 << index for index, name in enumerate(SECTIONS)}
ROUTE_SECTIONS = {1: ("T1", "J", "T3"), 2: ("T2", "J", "T3")}
ROUTE_MASKS = {route: sum(SECTION_BITS[name] for name in sections)
               for route, sections in ROUTE_SECTIONS.items()}
ROUTE_GREEN = {1: 1, 2: 2}
ROUTE_LOCK = {1: 1, 2: 2}
MODE_NAMES = {0: "INIT", 1: "NORMAL", 2: "SAFE"}
FAULT_NAMES = {
    0: "NONE", 1: "MISMATCH", 2: "TIMEOUT_A", 3: "TIMEOUT_B",
    4: "BAD_EPOCH", 5: "BAD_CRC", 6: "STALE_INPUT",
    7: "MALFORMED_INPUT", 8: "CHANNEL_DOWN_A",
    9: "CHANNEL_DOWN_B", 10: "NOT_READY",
}
PERIOD = 0.05
SAFE_OUTPUT = {
    "seq": 0, "mode": 2, "green": 0, "point_cmd": 1,
    "locked": 0, "fault": 10,
}


def parse_output(line, expected_sequence=None):
    """Parse and range-check one bridge OUT line."""
    if not isinstance(line, str):
        return None
    fields = line.strip().split()
    if len(fields) != 7 or fields[0] != "OUT":
        return None
    try:
        values = [int(value, 10) for value in fields[1:]]
    except ValueError:
        return None
    sequence, mode, green, point_cmd, locked, fault = values
    if (sequence < 0 or mode not in MODE_NAMES or green not in range(4) or
            point_cmd not in (1, 2) or locked not in range(4) or
            fault not in FAULT_NAMES):
        return None
    if expected_sequence is not None and sequence != expected_sequence:
        return None
    return {
        "seq": sequence, "mode": mode, "green": green,
        "point_cmd": point_cmd, "locked": locked, "fault": fault,
    }


def observer_violations(output, occupancy, previous_output=None, trains=None):
    """Return safety observer failures for one real output and input sample."""
    failures = []
    if output["green"] & 3 == 3:
        failures.append("O1 both signals green")
    if output["green"] & 1 and occupancy & ROUTE_MASKS[1]:
        failures.append("O2 R1 green with route occupancy")
    if output["green"] & 2 and occupancy & ROUTE_MASKS[2]:
        failures.append("O2 R2 green with route occupancy")
    if (previous_output is not None and previous_output["locked"] != 0 and
            output["point_cmd"] != previous_output["point_cmd"]):
        failures.append("O3 points changed while a route was locked")
    if output["mode"] == 2 and output["green"] != 0:
        failures.append("O5 SAFE with a green signal")
    if trains is not None:
        sections = [train["section"] for train in trains.values()
                    if train["section"] is not None]
        if len(sections) != len(set(sections)):
            failures.append("O4 two trains occupy the same section")
    return failures


def operator_guidance(output, connected):
    if not connected:
        return "Bridge unavailable; all signals are held red."
    if output["mode"] == 2:
        return "SAFE is latched. Confirm the track is clear, then request reset."
    if output["mode"] == 0:
        return "Waiting for the voter and both channels to become ready."
    return "NORMAL: request R1 or R2 to run a train."


class BridgeClient:
    def __init__(self, host, port):
        self.host = host
        self.port = port
        self.connection = None

    def close(self):
        if self.connection is not None:
            try:
                self.connection.close()
            except OSError:
                pass
            self.connection = None

    def _connect(self):
        self.connection = socket.create_connection(
            (self.host, self.port), timeout=0.1)
        self.connection.settimeout(0.15)

    def request(self, line):
        if self.connection is None:
            try:
                self._connect()
            except OSError:
                self.close()
                return None
        try:
            self.connection.sendall((line + "\n").encode("ascii"))
            received = bytearray()
            while len(received) <= 512:
                chunk = self.connection.recv(1)
                if not chunk:
                    raise ConnectionError("bridge closed the connection")
                if chunk == b"\n":
                    return received.decode("ascii").rstrip("\r")
                received.extend(chunk)
            raise ValueError("bridge response exceeded 512 bytes")
        except (OSError, UnicodeError, ValueError):
            self.close()
            return None


class Simulation:
    def __init__(self, bridge, events=None, duration=0.0, fault_hooks=False,
                 dispatcher=False, seed=1):
        self.bridge = bridge
        self.events = sorted(events or [], key=lambda event: event["t"])
        self.duration = duration
        self.fault_hooks = fault_hooks
        self.dispatcher = dispatcher
        self.random = random.Random(seed)
        self.event_index = 0
        self.elapsed = 0.0
        self.sequence = 0
        self.requested = {1: False, 2: False}
        self.trains = {
            1: {"section": None, "travel": 0.0, "done": False},
            2: {"section": None, "travel": 0.0, "done": False},
        }
        self.point_cmd = 1
        self.point_det = 1
        self.point_remaining = 0.0
        self.ghosts = {}
        self.malformed_next = False
        self.commands = queue.Queue()
        self.latest_output = dict(SAFE_OUTPUT)
        self.previous_real_output = None
        self.last_output_time = 0.0
        self.connected = False
        self.last_stats = {}
        self.last_command = ""
        self.violations = []
        self.observed_modes = set()
        self.observed_faults = set()
        self.fault_events = []
        self.previous_fault = 0
        self.last_fuzz_request = 0.0
        self.next_fuzz_at = 0.0
        self.state_lock = threading.Lock()
        self.public_state = self._make_public_state()

    def occupancy(self):
        occupied = 0
        for train in self.trains.values():
            if train["section"] is not None:
                occupied |= SECTION_BITS[train["section"]]
        return occupied

    def request_mask(self):
        return sum(ROUTE_GREEN[route] for route, requested in
                   self.requested.items() if requested)

    def _apply_events(self):
        while (self.event_index < len(self.events) and
               self.events[self.event_index]["t"] <= self.elapsed):
            event = self.events[self.event_index]
            self.event_index += 1
            kind = event["type"]
            if kind == "request":
                route = int(event["route"])
                if route not in self.requested:
                    raise ValueError("request route must be 1 or 2")
                self.requested[route] = True
            elif kind == "ghost":
                section = event["section"]
                if section not in SECTION_BITS:
                    raise ValueError("ghost section is unknown")
                self.ghosts[section] = self.elapsed + float(event["for"])
            elif kind == "malformed":
                self.malformed_next = True
            elif kind == "cmd":
                command = event["text"]
                self.commands.put(command)
            else:
                raise ValueError("unknown scenario event: " + kind)

    def _run_commands(self):
        route_commands = {"request r1": 1, "request r2": 2}
        command_map = {
            "reset": "CMD reset",
            "stats": "CMD stats",
            "stall a 100": "CMD stall a 100",
            "flip b 3": "CMD flip b 3",
        }
        for unused in range(8):
            try:
                command = self.commands.get_nowait()
            except queue.Empty:
                break
            if command.startswith("CMD "):
                command = command[4:]
            route = route_commands.get(command)
            if route is not None:
                self.requested[route] = True
                self.last_command = "ACK R{} requested".format(route)
                continue
            wire_command = command_map.get(command)
            if wire_command is None:
                self.last_command = "ERR unsupported command"
                continue
            response = self.bridge.request(wire_command)
            self.last_command = response or "ERR bridge unavailable"

    def _input_line(self, occupancy):
        sensor_occupancy = occupancy
        for section, expires in list(self.ghosts.items()):
            if expires <= self.elapsed:
                del self.ghosts[section]
            else:
                sensor_occupancy |= SECTION_BITS[section]
        point_detection = 0 if self.point_remaining > 0 else self.point_det
        self.sequence = (self.sequence + 1) & 0xFFFFFFFF
        if self.malformed_next:
            self.malformed_next = False
            return "IN invalid", None
        return ("IN {} {} {} {} 0".format(
            self.sequence, sensor_occupancy, point_detection,
            self.request_mask()), self.sequence)

    def _advance_train(self, route, output, delta):
        train = self.trains[route]
        if train["done"]:
            return
        if train["section"] is None:
            green = ROUTE_GREEN[route]
            if output["mode"] == 1 and output["green"] & green:
                train["section"] = ROUTE_SECTIONS[route][0]
                train["travel"] = 0.0
            return
        train["travel"] += delta
        while train["travel"] >= 2.0:
            train["travel"] -= 2.0
            sections = ROUTE_SECTIONS[route]
            current = sections.index(train["section"])
            if current + 1 == len(sections):
                train["section"] = None
                train["done"] = True
                self.requested[route] = False
                return
            train["section"] = sections[current + 1]

    def _advance_point(self, output, delta):
        if output["point_cmd"] != self.point_cmd:
            self.point_cmd = output["point_cmd"]
            self.point_remaining = 2.0
            self.point_det = 0
        if self.point_remaining > 0:
            self.point_remaining = max(0.0, self.point_remaining - delta)
            if self.point_remaining == 0:
                self.point_det = self.point_cmd

    def _make_public_state(self):
        return {
            "elapsed": 0.0, "connected": False, "occupancy": [],
            "point_cmd": 1, "point_det": 1, "mode": "SAFE",
            "fault": 10, "fault_name": "NOT_READY", "green": [],
            "locked": [], "trains": [], "stats": {},
            "last_command": "", "violations": [],
            "fault_hooks": self.fault_hooks,
        }

    def _publish(self, output, occupancy):
        with self.state_lock:
            self.public_state = {
                "elapsed": round(self.elapsed, 2),
                "connected": self.connected,
                "occupancy": [name for name in SECTIONS
                              if occupancy & SECTION_BITS[name]],
                "point_cmd": output["point_cmd"],
                "point_det": self.point_det if self.point_remaining == 0 else 0,
                "mode": MODE_NAMES[output["mode"]],
                "fault": output["fault"],
                "fault_name": FAULT_NAMES[output["fault"]],
                "operator_guidance": operator_guidance(
                    output, self.connected),
                "green": [f"R{route}" for route, bit in ROUTE_GREEN.items()
                          if output["green"] & bit],
                "locked": [f"R{route}" for route, bit in ROUTE_LOCK.items()
                           if output["locked"] & bit],
                "trains": [
                    {"route": route,
                     "section": train["section"],
                     "done": train["done"],
                     "waiting": self.requested[route] and
                                train["section"] is None}
                    for route, train in self.trains.items()
                ],
                "stats": self.last_stats,
                "last_command": self.last_command,
                "violations": self.violations[-10:],
                "fault_hooks": self.fault_hooks,
            }

    def snapshot(self):
        with self.state_lock:
            return json.loads(json.dumps(self.public_state))

    def all_trains_done(self):
        return all(train["done"] for train in self.trains.values())

    def finished(self):
        return self.all_trains_done() and self.latest_output["locked"] == 0

    def run(self, serve_web=False, web_host="127.0.0.1", web_port=8080):
        web_server = None
        if serve_web:
            web_server = start_web_server(self, web_host, web_port)
            print("TrackLock view: http://{}:{}".format(web_host, web_port),
                  flush=True)
        started = time.monotonic()
        previous_tick = started
        next_tick = started
        next_stats = started
        self.last_output_time = started
        try:
            while True:
                now = time.monotonic()
                self.elapsed = now - started
                self._apply_events()
                if self.dispatcher and self.elapsed >= self.next_fuzz_at:
                    route = self.random.choice((1, 2))
                    self.requested[route] = True
                    self.next_fuzz_at = self.elapsed + self.random.uniform(
                        0.5, 3.0)
                self._run_commands()
                occupancy = self.occupancy()
                input_line, expected_sequence = self._input_line(occupancy)
                response = self.bridge.request(input_line)
                output = parse_output(response, expected_sequence)
                now = time.monotonic()
                self.connected = output is not None
                if output is not None:
                    self.last_output_time = now
                    failures = observer_violations(
                        output, occupancy, self.previous_real_output,
                        self.trains)
                    if failures:
                        self.violations.extend(
                            "{} at {:.2f}s".format(failure, self.elapsed)
                            for failure in failures)
                    self.previous_real_output = output
                    self.latest_output = output
                elif now - self.last_output_time >= 0.15:
                    self.latest_output = {
                        "seq": self.sequence, "mode": 2, "green": 0,
                        "point_cmd": self.point_cmd,
                        "locked": self.latest_output["locked"], "fault": 6,
                    }
                self.observed_modes.add(self.latest_output["mode"])
                self.observed_faults.add(self.latest_output["fault"])
                if (self.latest_output["fault"] != 0 and
                        self.latest_output["fault"] != self.previous_fault):
                    self.fault_events.append({
                        "t": round(self.elapsed, 2),
                        "fault": self.latest_output["fault"],
                    })
                self.previous_fault = self.latest_output["fault"]
                delta = min(0.1, max(0.0, now - previous_tick))
                previous_tick = now
                self._advance_point(self.latest_output, delta)
                for route in (1, 2):
                    self._advance_train(route, self.latest_output, delta)
                self._publish(self.latest_output, occupancy)
                if now >= next_stats:
                    stats_response = self.bridge.request("CMD stats")
                    if stats_response and stats_response.startswith("ACK "):
                        self.last_stats = parse_stats(stats_response[4:])
                    next_stats = now + 1.0
                if self.duration > 0 and self.elapsed >= self.duration:
                    break
                if self.duration > 0 and self.finished():
                    break
                next_tick += PERIOD
                delay = next_tick - time.monotonic()
                if delay > 0:
                    time.sleep(delay)
                else:
                    next_tick = time.monotonic()
        finally:
            self.bridge.close()
            if web_server is not None:
                web_server.shutdown()
                web_server.server_close()
        return {
            "elapsed": self.elapsed,
            "completed": self.finished(),
            "violations": list(self.violations),
            "output": self.latest_output,
            "observed_modes": [
                MODE_NAMES[mode] for mode in sorted(self.observed_modes)
            ],
            "fault_codes": sorted(
                fault for fault in self.observed_faults if fault != 0
            ),
            "fault_events": list(self.fault_events),
        }


def parse_stats(text):
    stats = {}
    for field in text.strip().split():
        if "=" not in field:
            continue
        key, value = field.split("=", 1)
        try:
            stats[key] = int(value, 10)
        except ValueError:
            stats[key] = value
    return stats


def reset_bridge(bridge):
    output = parse_output(bridge.request("IN 0 0 1 0 0"))
    if output is None:
        raise RuntimeError("bridge reset preflight could not read voter output")
    if output["mode"] == 1 and output["fault"] == 0:
        return
    if output["mode"] == 0:
        for sequence in range(1, 6):
            output = parse_output(
                bridge.request("IN {} 0 1 0 0".format(sequence)))
            if output is None:
                raise RuntimeError(
                    "bridge initialization preflight lost voter output")
            if output["mode"] == 1 and output["fault"] == 0:
                return
        raise RuntimeError(
            "bridge initialization preflight did not reach NORMAL")
    if output["mode"] != 2:
        raise RuntimeError("bridge reset preflight received invalid mode")
    response = bridge.request("CMD reset")
    if response != "ACK reset requested":
        raise RuntimeError("bridge reset preflight failed: {}".format(
            response or "no response"))
    for sequence in range(1, 6):
        response = bridge.request(
            "IN {} 0 1 0 0".format(sequence))
        output = parse_output(response)
        if output is None:
            raise RuntimeError("bridge reset preflight lost voter output")
    if output["mode"] != 1 or output["fault"] != 0:
        raise RuntimeError("bridge reset preflight did not restore NORMAL")


def load_scenario(path):
    with open(path, "r", encoding="utf-8") as scenario_file:
        scenario = json.load(scenario_file)
    if (not isinstance(scenario, dict) or
            not isinstance(scenario.get("duration"), (int, float)) or
            scenario["duration"] <= 0 or
            not isinstance(scenario.get("events"), list)):
        raise ValueError("scenario needs a positive duration and events list")
    for event in scenario["events"]:
        if (not isinstance(event, dict) or
                not isinstance(event.get("t"), (int, float)) or
                event["t"] < 0 or not isinstance(event.get("type"), str)):
            raise ValueError("scenario event is missing t or type")
    return scenario


def start_web_server(simulation, host, port):
    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            if self.path == "/api/state":
                body = json.dumps(simulation.snapshot()).encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
            elif self.path == "/":
                body = (Path(__file__).with_name("view.html")
                        .read_bytes())
                self.send_response(200)
                self.send_header("Content-Type", "text/html; charset=utf-8")
            else:
                self.send_error(404)
                return
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def do_POST(self):
            if self.path != "/api/command":
                self.send_error(404)
                return
            try:
                length = int(self.headers.get("Content-Length", "0"))
                if length <= 0 or length > 1024:
                    raise ValueError("invalid request size")
                payload = json.loads(self.rfile.read(length))
                command = payload.get("command")
                allowed = {
                    "reset", "stats", "request r1", "request r2",
                    "stall a 100", "flip b 3",
                }
                if command not in allowed:
                    raise ValueError("unsupported command")
                if (command in {"stall a 100", "flip b 3"} and
                        not simulation.fault_hooks):
                    raise ValueError("fault hooks are disabled")
            except (ValueError, json.JSONDecodeError) as error:
                body = json.dumps({"error": str(error)}).encode("utf-8")
                self.send_response(400)
            else:
                simulation.commands.put(command)
                body = json.dumps({"queued": command}).encode("utf-8")
                self.send_response(202)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def log_message(self, format_string, *args):
            return

    server = ThreadingHTTPServer((host, port), Handler)
    server.daemon_threads = True
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    return server


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", default="127.0.0.1",
                        help="QNX bridge host (default: 127.0.0.1)")
    parser.add_argument("--port", type=int, default=5555)
    parser.add_argument("--web-host", default="127.0.0.1")
    parser.add_argument("--web-port", type=int, default=8080)
    parser.add_argument("--script", help="run a JSON scenario without the UI")
    parser.add_argument(
        "--reset-before-script", action="store_true",
        help="request an operator reset before a scripted run")
    parser.add_argument("--fault-hooks", action="store_true")
    parser.add_argument("--dispatcher", choices=("fuzz",))
    parser.add_argument("--seed", type=int, default=1)
    arguments = parser.parse_args()

    if arguments.reset_before_script and not arguments.script:
        parser.error("--reset-before-script requires --script")
    scenario = load_scenario(arguments.script) if arguments.script else None
    bridge = BridgeClient(arguments.host, arguments.port)
    if arguments.reset_before_script:
        reset_bridge(bridge)
    simulation = Simulation(
        bridge,
        events=scenario["events"] if scenario else None,
        duration=float(scenario["duration"]) if scenario else 0.0,
        fault_hooks=arguments.fault_hooks,
        dispatcher=arguments.dispatcher == "fuzz",
        seed=arguments.seed)
    result = simulation.run(
        serve_web=scenario is None,
        web_host=arguments.web_host, web_port=arguments.web_port)
    if scenario is not None:
        modes = ",".join(result["observed_modes"]) or "none"
        print("{}: elapsed={:.2f}s completed={} modes={} faults={} "
              "observer_violations={}".format(
                  scenario.get("name", "scenario"), result["elapsed"],
                  result["completed"], modes, len(result["fault_codes"]),
                  len(result["violations"])))
        expectations = scenario.get("expect", {})
        passed = True
        expected_mode = expectations.get("mode")
        if expected_mode and result["observed_modes"] != [expected_mode]:
            print("ACCEPTANCE FAILED: expected mode {} throughout".format(
                expected_mode))
            passed = False
        expected_faults = expectations.get("fault_codes")
        if (expected_faults is not None and
                result["fault_codes"] != expected_faults):
            print("ACCEPTANCE FAILED: expected fault codes {}".format(
                expected_faults))
            passed = False
        for violation in result["violations"]:
            print("VIOLATION " + violation)
        for event in result["fault_events"]:
            print("FAULT t={:.2f}s code={}".format(
                event["t"], event["fault"]))
        if (not result["completed"] or result["violations"] or not passed):
            return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
