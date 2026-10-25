#!/usr/bin/env python3
"""Talk to the smartLoad plugin (port 52525) from the command line.

  sl.py SECONDS INTERVAL [REQUEST_JSON...]

Sends each request (an "id" is added; {"type":"start"} etc.), prints the
replies and events, then prints a state line every INTERVAL seconds for
SECONDS seconds: state, pax, cargo, fuel, operations, doors, CG.
"""
import json
import socket
import sys
import time


def main(argv):
    if len(argv) < 2:
        raise SystemExit(__doc__)
    sock = socket.create_connection(("127.0.0.1", 52525), timeout=10)
    stream = sock.makefile("rw")

    def send(obj):
        stream.write(json.dumps(obj) + "\n")
        stream.flush()

    def until(pred):
        while True:
            msg = json.loads(stream.readline())
            if msg.get("type") == "event":
                p = msg["payload"]
                print(time.strftime("%H:%M:%S"), "EVENT", p.get("code"),
                      p.get("message"), flush=True)
            if pred(msg):
                return msg

    send({"type": "hello", "payload": {"client": "sl.py", "version": "0",
                                       "protocol": 1}})
    until(lambda m: m.get("type") == "state")
    for i, text in enumerate(argv[2:], start=1):
        req = json.loads(text)
        req["id"] = i
        send(req)
        reply = until(lambda m, n=i: m.get("id") == n)
        print("->", req["type"], "<-", reply["type"],
              json.dumps(reply.get("payload"))[:300], flush=True)

    end = time.time() + float(argv[0])
    while time.time() < end:
        send({"type": "get_state", "id": "s"})
        p = until(lambda m: m.get("id") == "s")["payload"]
        c = p["current"]
        ops = " ".join(
            f"{k}:{v['status'][:4]}"
            + (f"!{v['blocked']}" if v["blocked"] else "")
            for k, v in p["ops"].items())
        doors = " ".join(f"{d['name']}={d['open']}{'*' if d['wanted'] else ''}"
                         for d in p.get("doors", []))
        print(time.strftime("%H:%M:%S"), p["state"], "pax", c["pax"],
              "cargo", round(c["cargo_kg"]), "fuel", round(c["fuel_kg"]),
              "|", ops, "|", doors, "| cg", p.get("cg_mac_pct"), flush=True)
        time.sleep(float(argv[1]))


if __name__ == "__main__":
    main(sys.argv[1:])
