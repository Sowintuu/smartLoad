import asyncio
import os
import sys
import threading
import time
from pathlib import Path

import pytest

UI_DIR = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(UI_DIR / "tools"))
sys.path.insert(0, str(UI_DIR))
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")


@pytest.fixture(scope="session")
def qapp():
    from PySide6.QtWidgets import QApplication

    app = QApplication.instance() or QApplication([])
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
