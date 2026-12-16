#!/usr/bin/env python3
"""Prints a pad script route of tools/pad_routes.txt for MKSM_PAD_SCRIPT, its includes expanded.

    python tools/pad_route.py tutorial_band
    python tools/pad_route.py continue 50:r2 54:triangle   # more presses after the route's
    python tools/pad_route.py new_game --delay 3            # every press 3 s later (a late title)
    python tools/pad_route.py --list
"""
import argparse
import os
import re
import sys

ROUTES_FILE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "pad_routes.txt")
PRESS = re.compile(r"^(\d+(?:\.\d+)?):([a-z0-9]+)((?::\d+(?:\.\d+)?)?(?:@2)?)$")


def load_routes(path=ROUTES_FILE):
    """name -> (presses text, description)"""
    routes = {}
    with open(path, encoding="utf-8") as f:
        for number, line in enumerate(f, 1):
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            body, _, description = line.partition("#")
            name, eq, presses = body.partition("=")
            name, presses = name.strip(), presses.strip()
            if not eq or not name or not presses:
                raise ValueError(f"{path}:{number}: expected 'name = presses'")
            if name in routes:
                raise ValueError(f"{path}:{number}: route {name} given twice")
            routes[name] = (presses, description.strip())
    return routes


def expand(routes, name, seen=()):
    """The route's presses, in order, as strings"""
    if name not in routes:
        raise KeyError(f"no route named {name}")
    if name in seen:
        raise ValueError(f"route {name} includes itself")
    out = []
    for item in routes[name][0].split(","):
        item = item.strip()
        if item.startswith("@"):
            out.extend(expand(routes, item[1:], seen + (name,)))
        elif PRESS.match(item):
            out.append(item)
        else:
            raise ValueError(f"route {name}: bad press '{item}'")
    return out


def build(presses, delay=0.0):
    """Checks the order and moves every press by delay seconds; the script text"""
    out, last = [], -1.0
    for item in presses:
        m = PRESS.match(item)
        if not m:
            raise ValueError(f"bad press '{item}'")
        time = float(m.group(1)) + delay
        if time < last:
            raise ValueError(f"press '{item}' comes before the one ahead of it")
        last = time
        out.append(f"{time:g}:{m.group(2)}{m.group(3)}")
    return ",".join(out)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("route", nargs="?")
    parser.add_argument("presses", nargs="*", help="more presses, after the route's")
    parser.add_argument("--delay", type=float, default=0.0, help="seconds added to every press")
    parser.add_argument("--list", action="store_true", help="list the routes")
    args = parser.parse_args(argv)
    routes = load_routes()
    if args.list or not args.route:
        for name, (_, description) in routes.items():
            print(f"{name:18} {description}")
        return 0
    try:
        print(build(expand(routes, args.route) + args.presses, args.delay))
    except (KeyError, ValueError) as error:
        print(f"pad_route: {error.args[0]}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
