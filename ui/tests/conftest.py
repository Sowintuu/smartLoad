import asyncio
import os
import socket
import subprocess
import sys
import threading
import time
from pathlib import Path

import pytest

UI_DIR = Path(__file__).resolve().parent.parent
REPO_DIR = UI_DIR.parent
sys.path.insert(0, str(UI_DIR / "tools"))
sys.path.insert(0, str(UI_DIR))
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")


@pytest.fixture(scope="session")
def qapp():
    from PySide6.QtWidgets import QApplication

    from smartload_ui.app import use_english_numbers

    app = QApplication.instance() or QApplication([])
    use_english_numbers()
    yield app


def wait_until(condition, timeout=5.0):
    """Process Qt events until condition() is true. Returns the result."""
    from PySide6.QtCore import QCoreApplication

    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        QCoreApplication.processEvents()
        if condition():
            return True
        time.sleep(0.01)
    return condition()


class FakePluginThread:
    """Runs a FakePlugin on its own asyncio loop in a background thread."""

    def __init__(self, port=0):
        from fake_plugin import FakePlugin

        self.loop = asyncio.new_event_loop()
        self.plugin = FakePlugin(port=port)
        self.thread = threading.Thread(target=self.loop.run_forever,
                                       daemon=True)

    def start(self):
        self.thread.start()
        asyncio.run_coroutine_threadsafe(self.plugin.start(),
                                         self.loop).result(5)
        return self

    def stop(self):
        asyncio.run_coroutine_threadsafe(self.plugin.stop(),
                                         self.loop).result(5)
        self.loop.call_soon_threadsafe(self.loop.stop)
        self.thread.join(5)

    @property
    def port(self):
        return self.plugin.port


@pytest.fixture
def fake_plugin():
    server = FakePluginThread().start()
    yield server
    server.stop()


@pytest.fixture
def tmp_settings(tmp_path, monkeypatch):
    """Redirect the settings file into a temporary directory."""
    monkeypatch.setenv("XDG_CONFIG_HOME", str(tmp_path))
    monkeypatch.setenv("APPDATA", str(tmp_path))
    return tmp_path


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def find_devhost():
    candidates = [os.environ.get("SMARTLOAD_DEVHOST"),
                  REPO_DIR / "plugin" / "build" / "smartload_devhost"]
    for candidate in candidates:
        if candidate and Path(candidate).is_file():
            return Path(candidate)
    return None


class DevHost:
    """The C plugin core with a mock simulator, controlled via stdin."""

    def __init__(self, folder):
        self.port = free_port()
        self.folder = folder  # plugin folder: options, profiles, exports
        self.proc = subprocess.Popen(
            [str(find_devhost()), "--port", str(self.port),
             "--dir", str(folder)],
            stdin=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
        time.sleep(0.2)

    def command(self, line):
        """Change the simulated aircraft, e.g. "depart" or "gs 5"."""
        self.proc.stdin.write(line + "\n")
        self.proc.stdin.flush()

    def stop(self):
        self.proc.terminate()
        self.proc.wait(5)


requires_devhost = pytest.mark.skipif(
    find_devhost() is None, reason="smartload_devhost not built")


@pytest.fixture
def devhost(tmp_path):
    host = DevHost(tmp_path)
    yield host
    host.stop()
