#!/usr/bin/env bash
# One-shot debug: flash -> reset -> capture USART1 (PA9/PA10) log -> startup checks.
# Requires python3 + pyserial (pip install pyserial).
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PY=python3
command -v python3 >/dev/null 2>&1 || PY=python
exec "$PY" "$ROOT/flash/debug_run.py" "$@"
