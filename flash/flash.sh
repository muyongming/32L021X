#!/usr/bin/env bash
# Flash AT32L021 through DAP-Link (CMSIS-DAP) or ST-Link using Artery OpenOCD.
#
# Usage:
#   bash flash/flash.sh daplink
#   bash flash/flash.sh stlink
#   bash flash/flash.sh daplink --erase
#   IMAGE=build/firmware.bin bash flash/flash.sh stlink
#   OPENOCD=/path/to/openocd.exe bash flash/flash.sh daplink
#   DRY_RUN=1 bash flash/flash.sh stlink     # print command only
#
# Environment:
#   OPENOCD        path/name of OpenOCD executable (auto-detected if unset)
#   OPENOCD_SPEED  SWD clock in kHz (default 1800)
#   IMAGE          firmware image (default build/firmware.elf)
#   DRY_RUN        set to 1 to print the command without flashing

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
TARGET_CFG="$SCRIPT_DIR/openocd/at32l021xx.cfg"

PROFILE=""
ERASE_ONLY=0
IMAGE="${IMAGE:-build/firmware.elf}"
SPEED="${OPENOCD_SPEED:-1800}"

usage() {
    cat <<EOF
Usage: bash flash/flash.sh <daplink|stlink> [options]

Options:
  --erase          Erase flash only (no firmware written)
  --image FILE     Firmware image (default: build/firmware.elf)
  -h, --help       Show this help

Examples:
  bash flash/flash.sh daplink
  bash flash/flash.sh stlink --image build/firmware.bin
EOF
}

find_openocd() {
    if [[ -n "${OPENOCD:-}" ]]; then
        if command -v "$OPENOCD" >/dev/null 2>&1; then
            command -v "$OPENOCD"
            return
        fi
        if [[ -f "$OPENOCD" ]]; then
            printf '%s\n' "$OPENOCD"
            return
        fi
        echo "error: OPENOCD='$OPENOCD' not found" >&2
        exit 2
    fi

    if command -v openocd >/dev/null 2>&1; then
        command -v openocd
        return
    fi
    if command -v openocd-at32 >/dev/null 2>&1; then
        command -v openocd-at32
        return
    fi

    local candidates=()
    if [[ -n "${AT32IDE_DIR:-}" ]]; then
        candidates+=("$AT32IDE_DIR/OpenOCD/bin/openocd.exe")
    fi
    candidates+=(
        /c/AT32IDE/OpenOCD/bin/openocd.exe
        /d/AT32IDE/OpenOCD/bin/openocd.exe
        "/c/Program Files/AT32IDE/OpenOCD/bin/openocd.exe"
        "/c/Program Files (x86)/AT32IDE/OpenOCD/bin/openocd.exe"
        /c/openocd/bin/openocd.exe
        /c/tools/openocd/bin/openocd.exe
        /opt/openocd/bin/openocd
    )

    local c
    for c in "${candidates[@]}"; do
        if [[ -x "$c" ]]; then
            printf '%s\n' "$c"
            return
        fi
    done

    cat >&2 <<EOF
error: OpenOCD not found.
Install an Artery OpenOCD build (AT32 IDE or ArteryTek/openocd fork) and put
it in PATH, or set OPENOCD=/path/to/openocd.exe (or AT32IDE_DIR).
Mainline OpenOCD does NOT support AT32L021 flash.
EOF
    exit 2
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        daplink|stlink)
            PROFILE="$1"
            ;;
        --erase)
            ERASE_ONLY=1
            ;;
        --image)
            if [[ $# -lt 2 ]]; then
                echo "error: --image needs a file argument" >&2
                exit 2
            fi
            IMAGE="$2"
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            echo "error: unknown argument: $1" >&2
            usage >&2
            exit 2
            ;;
    esac
    shift
done

if [[ -z "$PROFILE" ]]; then
    usage >&2
    exit 2
fi

cd "$ROOT"

if [[ "$ERASE_ONLY" -eq 0 && ! -f "$IMAGE" ]]; then
    echo "error: firmware image not found: $ROOT/$IMAGE" >&2
    echo "hint: run 'bash build.sh' first, or pass --image FILE" >&2
    exit 2
fi

if [[ ! -f "$TARGET_CFG" ]]; then
    echo "error: OpenOCD target config not found: $TARGET_CFG" >&2
    exit 2
fi

if [[ "$PROFILE" == "stlink" ]]; then
    IFACE="interface/stlink.cfg"
    TRANSPORT="hla_swd"
else
    IFACE="interface/cmsis-dap.cfg"
    TRANSPORT="swd"
fi

OC="$(find_openocd)"

args=(
    -f "$IFACE"
    -c "transport select $TRANSPORT"
    -f "$TARGET_CFG"
    -c "adapter speed $SPEED"
)

if [[ "$ERASE_ONLY" -eq 1 ]]; then
    args+=(-c "erase" -c "reset exit")
else
    case "$IMAGE" in
        *.bin|*.hex)
            args+=(-c "program \"$IMAGE\" 0x08000000 verify reset exit")
            ;;
        *)
            args+=(-c "program \"$IMAGE\" verify reset exit")
            ;;
    esac
fi

if [[ "${DRY_RUN:-0}" == "1" ]]; then
    printf 'DRY RUN: '
    printf '%q ' "$OC" "${args[@]}"
    printf '\n'
    exit 0
fi

echo "Flashing $IMAGE via $PROFILE ($TRANSPORT) with $OC"
"$OC" "${args[@]}"
