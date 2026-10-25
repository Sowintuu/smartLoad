# Aircraft profiles

JSON files describing aircraft for smartLoad: limits, cabin zones, holds,
tank names and fuelling sequence, adapter settings. Format and matching:
docs/SPEC.md, section 10. Installed to
`Resources/plugins/smartLoad/profiles/`; a `smartLoad.json` in an aircraft
folder takes precedence.

| File | Aircraft | Status |
|---|---|---|
| `toliss_a319.json` | ToLiss A319 (V1.11) | untested |
| `toliss_a346.json` | ToLiss A340-600 (V1.5), regular and HGW variant | untested |

Values are taken from the ToLiss manuals (see `source` in each file). The
status becomes "tested" once a full turnaround worked in the sim.
