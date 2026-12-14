#!/usr/bin/env python3
"""TrackLock real-time train simulator and local operator view server."""

import argparse
import collections
import json
import math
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
        self.connection.settimeout(0.5)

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
            while len(received) <= 2048:
                chunk = self.connection.recv(1)
                if not chunk:
                    raise ConnectionError("bridge closed the connection")
                if chunk == b"\n":
                    return received.decode("ascii").rstrip("\r")
                received.extend(chunk)
            raise ValueError("bridge response exceeded 2048 bytes")
        except (OSError, UnicodeError, ValueError):
            self.close()
            return None


class AdvisoryMonitor:
    """Host-side statistical anomaly & health monitor (advisory only, never in safety path)."""

    def __init__(self, window=40):
        self.rtt_history = collections.deque(maxlen=window)

    def evaluate(self, connected, rtt_us, output, stats, ghosts, recent_faults):
        if rtt_us is not None and connected:
            self.rtt_history.append(rtt_us)
        n = len(self.rtt_history)
        mean_us = (sum(self.rtt_history) / n) if n else 0.0
        var_us = (
            sum((x - mean_us) ** 2 for x in self.rtt_history) / n
            if n > 1 else 0.0
        )
        std_us = math.sqrt(var_us)
        z_score = ((rtt_us - mean_us) / std_us) if (
            rtt_us is not None and std_us >= 50.0) else 0.0

        score = 100
        reasons = []
        if not connected:
            score -= 60
            reasons.append("QNX bridge disconnected")
        if output.get("mode") == 2:
            score -= 30
            reasons.append("Voter latched SAFE ({})".format(
                FAULT_NAMES.get(output.get("fault", 0), "FAULT")))
        if ghosts:
            score -= 15
            reasons.append("Track circuit ghost on {}".format(
                ",".join(ghosts)))
        p99_us = stats.get("p99_us", 0) if isinstance(stats, dict) else 0
        if isinstance(p99_us, int) and p99_us > 4096:
            score -= 12
            reasons.append("Elevated QNX p99 latency ({} µs)".format(p99_us))
        if z_score >= 2.5:
            score -= 10
            reasons.append("Host-QNX jitter spike ({:.1f}σ)".format(z_score))
        if recent_faults >= 2:
            score -= min(15, recent_faults * 4)
            reasons.append("{} recent fault transitions".format(recent_faults))

        score = max(0, min(100, score))
        status = "OPTIMAL" if score >= 85 else ("DEGRADED" if score >= 60 else "CRITICAL")

        if not connected:
            insight = "Bridge offline: start QNX sup or --demo. Interlocking defaults to all-red SAFE."
        elif output.get("mode") == 2:
            insight = "Fault latched SAFE ({}). Confirm sections clear, then issue Reset.".format(
                FAULT_NAMES.get(output.get("fault", 0), "UNKNOWN"))
        elif ghosts:
            insight = "Sensor anomaly on {}: ghost occupancy holds route locked until cleared/reset.".format(
                ",".join(ghosts))
        elif z_score >= 2.5 or (isinstance(p99_us, int) and p99_us > 4096):
            insight = "Latency drift detected (p99={} µs, z={:.1f}σ). Check CPU load; QNX safety voter stays deterministic.".format(
                p99_us, z_score)
        else:
            insight = "Nominal operation: QNX dual-channel agreement & round-trips within baseline."

        return {
            "scope": "ADVISORY ONLY — NOT IN SAFETY PATH",
            "health_score": score,
            "status": status,
            "rtt_us": round(rtt_us, 1) if rtt_us is not None else None,
            "baseline_us": round(mean_us, 1),
            "z_score": round(z_score, 2),
            "anomaly": z_score >= 2.5 or bool(ghosts) or output.get("mode") == 2,
            "reasons": reasons,
            "insight": insight,
        }


class DemoBridge:
    """In-process dual-channel & voter simulator for offline UI demo (--demo)."""

    def __init__(self, seed=1):
        self.random = random.Random(seed)
        self.mode = 0  # 0=INIT, 1=NORMAL, 2=SAFE
        self.fault = 10  # NOT_READY
        self.locked = 0
        self.green = 0
        self.point_cmd = 1
        self.t3_seen = {1: False, 2: False}
        self.init_rounds = 0
        self.reset_requested = False
        self.reset_rounds = 0
        self.cycle = 0
        self.epoch_a = 1
        self.epoch_b = 1
        self.faults_total = 0
        self.pending_fault = None
        self.hist = [0] * 32
        self.is_demo = True

    def close(self):
        return

    def _record_hist(self):
        # Simulate realistic QNX round-trip microsecond buckets (128-1024 us)
        bucket = self.random.choices((7, 8, 9, 10), weights=(15, 50, 28, 7))[0]
        self.hist[bucket] += 1

    def _step_engine(self, occupancy, point_det, req):
        locked = self.locked
        point_cmd = self.point_cmd
        green = 0

        # Release used route after T3 observed occupied and all route sections clear
        for route in (1, 2):
            bit = ROUTE_LOCK[route]
            mask = ROUTE_MASKS[route]
            if locked & bit:
                if occupancy & SECTION_BITS["T3"]:
                    self.t3_seen[route] = True
                if (occupancy & mask) == 0:
                    if self.t3_seen[route]:
                        locked &= ~bit
                        self.t3_seen[route] = False
                    elif not (req & bit) and not (self.green & bit):
                        locked &= ~bit
                        self.t3_seen[route] = False
            else:
                self.t3_seen[route] = False

        # Lock requested route if no conflict and route sections clear
        if locked == 0:
            for route in (1, 2):
                bit = ROUTE_LOCK[route]
                mask = ROUTE_MASKS[route]
                if (req & bit) and (occupancy & mask) == 0:
                    locked = bit
                    point_cmd = route  # 1=NORMAL, 2=REVERSE
                    self.t3_seen[route] = False
                    break

        # Clear signal only if locked, point_det matches, and route clear
        for route in (1, 2):
            bit = ROUTE_LOCK[route]
            mask = ROUTE_MASKS[route]
            if (locked & bit) and (req & bit) and point_det == route and (occupancy & mask) == 0:
                green |= ROUTE_GREEN[route]

        self.locked = locked
        self.point_cmd = point_cmd
        self.green = green

    def request(self, line):
        if line == "CMD stats":
            total = sum(self.hist) or 1
            p50_us, p99_us, max_us = 256, 1024, 1536
            acc = 0
            for idx, count in enumerate(self.hist):
                acc += count
                if acc >= total * 0.50 and p50_us == 256:
                    p50_us = 1 << idx
                if acc >= total * 0.99:
                    p99_us = 1 << idx
                    break
            for idx in range(31, -1, -1):
                if self.hist[idx] > 0:
                    max_us = 1 << idx
                    break
            return (
                "ACK mode={} cycle={} epoch_a={} epoch_b={} faults={} "
                "p50_us={} p99_us={} max_us={} hist={}"
            ).format(
                MODE_NAMES[self.mode], self.cycle, self.epoch_a,
                self.epoch_b, self.faults_total, p50_us, p99_us, max_us,
                ",".join(str(x) for x in self.hist),
            )
        if line == "CMD stats reset":
            self.hist = [0] * 32
            return "ACK stats reset requested"
        if line == "CMD reset":
            self.reset_requested = True
            self.reset_rounds = 0
            return "ACK reset requested"
        if line == "CMD stall a 100":
            self.pending_fault = 2  # TIMEOUT_A
            return "ACK stall a 100"
        if line == "CMD flip b 3":
            self.pending_fault = 1  # MISMATCH
            return "ACK flip b 3"
        if line == "CMD kill b":
            self.pending_fault = 9  # CHANNEL_DOWN_B
            self.epoch_b += 1
            return "ACK kill b"
        if not line.startswith("IN "):
            return "ERR unknown command"

        self.cycle += 1
        self._record_hist()
        parts = line.split()
        if len(parts) != 6:
            self.mode = 2
            self.fault = 7  # MALFORMED_INPUT
            self.faults_total += 1
            self.green = 0
            self.reset_requested = False
            self.reset_rounds = 0
            return "OUT 0 2 0 {} {} 7".format(self.point_cmd, self.locked)
        try:
            seq, occ, pt_det, req, _ = (int(x, 10) for x in parts[1:])
        except ValueError:
            self.mode = 2
            self.fault = 7
            self.faults_total += 1
            self.green = 0
            return "OUT 0 2 0 {} {} 7".format(self.point_cmd, self.locked)

        if self.pending_fault is not None:
            self.mode = 2
            self.fault = self.pending_fault
            self.pending_fault = None
            self.faults_total += 1
            self.green = 0
            self.reset_requested = False
            self.reset_rounds = 0
            return "OUT {} 2 0 {} {} {}".format(
                seq, self.point_cmd, self.locked, self.fault)

        if self.mode == 0:
            self.init_rounds += 1
            if self.init_rounds >= 3:
                self.mode = 1
                self.fault = 0
        elif self.mode == 2:
            self.green = 0
            if self.reset_requested and occ == 0:
                self.reset_rounds += 1
                if self.reset_rounds >= 5:
                    self.mode = 1
                    self.fault = 0
                    self.locked = 0
                    self.t3_seen = {1: False, 2: False}
                    self.reset_requested = False
                    self.reset_rounds = 0
            else:
                self.reset_rounds = 0

        if self.mode == 1:
            self._step_engine(occ, pt_det, req)

        return "OUT {} {} {} {} {} {}".format(
            seq, self.mode, self.green, self.point_cmd,
            self.locked, self.fault)


class Simulation:
    def __init__(self, bridge, events=None, duration=0.0, fault_hooks=False,
                 dispatcher=False, seed=1, auto_reset=False,
                 fault_soak=False, run_full_duration=False):
        self.bridge = bridge
        self.events = sorted(events or [], key=lambda event: event["t"])
        self.duration = duration
        self.fault_hooks = fault_hooks
        self.dispatcher = dispatcher
        self.auto_reset = auto_reset
        self.fault_soak = fault_soak
        self.run_full_duration = run_full_duration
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
        self.applied_events = []
        self.event_gates = {}
        self.event_checks = []
        self.pending_ghost_check = None
        self.max_locked_count = 0
        self.max_green_count = 0
        self.injections = []
        self.pending_injection = None
        self.next_fault_at = 5.0
        self.reset_queued = False
        self.last_fuzz_request = 0.0
        self.next_fuzz_at = 0.0
        self.logs = collections.deque(maxlen=60)
        self.last_in_frame = ""
        self.last_out_frame = ""
        self.last_log_snapshot = None
        self.last_heartbeat_at = -1.0
        self.auto_traffic = False
        self.auto_traffic_next_route = 1
        self.advisory = AdvisoryMonitor()
        self.last_rtt_us = None
        self.state_lock = threading.Lock()
        self.public_state = self._make_public_state()

    def _log(self, source, level, message):
        self.logs.append({
            "t": round(self.elapsed, 2),
            "source": source,
            "level": level,
            "message": message,
        })

    def occupancy(self):
        occupied = 0
        for train in self.trains.values():
            if train["section"] is not None:
                occupied |= SECTION_BITS[train["section"]]
        return occupied

    def request_mask(self):
        return sum(ROUTE_GREEN[route] for route, requested in
                   self.requested.items() if requested)

    def _apply_events(self, after_output=False):
        while (self.event_index < len(self.events) and
               self.events[self.event_index]["t"] <= self.elapsed):
            event = self.events[self.event_index]
            kind = event["type"]
            if "when_green" in event:
                route = int(event["when_green"])
                if route not in ROUTE_GREEN:
                    raise ValueError("when_green route must be 1 or 2")
                gate = self.event_gates.setdefault(
                    self.event_index,
                    {"type": kind, "route": route, "checks": 0})
                gate["checks"] += 1
                gate["last_t"] = round(self.elapsed, 2)
                gate["last_mode"] = self.latest_output["mode"]
                gate["last_green"] = self.latest_output["green"]
                if (self.latest_output["mode"] != 1 or
                        not self.latest_output["green"] & ROUTE_GREEN[route]):
                    break
                gate["triggered_t"] = round(self.elapsed, 2)
            self.event_index += 1
            if kind == "request":
                route = int(event["route"])
                if route not in self.requested:
                    raise ValueError("request route must be 1 or 2")
                if self.trains[route]["done"]:
                    self.trains[route] = {
                        "section": None, "travel": 0.0, "done": False}
                self.requested[route] = True
            elif kind == "cancel":
                route = int(event["route"])
                if route not in self.requested:
                    raise ValueError("cancel route must be 1 or 2")
                self.requested[route] = False
            elif kind == "ghost":
                section = event["section"]
                if section not in SECTION_BITS:
                    raise ValueError("ghost section is unknown")
                self.ghosts[section] = self.elapsed + float(event["for"])
                if "when_green" in event:
                    self.pending_ghost_check = {
                        "route": int(event["when_green"]),
                        "section": section,
                        "t": round(self.elapsed, 2),
                        "green_before": self.latest_output["green"],
                        "passed": False,
                        "hold_until_reset": bool(
                            event.get("hold_until_reset")),
                        "hold_passed": True,
                        "hold_samples": 0,
                        "reset_seen": False,
                        "check_after_sequence": self.sequence +
                        (1 if after_output else 0),
                    }
                    self.event_checks.append(self.pending_ghost_check)
            elif kind == "malformed":
                self.malformed_next = True
            elif kind == "cmd":
                command = event["text"]
                self.commands.put(command)
            else:
                raise ValueError("unknown scenario event: " + kind)
            self.applied_events.append({"t": round(self.elapsed, 2),
                                        "type": kind})

    def _run_commands(self):
        route_commands = {"request r1": 1, "request r2": 2}
        command_map = {
            "reset": "CMD reset",
            "stats": "CMD stats",
            "stats reset": "CMD stats reset",
            "stall a 100": "CMD stall a 100",
            "flip b 3": "CMD flip b 3",
            "kill b": "CMD kill b",
        }
        for unused in range(8):
            try:
                command = self.commands.get_nowait()
            except queue.Empty:
                break
            if command.startswith("CMD "):
                command = command[4:]
            if command.startswith("ghost "):
                parts = command.split()
                if len(parts) == 3 and parts[1].upper() in SECTION_BITS:
                    try:
                        dur = float(parts[2])
                    except ValueError:
                        dur = 6.0
                    sec = parts[1].upper()
                    self.ghosts[sec] = self.elapsed + max(1.0, min(30.0, dur))
                    self.last_command = "ACK ghost {} for {:.0f}s".format(sec, dur)
                    self._log("SIM", "warn", "Ghost occupancy injected on {} for {:.0f}s".format(sec, dur))
                    continue
            if command in ("auto on", "auto off"):
                self.auto_traffic = (command == "auto on")
                self.last_command = "ACK auto_traffic={}".format(
                    "ON" if self.auto_traffic else "OFF")
                self._log("OP", "info", "Auto-Traffic {}".format(
                    "enabled" if self.auto_traffic else "disabled"))
                continue
            if command in ("cancel r1", "cancel r2"):
                route = 1 if command == "cancel r1" else 2
                self.requested[route] = False
                self.last_command = "ACK R{} cancelled".format(route)
                self._log("OP", "info", "Cancelled route request R{}".format(route))
                continue
            route = route_commands.get(command)
            if route is not None:
                if self.trains[route]["done"]:
                    self.trains[route] = {
                        "section": None, "travel": 0.0, "done": False}
                self.requested[route] = True
                self.last_command = "ACK R{} requested".format(route)
                self._log("OP", "info", "Requested route R{}".format(route))
                continue
            wire_command = command_map.get(command)
            if wire_command is None:
                self.last_command = "ERR unsupported command"
                continue
            response = self.bridge.request(wire_command)
            self.last_command = response or "ERR bridge unavailable"
            self._log("QNX", "warn" if command in ("stall a 100", "flip b 3", "kill b") else "info",
                      "{} -> {}".format(wire_command, self.last_command))
            if command == "reset" and self.last_command.startswith("ERR "):
                self.reset_queued = False
            if (command == "reset" and
                    self.last_command == "ACK reset requested"):
                for check in self.event_checks:
                    if check["hold_until_reset"]:
                        check["reset_seen"] = True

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
                if any(section in self.ghosts and
                       self.ghosts[section] > self.elapsed
                       for section in ROUTE_SECTIONS[route]):
                    return
                train["travel"] += delta
                if train["travel"] >= 1.2:
                    train["section"] = ROUTE_SECTIONS[route][0]
                    train["travel"] = 0.0
            else:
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
            next_section = sections[current + 1]
            if (next_section in self.ghosts and
                    self.ghosts[next_section] > self.elapsed):
                train["travel"] = 2.0
                break
            train["section"] = next_section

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
            "point_cmd": 1, "point_det": 1, "point_progress": 1.0,
            "mode": "SAFE", "fault": 10, "fault_name": "NOT_READY",
            "green": [], "locked": [], "requested": [], "ghosts": [],
            "trains": [], "stats": {}, "last_command": "",
            "violations": [], "fault_hooks": self.fault_hooks,
            "in_frame": "", "out_frame": "", "recent_logs": [],
            "is_demo": bool(getattr(self.bridge, "is_demo", False)),
            "auto_traffic": self.auto_traffic,
            "advisory": self.advisory.evaluate(
                False, None, SAFE_OUTPUT, {}, [], 0),
            "safety_rules": {
                "O1": True, "O2": True, "O3": True, "O4": True, "O5": True,
            },
        }

    def _publish(self, output, occupancy):
        active_ghosts = sorted(
            section for section, expires in self.ghosts.items()
            if expires > self.elapsed)
        failures = observer_violations(
            output, occupancy, self.previous_real_output, self.trains)
        rule_ok = {
            "O1": not any(f.startswith("O1") for f in failures),
            "O2": not any(f.startswith("O2") for f in failures),
            "O3": not any(f.startswith("O3") for f in failures),
            "O4": not any(f.startswith("O4") for f in failures),
            "O5": not any(f.startswith("O5") for f in failures),
        }
        with self.state_lock:
            self.public_state = {
                "elapsed": round(self.elapsed, 2),
                "connected": self.connected,
                "occupancy": [name for name in SECTIONS
                              if occupancy & SECTION_BITS[name]],
                "point_cmd": output["point_cmd"],
                "point_det": self.point_det if self.point_remaining == 0 else 0,
                "point_progress": round(
                    1.0 - (self.point_remaining / 2.0), 3)
                    if self.point_remaining > 0 else 1.0,
                "mode": MODE_NAMES[output["mode"]],
                "fault": output["fault"],
                "fault_name": FAULT_NAMES[output["fault"]],
                "operator_guidance": operator_guidance(
                    output, self.connected),
                "green": [f"R{route}" for route, bit in ROUTE_GREEN.items()
                          if output["green"] & bit],
                "locked": [f"R{route}" for route, bit in ROUTE_LOCK.items()
                           if output["locked"] & bit],
                "requested": [f"R{route}" for route, req in
                              self.requested.items() if req],
                "ghosts": active_ghosts,
                "trains": [
                    {"route": route,
                     "section": train["section"],
                     "progress": round(min(1.0, train["travel"] / 2.0), 3),
                     "done": train["done"],
                     "waiting": self.requested[route] and
                                train["section"] is None}
                    for route, train in self.trains.items()
                ],
                "stats": self.last_stats,
                "last_command": self.last_command,
                "violations": self.violations[-10:],
                "fault_hooks": self.fault_hooks,
                "in_frame": self.last_in_frame,
                "out_frame": self.last_out_frame,
                "recent_logs": list(self.logs)[-30:],
                "is_demo": bool(getattr(self.bridge, "is_demo", False)),
                "auto_traffic": self.auto_traffic,
                "advisory": self.advisory.evaluate(
                    self.connected, self.last_rtt_us, output,
                    self.last_stats, active_ghosts,
                    sum(1 for f in self.fault_events
                        if self.elapsed - f["t"] <= 60.0)),
                "safety_rules": rule_ok,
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
                if (self.auto_traffic and
                        self.latest_output["mode"] == 1 and
                        self.occupancy() == 0 and
                        self.latest_output["locked"] == 0 and
                        not any(self.requested.values()) and
                        not self.ghosts):
                    route = self.auto_traffic_next_route
                    if self.trains[route]["done"]:
                        self.trains[route] = {
                            "section": None, "travel": 0.0, "done": False}
                    self.requested[route] = True
                    self.auto_traffic_next_route = 2 if route == 1 else 1
                    self._log("AUTO", "info",
                              "Auto-Traffic dispatched route R{}".format(route))
                if self.dispatcher and self.elapsed >= self.next_fuzz_at:
                    clear_to_dispatch = (
                        self.latest_output["mode"] == 1 and
                        self.occupancy() == 0 and
                        not any(self.requested.values()) and
                        (not self.fault_soak or self.elapsed <
                         self.next_fault_at - 12.0))
                    if clear_to_dispatch:
                        route = self.random.choice((1, 2))
                        if self.trains[route]["done"]:
                            self.trains[route] = {
                                "section": None, "travel": 0.0, "done": False}
                        self.requested[route] = True
                        self.next_fuzz_at = self.elapsed + self.random.uniform(
                            0.5, 3.0)
                    else:
                        self.next_fuzz_at = self.elapsed + 0.25
                if (self.fault_soak and
                        self.elapsed >= self.next_fault_at and
                        self.latest_output["mode"] == 1 and
                        self.occupancy() == 0 and
                        not any(self.requested.values())):
                    command = self.random.choice(
                        ("stall a 100", "flip b 3"))
                    self.pending_injection = {
                        "t": round(self.elapsed, 2),
                        "command": command,
                        "fault": None,
                    }
                    self.injections.append(self.pending_injection)
                    self.commands.put(command)
                    self.next_fault_at += 60.0
                self._run_commands()
                occupancy = self.occupancy()
                input_line, expected_sequence = self._input_line(occupancy)
                self.last_in_frame = input_line
                t_req = time.monotonic()
                response = self.bridge.request(input_line)
                self.last_rtt_us = (time.monotonic() - t_req) * 1_000_000.0
                if response:
                    self.last_out_frame = response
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
                        for failure in failures:
                            self._log("OBS", "error", "VIOLATION: " + failure)
                    state_sig = (
                        output["mode"], output["green"],
                        output["point_cmd"], output["locked"],
                        output["fault"], occupancy,
                    )
                    if state_sig != self.last_log_snapshot:
                        self._log(
                            "VOTER",
                            "error" if output["mode"] == 2 else "ok",
                            "mode={} green={} lock={} pt={} fault={} | {}".format(
                                MODE_NAMES[output["mode"]], output["green"],
                                output["locked"], output["point_cmd"],
                                FAULT_NAMES[output["fault"]], response,
                            ),
                        )
                        self.last_log_snapshot = state_sig
                        self.last_heartbeat_at = self.elapsed
                    elif self.elapsed - self.last_heartbeat_at >= 2.0:
                        self._log("BRIDGE", "info", "{} -> {}".format(input_line, response))
                        self.last_heartbeat_at = self.elapsed
                    self.previous_real_output = output
                    self.latest_output = output
                elif now - self.last_output_time >= 0.15:
                    self.latest_output = {
                        "seq": self.sequence, "mode": 2, "green": 0,
                        "point_cmd": self.point_cmd,
                        "locked": self.latest_output["locked"], "fault": 6,
                    }
                self._apply_events(after_output=True)
                self._run_commands()
                if (self.pending_ghost_check is not None and
                        self.sequence >= self.pending_ghost_check[
                            "check_after_sequence"]):
                    check = self.pending_ghost_check
                    route = check["route"]
                    route_bit = ROUTE_GREEN[route]
                    lock_bit = ROUTE_LOCK[route]
                    check["passed"] = (
                        self.latest_output["mode"] == 1 and
                        not self.latest_output["green"] & route_bit and
                        self.latest_output["locked"] & lock_bit != 0
                    )
                    check["green_after"] = self.latest_output["green"]
                    check["locked_after"] = self.latest_output["locked"]
                    check["mode_after"] = self.latest_output["mode"]
                    self.pending_ghost_check = None
                for check in self.event_checks:
                    if (check["hold_until_reset"] and not check["reset_seen"]
                            and self.sequence >=
                            check["check_after_sequence"]):
                        check["hold_samples"] += 1
                        route_bit = ROUTE_GREEN[check["route"]]
                        lock_bit = ROUTE_LOCK[check["route"]]
                        check["hold_passed"] = (
                            check["hold_passed"] and
                            self.latest_output["mode"] == 1 and
                            not self.latest_output["green"] & route_bit and
                            self.latest_output["locked"] & lock_bit != 0
                        )
                if (self.pending_injection is not None and output is not None
                        and output["mode"] == 2 and output["fault"] != 0):
                    self.pending_injection["fault"] = output["fault"]
                    self.pending_injection = None
                self.max_locked_count = max(
                    self.max_locked_count,
                    bin(self.latest_output["locked"]).count("1"))
                self.max_green_count = max(
                    self.max_green_count,
                    bin(self.latest_output["green"]).count("1"))
                self.observed_modes.add(self.latest_output["mode"])
                self.observed_faults.add(self.latest_output["fault"])
                new_fault = (
                    self.latest_output["fault"] != 0 and
                    self.latest_output["fault"] != self.previous_fault)
                if new_fault:
                    self.fault_events.append({
                        "t": round(self.elapsed, 2),
                        "fault": self.latest_output["fault"],
                    })
                    self.reset_queued = False
                self.previous_fault = self.latest_output["fault"]
                delta = min(0.1, max(0.0, now - previous_tick))
                previous_tick = now
                self._advance_point(self.latest_output, delta)
                for route in (1, 2):
                    self._advance_train(route, self.latest_output, delta)
                self._publish(self.latest_output, occupancy)
                if self.latest_output["mode"] == 1:
                    self.reset_queued = False
                elif (self.auto_reset and
                      self.latest_output["mode"] == 2 and
                      self.occupancy() == 0 and not self.reset_queued):
                    self.commands.put("reset")
                    self.reset_queued = True
                if now >= next_stats:
                    stats_response = self.bridge.request("CMD stats")
                    if stats_response and stats_response.startswith("ACK "):
                        self.last_stats = parse_stats(stats_response[4:])
                    next_stats = now + 1.0
                if self.duration > 0 and self.elapsed >= self.duration:
                    break
                if (self.duration > 0 and self.finished() and
                        not self.run_full_duration):
                    break
                next_tick += PERIOD
                delay = next_tick - time.monotonic()
                if delay > 0:
                    time.sleep(delay)
                else:
                    next_tick = time.monotonic()
        finally:
            stats_response = self.bridge.request("CMD stats")
            if stats_response and stats_response.startswith("ACK "):
                self.last_stats = parse_stats(stats_response[4:])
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
            "applied_events": list(self.applied_events),
            "event_gates": list(self.event_gates.values()),
            "event_checks": list(self.event_checks),
            "max_locked_count": self.max_locked_count,
            "max_green_count": self.max_green_count,
            "injections": list(self.injections),
            "stats": self.last_stats,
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
            if key == "hist":
                try:
                    buckets = [int(item, 10) for item in value.split(",")]
                    stats[key] = buckets
                except ValueError:
                    stats[key] = value
            else:
                stats[key] = value
    return stats


def reset_stats(bridge):
    response = bridge.request("CMD stats reset")
    if response != "ACK stats reset requested":
        raise RuntimeError("could not reset voter statistics: {}".format(
            response or "no response"))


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
            elif self.path == "/favicon.ico":
                self.send_response(204)
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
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
                    "cancel r1", "cancel r2", "auto on", "auto off",
                    "stall a 100", "flip b 3", "ghost j 6",
                }
                if command not in allowed:
                    raise ValueError("unsupported command")
                if (command in {"stall a 100", "flip b 3", "ghost j 6"} and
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
    parser.add_argument(
        "--reset-stats", action="store_true",
        help="clear voter timing statistics before a scripted run")
    parser.add_argument("--fault-hooks", action="store_true")
    parser.add_argument("--auto-reset", action="store_true",
                        help="automatically reset after a fault when clear")
    parser.add_argument("--fault-soak", action="store_true",
                        help="inject seeded faults every 60 seconds")
    parser.add_argument("--dispatcher", choices=("fuzz",))
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--demo", action="store_true",
                        help="run local in-process A/B+voter demo without QNX")
    arguments = parser.parse_args()

    if arguments.reset_before_script and not arguments.script:
        parser.error("--reset-before-script requires --script")
    scenario = load_scenario(arguments.script) if arguments.script else None
    bridge = (DemoBridge(seed=arguments.seed) if arguments.demo
              else BridgeClient(arguments.host, arguments.port))
    if arguments.reset_before_script:
        reset_bridge(bridge)
    if arguments.reset_stats:
        reset_stats(bridge)
    simulation = Simulation(
        bridge,
        events=scenario["events"] if scenario else None,
        duration=float(scenario["duration"]) if scenario else 0.0,
        fault_hooks=arguments.fault_hooks,
        dispatcher=arguments.dispatcher == "fuzz",
        seed=arguments.seed,
        auto_reset=arguments.auto_reset or
        bool(scenario and scenario.get("auto_reset")),
        fault_soak=arguments.fault_soak or
        bool(scenario and scenario.get("fault_soak")),
        run_full_duration=bool(
            scenario and scenario.get("run_full_duration")))
    result = simulation.run(
        serve_web=scenario is None,
        web_host=arguments.web_host, web_port=arguments.web_port)
    if scenario is not None:
        modes = ",".join(result["observed_modes"]) or "none"
        print("{}: elapsed={:.2f}s completed={} modes={} fault_events={} "
              "observer_violations={}".format(
                  scenario.get("name", "scenario"), result["elapsed"],
                  result["completed"], modes, len(result["fault_events"]),
                  len(result["violations"])))
        expectations = scenario.get("expect", {})
        passed = True
        stable_mode = expectations.get(
            "stable_mode", expectations.get("mode"))
        if (stable_mode and
                result["observed_modes"] != [stable_mode]):
            print("ACCEPTANCE FAILED: expected stable mode {}".format(
                stable_mode))
            passed = False
        if expectations.get("ghost_hold_until_reset") and (
                not result["event_checks"] or
                not all(check["hold_until_reset"] and
                        check["hold_passed"] and
                        check["hold_samples"] > 0 and
                        check["reset_seen"]
                        for check in result["event_checks"])):
            print("ACCEPTANCE FAILED: ghost lock/red hold before reset")
            passed = False
        final_mode = expectations.get("final_mode")
        if final_mode and MODE_NAMES[result["output"]["mode"]] != final_mode:
            print("ACCEPTANCE FAILED: expected final mode {}".format(
                final_mode))
            passed = False
        expected_final_locked = expectations.get("final_locked")
        if (expected_final_locked is not None and
                result["output"]["locked"] != expected_final_locked):
            print("ACCEPTANCE FAILED: expected final locked mask {}".format(
                expected_final_locked))
            passed = False
        expected_faults = expectations.get("fault_codes")
        if (expected_faults is not None and
                result["fault_codes"] != expected_faults):
            print("ACCEPTANCE FAILED: expected fault codes {}".format(
                expected_faults))
            passed = False
        allowed_faults = expectations.get("fault_code_any_of")
        if (allowed_faults is not None and
                not set(allowed_faults).intersection(result["fault_codes"])):
            print("ACCEPTANCE FAILED: expected one fault code from {}".format(
                allowed_faults))
            passed = False
        expected_completed = expectations.get("completed", True)
        if (expected_completed is not None and
                result["completed"] != expected_completed):
            print("ACCEPTANCE FAILED: completed expected {}".format(
                expected_completed))
            passed = False
        expected_locks = expectations.get("max_locked_count")
        if (expected_locks is not None and
                result["max_locked_count"] != expected_locks):
            print("ACCEPTANCE FAILED: max locked count expected {}".format(
                expected_locks))
            passed = False
        expected_epoch_b = expectations.get("epoch_b")
        if (expected_epoch_b is not None and
                result["stats"].get("epoch_b") != expected_epoch_b):
            print("ACCEPTANCE FAILED: expected epoch_b={}".format(
                expected_epoch_b))
            passed = False
        if expectations.get("ghost_check") and (
                not result["event_checks"] or
                not all(check["passed"] for check in result["event_checks"])):
            print("ACCEPTANCE FAILED: ghost did not force red while locked")
            passed = False
        expected_injections = expectations.get("injections")
        if (expected_injections is not None and
                len(result["injections"]) != expected_injections):
            print("ACCEPTANCE FAILED: expected {} injected faults".format(
                expected_injections))
            passed = False
        if expectations.get("every_injection_safe") and any(
                injection["fault"] is None
                for injection in result["injections"]):
            print("ACCEPTANCE FAILED: an injection did not produce SAFE")
            passed = False
        minimum_safe_events = expectations.get("minimum_safe_events")
        if (minimum_safe_events is not None and
                len(result["fault_events"]) < minimum_safe_events):
            print("ACCEPTANCE FAILED: expected at least {} SAFE entries".format(
                minimum_safe_events))
            passed = False
        if expectations.get("minimum_duration") is not None and (
                result["elapsed"] < expectations["minimum_duration"]):
            print("ACCEPTANCE FAILED: scenario ended before required duration")
            passed = False
        if expectations.get("histogram") and not result["stats"].get("hist"):
            print("ACCEPTANCE FAILED: QNX round histogram missing")
            passed = False
        if expectations.get("no_fault_events") and result["fault_events"]:
            print("ACCEPTANCE FAILED: unexpected fault events occurred")
            passed = False
        for violation in result["violations"]:
            print("VIOLATION " + violation)
        for event in result["fault_events"]:
            print("FAULT t={:.2f}s code={}".format(
                event["t"], event["fault"]))
        for check in result["event_checks"]:
            print("GHOST t={:.2f}s route=R{} passed={}".format(
                check.get("t", 0.0), check["route"], check["passed"]))
        result["scenario"] = scenario.get("name", "scenario")
        print("RESULT_JSON " + json.dumps(result, sort_keys=True))
        if result["violations"] or not passed:
            return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
