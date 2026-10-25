#!/usr/bin/env python3
"""Small client for the X-Plane 12 Web API (localhost:8086, v3).

  xp.py get NAME...            print datarefs
  xp.py set NAME VALUE [IDX]   write a dataref (VALUE as JSON)
  xp.py cmd NAME [DURATION]    run a command
  xp.py find TEXT              list datarefs whose name contains TEXT
  xp.py flight ACF [APT RAMP]  start a flight, engines off
                               (ACF relative to X-Plane, e.g.
                               "Aircraft/ToLissA319_V1p11/a319.acf")
"""
import json
import sys
import urllib.parse
import urllib.request

BASE = "http://localhost:8086/api/v3"


def call(method, path, body=None, timeout=10):
    data = json.dumps(body).encode() if body is not None else None
    req = urllib.request.Request(BASE + path, data=data, method=method,
                                 headers={"Content-Type": "application/json"})
    with urllib.request.urlopen(req, timeout=timeout) as reply:
        text = reply.read()
    return json.loads(text) if text else None


def ident(kind, name):
    query = urllib.parse.urlencode({"filter[name]": name})
    found = call("GET", f"/{kind}?{query}")["data"]
    if not found:
        raise SystemExit(f"not found: {name}")
    return found[0]["id"]


def main(argv):
    if not argv:
        raise SystemExit(__doc__)
    op = argv[0]
    if op == "get":
        for name in argv[1:]:
            value = call("GET", f"/datarefs/{ident('datarefs', name)}/value")
            print(name, "=", json.dumps(value["data"]))
    elif op == "set":
        path = f"/datarefs/{ident('datarefs', argv[1])}/value"
        if len(argv) > 3:
            path += f"?index={argv[3]}"
        call("PATCH", path, {"data": json.loads(argv[2])})
    elif op == "cmd":
        duration = float(argv[2]) if len(argv) > 2 else 0.0
        call("POST", f"/command/{ident('commands', argv[1])}/activate",
             {"duration": duration})
    elif op == "find":
        for ref in call("GET", "/datarefs")["data"]:
            if argv[1].lower() in ref["name"].lower():
                print(ref["name"], ref["value_type"],
                      "w" if ref["is_writable"] else "r")
    elif op == "flight":
        airport = argv[2] if len(argv) > 2 else "EDDH"
        ramp = argv[3] if len(argv) > 3 else "06"
        print(call("POST", "/flight", {"data": {
            "aircraft": {"path": argv[1]},
            "ramp_start": {"airport_id": airport, "ramp": ramp},
            "engine_status": {"all_engines": {"running": False}}}},
            timeout=300))
    else:
        raise SystemExit(__doc__)


if __name__ == "__main__":
    main(sys.argv[1:])
