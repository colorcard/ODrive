#!/usr/bin/env bash
# Start the local ODrive Web GUI and open it in the browser.
set -euo pipefail
cd "$(dirname "$0")"

PORT="${ODRIVE_GUI_PORT:-5001}"
URL="http://127.0.0.1:${PORT}/"
PID_FILE=".gui.pid"
LOG_FILE=".gui.log"

if [ -f "$PID_FILE" ] && kill -0 "$(cat "$PID_FILE")" 2>/dev/null; then
  echo "ODrive GUI already running: $URL"
  open "$URL" 2>/dev/null || true
  exit 0
fi

if [ ! -x "backend/.venv/bin/python" ]; then
  echo "Backend virtualenv missing; running install.sh..."
  ./install.sh
fi

if [ ! -f "frontend/dist/index.html" ]; then
  echo "Frontend build missing; building..."
  if [ -s "$HOME/.nvm/nvm.sh" ]; then
    . "$HOME/.nvm/nvm.sh"
    nvm use 22 >/dev/null 2>&1 || true
  fi
  (cd frontend && npm run build)
fi

echo "Starting ODrive GUI on $URL"
ODRIVE_GUI_PORT="$PORT" ODRIVE_GUI_NO_BROWSER=1 \
  nohup backend/.venv/bin/python backend/run_standalone.py > "$LOG_FILE" 2>&1 &
echo $! > "$PID_FILE"

for _ in $(seq 1 40); do
  if curl -fsS "$URL/api/backend/version" >/dev/null 2>&1; then
    break
  fi
  sleep 0.25
done

open "$URL" 2>/dev/null || true
echo "PID: $(cat "$PID_FILE")"
echo "Log: $LOG_FILE"
