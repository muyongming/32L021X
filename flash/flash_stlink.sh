#!/usr/bin/env bash
# Convenience wrapper: flash through ST-Link (SWD).
exec "$(dirname "${BASH_SOURCE[0]}")/flash.sh" stlink "$@"
