"""Persistent user settings (JSON in the per-user config directory)."""

import dataclasses
import json
import logging
import os
import sys
from pathlib import Path

from smartload_ui.protocol import DEFAULT_PORT

log = logging.getLogger(__name__)

SETTINGS_FILE = "settings.json"


@dataclasses.dataclass
class Settings:
    host: str = "127.0.0.1"
    port: int = DEFAULT_PORT
    simbrief_id: str = ""
    units: str = "kg"
    detail_level: str = "simple"
    always_on_top: bool = False
    window_geometry: str = ""
    use_simbrief_weights: bool = True
    split_simbrief_bags: bool = True
    show_loadsheet_on_complete: bool = True
    # Close the window when the plugin stops (X-Plane quits).
    close_with_sim: bool = False
    # Last options received from the plugin, shown read-only offline.
    plugin_options: dict = dataclasses.field(default_factory=dict)


def config_dir():
    """Return the platform-specific config directory for smartLoad."""
    if sys.platform.startswith("win"):
        base = os.environ.get("APPDATA") or Path.home() / "AppData/Roaming"
    elif sys.platform == "darwin":
        base = Path.home() / "Library/Application Support"
    else:
        base = os.environ.get("XDG_CONFIG_HOME") or Path.home() / ".config"
    return Path(base) / "smartLoad"


def _settings_path(path):
    return Path(path) if path is not None else config_dir() / SETTINGS_FILE


def load(path=None):
    """Load settings; missing or invalid values fall back to defaults."""
    path = _settings_path(path)
    settings = Settings()
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except FileNotFoundError:
        return settings
    except (OSError, ValueError) as exc:
        log.warning("Cannot read %s (%s), using defaults", path, exc)
        return settings
    if not isinstance(data, dict):
        log.warning("%s does not contain an object, using defaults", path)
        return settings

    for field in dataclasses.fields(Settings):
        if field.name not in data:
            continue
        value = data[field.name]
        default = getattr(settings, field.name)
        # bool is a subclass of int, so check it explicitly.
        if type(value) is not type(default):
            log.warning("Ignoring invalid setting %s=%r", field.name, value)
            continue
        setattr(settings, field.name, value)
    if not 1 <= settings.port <= 65535:
        settings.port = DEFAULT_PORT
    return settings


def save(settings, path=None):
    """Write settings atomically. Errors are logged, not raised."""
    path = _settings_path(path)
    tmp = path.with_suffix(".tmp")
    try:
        path.parent.mkdir(parents=True, exist_ok=True)
        tmp.write_text(json.dumps(dataclasses.asdict(settings), indent=2),
                       encoding="utf-8")
        os.replace(tmp, path)
    except OSError as exc:
        log.error("Cannot write %s: %s", path, exc)
