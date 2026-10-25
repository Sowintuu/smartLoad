import json

from smartload_ui import settings as settings_mod
from smartload_ui.protocol import DEFAULT_PORT


def test_defaults_when_missing(tmp_settings):
    assert settings_mod.load() == settings_mod.Settings()


def test_roundtrip(tmp_settings):
    s = settings_mod.Settings(host="10.0.0.2", port=50000,
                              simbrief_id="123456", always_on_top=True)
    settings_mod.save(s)
    assert (tmp_settings / "smartLoad" / "settings.json").exists()
    assert settings_mod.load() == s


def test_invalid_values_fall_back(tmp_path):
    path = tmp_path / "settings.json"
    path.write_text(json.dumps({"port": "abc", "always_on_top": 1,
                                "host": "h", "unknown": 3}))
    s = settings_mod.load(path)
    assert s.port == DEFAULT_PORT
    assert s.always_on_top is False
    assert s.host == "h"


def test_port_out_of_range(tmp_path):
    path = tmp_path / "settings.json"
    path.write_text(json.dumps({"port": 70000}))
    assert settings_mod.load(path).port == DEFAULT_PORT


def test_corrupt_file(tmp_path):
    path = tmp_path / "settings.json"
    path.write_text("{broken")
    assert settings_mod.load(path) == settings_mod.Settings()
    path.write_text("[1]")
    assert settings_mod.load(path) == settings_mod.Settings()
