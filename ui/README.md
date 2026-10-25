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

- `python tools/fake_plugin.py` – protocol simulator in pure Python.
- `plugin/build/smartload_devhost` – the real plugin core with a mock
  simulator (see the main README for building it).
