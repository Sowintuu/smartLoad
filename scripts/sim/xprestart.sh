#!/bin/sh
# Quit X-Plane (if running), start it via Steam and optionally load a flight.
#
#   scripts/sim/xprestart.sh [ACF [AIRPORT [RAMP]]]
#
# ACF is relative to the X-Plane folder, e.g.
# "Aircraft/ToLissA319_V1p11/a319.acf". Waits until port 8086 is free:
# closed Web API connections stay in TIME_WAIT for ~60 s, and an X-Plane
# started then runs without Web API and shows an alert.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
ACF=${1:-}
APT=${2:-EDDH}
RAMP=${3:-06}

running() { pgrep -f "X-Plane 12/X-Plane-x86_64$" >/dev/null; }
pause() { timeout "$1" tail -f /dev/null; }

if running; then
    "$HERE/xp.py" cmd sim/operation/quit
    i=0
    while running && [ $i -lt 60 ]; do pause 2; i=$((i + 1)); done
    if running; then
        echo "X-Plane did not quit" >&2
        exit 1
    fi
fi
i=0
while ss -tan | grep -q ':8086 ' && [ $i -lt 60 ]; do pause 2; i=$((i + 1)); done

steam steam://rungameid/2014780 >/dev/null 2>&1 &
i=0
until curl -s -m 2 http://localhost:8086/api/capabilities >/dev/null; do
    pause 3
    i=$((i + 1))
    # A Steam that was only just started may drop the first launch request.
    if [ $i -eq 30 ] && ! running; then
        steam steam://rungameid/2014780 >/dev/null 2>&1 &
    fi
    if [ $i -gt 100 ]; then
        echo "Web API did not come up" >&2
        exit 1
    fi
done
echo "X-Plane up"
[ -z "$ACF" ] && exit 0
# The API answers before the dataref and command lists are ready.
pause 10
for try in 1 2 3; do
    out=$("$HERE/xp.py" flight "$ACF" "$APT" "$RAMP" 2>&1)
    case $out in
    *success*)
        echo "flight loaded: $ACF"
        exit 0
        ;;
    *"timed out"* | *"Remote end closed"* | *"Connection reset"*)
        # X-Plane is busy loading the flight and did not answer: it loads
        # anyway. A retry would start a second flight.
        pause 30
        echo "flight loading (no reply from X-Plane): $ACF"
        exit 0
        ;;
    esac
    echo "flight load try $try failed: $out" >&2
    pause 10
done
exit 1
