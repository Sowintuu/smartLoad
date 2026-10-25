# smartLoad UI

Control window for the smartLoad X-Plane 12 plugin (Python + PySide6).

```sh
cd ui
python3 -m venv .venv
. .venv/bin/activate
pip install -e ".[dev]"
smartload-ui                 # or: python -m smartload_ui
smartload-ui --port 52526    # connect to another port
pytest                       # run the tests
```

Without X-Plane, start one of these and connect the UI to it:

- `plugin/build/smartload_devhost` – the real plugin core with a mock
  simulator (see the main README for building it and its commands).
- `python tools/fake_plugin.py` – handshake-only stand-in in pure Python.

The end-to-end tests in `tests/test_simple_view.py` need the dev host; they
are skipped if `plugin/build/smartload_devhost` (or `$SMARTLOAD_DEVHOST`)
does not exist. On a minimal Linux system Qt needs `libegl1`, `libgl1`,
`libxkbcommon0`, `libfontconfig1` and `libdbus-1-3`.
