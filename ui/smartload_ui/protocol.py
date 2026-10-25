"""Encoding and framing of smartLoad plugin messages.

Messages are JSON objects, one per line (see docs/SPEC.md, section 11).
This module has no Qt dependency so it can be tested on its own.
"""

import json
import logging

PROTOCOL_VERSION = 1
DEFAULT_PORT = 52525
MAX_LINE = 65536

log = logging.getLogger(__name__)


def encode(msg_type, payload=None, msg_id=None):
    """Return one message as UTF-8 bytes, including the newline."""
    msg = {"type": msg_type}
    if msg_id is not None:
        msg["id"] = msg_id
    msg["payload"] = payload if payload is not None else {}
    text = json.dumps(msg, separators=(",", ":"), ensure_ascii=False)
    return (text + "\n").encode("utf-8")


class LineDecoder:
    """Splits a byte stream into messages.

    Invalid lines (no JSON object, too long) are dropped and counted in
    ``bad_lines``.
    """

    def __init__(self, max_line=MAX_LINE):
        self.max_line = max_line
        self.bad_lines = 0
        self._buffer = bytearray()
        self._discarding = False

    def reset(self):
        """Forget buffered data, e.g. after a reconnect."""
        self._buffer.clear()
        self._discarding = False

    def feed(self, data):
        """Add received bytes and return the complete messages (dicts)."""
        messages = []
        self._buffer.extend(data)
        while True:
            newline = self._buffer.find(b"\n")
            if newline < 0:
                if len(self._buffer) > self.max_line:
                    # Skip the rest of this overlong line.
                    self._buffer.clear()
                    if not self._discarding:
                        self._discarding = True
                        self._reject("line too long")
                break
            line = bytes(self._buffer[:newline])
            del self._buffer[:newline + 1]
            if self._discarding:
                self._discarding = False
                continue
            message = self._parse(line.rstrip(b"\r"))
            if message is not None:
                messages.append(message)
        return messages

    def _parse(self, line):
        if not line:
            return None
        if len(line) > self.max_line:
            self._reject("line too long")
            return None
        try:
            message = json.loads(line.decode("utf-8"))
        except (UnicodeDecodeError, json.JSONDecodeError) as exc:
            self._reject(f"invalid JSON ({exc})")
            return None
        if not isinstance(message, dict) or not isinstance(
                message.get("type"), str):
            self._reject("not a message object")
            return None
        if not isinstance(message.get("payload"), dict):
            message["payload"] = {}
        return message

    def _reject(self, reason):
        self.bad_lines += 1
        log.warning("Dropped message from plugin: %s", reason)
