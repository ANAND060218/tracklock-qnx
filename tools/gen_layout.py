#!/usr/bin/env python3
import argparse
import json
import re
import sys
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "layout" / "junction.json"
OUTPUT = ROOT / "engine" / "layout_gen.h"
POINTS = {"NORMAL": 1, "REVERSE": 2}


def load_layout():
    data = json.loads(SOURCE.read_text(encoding="utf-8"))
    sections = data["sections"]
    routes = data["routes"]
    last_section = data["last_section"]
    if not isinstance(sections, list) or not sections or len(set(sections)) != len(sections):
        raise ValueError("sections must be a non-empty list of unique names")
    if any(not re.fullmatch(r"[A-Z][A-Z0-9_]*", name) for name in sections):
        raise ValueError("section names must be uppercase C identifiers")
    if len(sections) > 8 or last_section not in sections:
        raise ValueError("sections must fit in one byte and include last_section")
    if not isinstance(routes, list) or len(routes) != 2:
        raise ValueError("exactly two routes are required")

    route_ids = [route["id"] for route in routes]
    if route_ids != ["R1", "R2"]:
        raise ValueError("routes must be ordered R1, R2")
    masks = []
    required = []
    for route in routes:
        route_sections = route["sections"]
        point = route["required_point"]
        if not route_sections or len(set(route_sections)) != len(route_sections):
            raise ValueError(f"{route['id']} sections must be unique and non-empty")
        if any(section not in sections for section in route_sections):
            raise ValueError(f"{route['id']} references an unknown section")
        if point not in POINTS:
            raise ValueError(f"{route['id']} has an unknown required point")
        mask = sum(1 << sections.index(section) for section in route_sections)
        if not mask & (1 << sections.index(last_section)):
            raise ValueError(f"{route['id']} must include last_section")
        masks.append(mask)
        required.append(POINTS[point])

    if not (masks[0] & masks[1]):
        raise ValueError("the two routes must conflict")
    if routes[0]["signal"] == routes[1]["signal"]:
        raise ValueError("routes must use distinct signals")
    return sections, last_section, masks, required


def render_header():
    sections, last_section, masks, required = load_layout()
    lines = [
        "#ifndef TRACKLOCK_LAYOUT_GEN_H",
        "#define TRACKLOCK_LAYOUT_GEN_H",
        "",
        "#include <stdint.h>",
        "",
        f"#define SECTION_COUNT {len(sections)}u",
        f"#define ROUTE_COUNT {len(masks)}u",
        f"#define MASK {{ UINT8_C(0x{masks[0]:02X}), UINT8_C(0x{masks[1]:02X}) }}",
        f"#define LAST UINT8_C(0x{1 << sections.index(last_section):02X})",
        f"#define REQUIRED {{ UINT8_C({required[0]}), UINT8_C({required[1]}) }}",
        "#define LOCK_R1 UINT8_C(0x01)",
        "#define LOCK_R2 UINT8_C(0x02)",
        "#define GREEN_R1 UINT8_C(0x01)",
        "#define GREEN_R2 UINT8_C(0x02)",
        "#define REQ_R1 UINT8_C(0x01)",
        "#define REQ_R2 UINT8_C(0x02)",
        "",
        "#endif",
        "",
    ]
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    try:
        rendered = render_header()
        if args.check:
            if not OUTPUT.exists() or OUTPUT.read_text(encoding="utf-8") != rendered:
                print(f"{OUTPUT.relative_to(ROOT)} is stale; run tools/gen_layout.py", file=sys.stderr)
                return 1
            print("layout header: current")
            return 0
        OUTPUT.parent.mkdir(parents=True, exist_ok=True)
        OUTPUT.write_text(rendered, encoding="utf-8", newline="\n")
        print(f"generated {OUTPUT.relative_to(ROOT)}")
        return 0
    except (KeyError, TypeError, ValueError, json.JSONDecodeError) as error:
        print(f"invalid layout: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
