#!/usr/bin/env bash
# Stop the local ODrive Web GUI started by start.sh.
set -euo pipefail
cd "$(dirname "$0")"

if [ ! -f .gui.pid ]; then
  echo "No .gui.pid; the GUI is not running."
  exit 0
fi

PID=$(cat .gui.pid)
if kill -0 "$PID" 2>/dev/null; then
  kill "$PID"
  echo "Stopped ODrive GUI (PID $PID)."
else
  echo "Process $PID is not running."
fi
rm -f .gui.pid
