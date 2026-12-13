#!/usr/bin/env bash
# Convenience wrapper: flash through DAP-Link / CMSIS-DAP (PA13=SWDIO, PA14=SWCLK).
exec "$(dirname "${BASH_SOURCE[0]}")/flash.sh" daplink "$@"
