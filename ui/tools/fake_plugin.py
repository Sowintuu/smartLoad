#!/usr/bin/env python3
"""Fake smartLoad plugin for developing the UI without X-Plane.

Covers the handshake of the plugin protocol (docs/SPEC.md, section 11)
with canned data; loading commands answer not_implemented. For real loading
use plugin/build/smartload_devhost. Uses only the standard library.

    python tools/fake_plugin.py [--port 52525]
"""

import argparse
import asyncio
import json
import logging
import time

PROTOCOL_VERSION = 1
DEFAULT_PORT = 52525
MAX_CLIENTS = 4

PLANNED_TYPES = {
    "set_loadsheet", "start", "pause", "resume", "abort", "deboard",
    "instant", "set_time_factor", "set_options", "ground",
    "ready_for_departure", "probe", "export_profile",
}

log = logging.getLogger("fake_plugin")


def message(msg_type, payload=None, msg_id=None):
    msg = {"type": msg_type}
    if msg_id is not None:
        msg["id"] = msg_id
    msg["payload"] = payload if payload is not None else {}
    return (json.dumps(msg, separators=(",", ":")) + "\n").encode()


class FakePlugin:
    def __init__(self, host="127.0.0.1", port=DEFAULT_PORT, push_hz=2.0):
        self.host = host
        self.port = port
        self.push_hz = push_hz
        self.aircraft = {
            "icao": "A319",
            "author": "Fake plugin",
            "description": "Fake A319",
            "acf_file": "fake.acf",
            "acf_path": "/fake/fake.acf",
            "adapter": "none",
            "profile": None,
            "capabilities": {},
        }
        self._server = None
        self._clients = {}  # writer -> greeted
        self._start_time = time.monotonic()
        self._push_task = None

    async def start(self):
        self._server = await asyncio.start_server(
            self._handle_client, self.host, self.port)
        self.port = self._server.sockets[0].getsockname()[1]
        self._push_task = asyncio.create_task(self._push_loop())
        log.info("Fake plugin listening on %s:%d", self.host, self.port)

    async def stop(self):
        if self._push_task is not None:
            self._push_task.cancel()
        for writer in list(self._clients):
            writer.close()
        if self._server is not None:
            self._server.close()
            await self._server.wait_closed()

    def state_payload(self):
        return {
            "state": "IDLE",
            "sim_paused": False,
            "sim_time": time.monotonic() - self._start_time,
            "clients": len(self._clients),
        }

    def welcome_payload(self):
        return {
            "plugin": "smartLoad",
            "plugin_version": "fake",
            "protocol": PROTOCOL_VERSION,
            "xplane_version": 12000,
            "xplm_version": 411,
        }

    async def _push_loop(self):
        while True:
            await asyncio.sleep(1.0 / self.push_hz)
            data = message("state", self.state_payload())
            for writer, greeted in list(self._clients.items()):
                if greeted:
                    writer.write(data)

    async def _handle_client(self, reader, writer):
        if len(self._clients) >= MAX_CLIENTS:
            writer.write(message("error", {
                "code": "too_many_clients",
                "message": "Too many clients connected"}))
            await writer.drain()
            writer.close()
            return
        self._clients[writer] = False
        log.info("Client connected")
        try:
            while True:
                line = await reader.readline()
                if not line:
                    break
                self._handle_line(writer, line.strip())
                await writer.drain()
        except (ConnectionError, asyncio.LimitOverrunError, ValueError):
            pass
        finally:
            self._clients.pop(writer, None)
            writer.close()
            log.info("Client disconnected")

    def _error(self, writer, code, text, msg_id=None):
        writer.write(message("error", {"code": code, "message": text},
                             msg_id))

    def _handle_line(self, writer, line):
        if not line:
            return
        try:
            msg = json.loads(line)
        except ValueError:
            msg = None
        if not isinstance(msg, dict):
            self._error(writer, "bad_json", "Message is not a JSON object")
            return
        msg_id = msg.get("id")
        if not isinstance(msg_id, (int, float, str)) or isinstance(
                msg_id, bool):
            msg_id = None
        msg_type = msg.get("type")
        payload = msg.get("payload")
        if not isinstance(payload, dict):
            payload = {}

        if not isinstance(msg_type, str):
            self._error(writer, "bad_message",
                        "Message needs a string 'type'", msg_id)
        elif msg_type == "hello":
            protocol = payload.get("protocol")
            if not isinstance(protocol, (int, float)):
                self._error(writer, "bad_message",
                            "hello needs a numeric 'protocol'", msg_id)
            elif protocol > PROTOCOL_VERSION:
                self._error(writer, "protocol_unsupported",
                            "Client protocol is newer than the plugin",
                            msg_id)
            else:
                self._clients[writer] = True
                writer.write(message("welcome", self.welcome_payload(),
                                     msg_id))
                writer.write(message("aircraft", self.aircraft))
                writer.write(message("state", self.state_payload()))
        elif not self._clients.get(writer):
            self._error(writer, "hello_required", "Send 'hello' first",
                        msg_id)
        elif msg_type == "get_state":
            writer.write(message("state", self.state_payload(), msg_id))
        elif msg_type == "get_aircraft":
            writer.write(message("aircraft", self.aircraft, msg_id))
        elif msg_type in PLANNED_TYPES:
            self._error(writer, "not_implemented",
                        "Not implemented in this plugin version", msg_id)
        else:
            self._error(writer, "unknown_type", "Unknown message type",
                        msg_id)


async def _run(args):
    plugin = FakePlugin(args.host, args.port)
    await plugin.start()
    try:
        await asyncio.Event().wait()
    finally:
        await plugin.stop()


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=DEFAULT_PORT)
    args = parser.parse_args()
    logging.basicConfig(level=logging.INFO,
                        format="%(asctime)s %(levelname)s %(message)s")
    try:
        asyncio.run(_run(args))
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
