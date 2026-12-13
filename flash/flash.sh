#!/usr/bin/env bash
# Flash AT32L021 through DAP-Link (CMSIS-DAP) or ST-Link using the bundled
# Artery-enabled OpenOCD, then start the application from the flash vector
# table.  A plain `reset exit` leaves this chip in its ROM bootloader and the
# debug console stays silent, so we load MSP/PC from 0x08000000 and resume.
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
#   OPENOCD              path/name of OpenOCD executable (highest priority)
#   OPENOCD_NO_DOWNLOAD  1 = never download, only look locally
#   OPENOCD_URL          override the download URL (mirror / intranet)
#   OPENOCD_SPEED        SWD clock in kHz (default 400)
#   IMAGE                firmware image (default build/firmware.elf)
#   DRY_RUN              set to 1 to print the command without flashing
#   FLASH_COLOR          auto (default) | always | never
#                        auto = colours only on a real terminal and when NO_COLOR
#                        is unset; --color / --no-color override it per run
#
# OpenOCD lookup order: $OPENOCD -> bundled tools/artery-openocd -> PATH ->
# usual install dirs -> auto-download into tools/artery-openocd (via
# flash/get_openocd.py, skipped when OPENOCD_NO_DOWNLOAD/OPENOCD_OFFLINE is 1).

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
BUNDLE="$ROOT/tools/artery-openocd"
BUNDLED_SCRIPTS="$BUNDLE/scripts"
UNIFIED_CFG="$SCRIPT_DIR/at32l021.cfg"   # the only OpenOCD config

# The bundled package may be extracted under any platform directory name, so
# probe the usual layouts instead of assuming the Windows one.
BUNDLED_CANDIDATES=(
    "$BUNDLE/bin-windows_amd64/openocd.exe"
    "$BUNDLE/bin-windows_x86/openocd.exe"
    "$BUNDLE/bin-linux_x86_64/openocd"
    "$BUNDLE/bin-linux_aarch64/openocd"
    "$BUNDLE/bin-linux_armv7l/openocd"
    "$BUNDLE/bin-darwin_x86_64/openocd"
    "$BUNDLE/bin-darwin_arm64/openocd"
    "$BUNDLE/bin-macos_x86_64/openocd"
    "$BUNDLE/bin-macos_arm64/openocd"
    "$BUNDLE/bin/openocd"
    "$BUNDLE/bin/openocd.exe"
)

PROFILE=""
ERASE_ONLY=0
IMAGE="${IMAGE:-build/firmware.elf}"
SPEED="${OPENOCD_SPEED:-400}"

# ---- terminal colour -------------------------------------------------------
# Three modes, like most CLI tools:
#   auto   colours only when stdout/stderr are terminals, TERM is not dumb and
#          NO_COLOR is unset (https://no-color.org)
#   always force on -- needed in CI logs that lose the TTY bit, or in a Windows
#          console that has VT processing enabled
#   never  plain text
# Switch per run with --color / --no-color, or globally with FLASH_COLOR=...
COLOR_MODE="${FLASH_COLOR:-auto}"
for _arg in "$@"; do
    case "$_arg" in
        --color)    COLOR_MODE=always ;;
        --no-color) COLOR_MODE=never ;;
    esac
done
case "$COLOR_MODE" in
    always) COLOR_ON=1 ;;
    never)  COLOR_ON=0 ;;
    *)
        if [[ -t 1 && -t 2 && -z "${NO_COLOR:-}" && "${TERM:-}" != "dumb" ]]; then
            COLOR_ON=1
        else
            COLOR_ON=0
        fi
        ;;
esac
if [[ "$COLOR_ON" -eq 1 ]]; then
    C_ERR=$'\033[91m'; C_OK=$'\033[92m'; C_INFO=$'\033[96m'
    C_WARN=$'\033[93m'; C_DIM=$'\033[90m'; C_OFF=$'\033[0m'
else
    C_ERR=""; C_OK=""; C_INFO=""; C_WARN=""; C_DIM=""; C_OFF=""
fi

info() { printf '%s==>%s %s\n' "$C_INFO" "$C_OFF" "$*"; }
ok()   { printf '%s  ok%s %s\n' "$C_OK" "$C_OFF" "$*"; }
warn() { printf '%swarn:%s %s\n' "$C_WARN" "$C_OFF" "$*" >&2; }
err()  { printf '%serror:%s %s\n' "$C_ERR" "$C_OFF" "$*" >&2; }
hint() { printf '%s%s%s\n' "$C_DIM" "$*" "$C_OFF" >&2; }

usage() {
    cat <<EOF
Usage: bash flash/flash.sh <daplink|stlink> [options]

Options:
  --erase          Erase flash only (no firmware written)
  --image FILE     Firmware image (default: build/firmware.elf)
  --color          Force coloured output (same as FLASH_COLOR=always)
  --no-color       Plain output (same as FLASH_COLOR=never)
  -h, --help       Show this help

Examples:
  bash flash/flash.sh daplink
  bash flash/flash.sh stlink --image build/firmware.bin
EOF
}

# Last resort: fetch the Artery build with the shared Python helper.  tools/ is
# git-ignored, so a fresh clone has no bundled OpenOCD until this runs once.
auto_download() {
    if [[ "${OPENOCD_NO_DOWNLOAD:-}" =~ ^(1|true|yes|on)$ ||
          "${OPENOCD_OFFLINE:-}" =~ ^(1|true|yes|on)$ ]]; then
        hint "OpenOCD auto-download disabled (OPENOCD_NO_DOWNLOAD/OPENOCD_OFFLINE)"
        return 1
    fi
    local helper="$SCRIPT_DIR/get_openocd.py"
    if [[ ! -f "$helper" ]]; then
        hint "$helper missing - cannot auto-download OpenOCD"
        return 1
    fi
    local py="" c
    for c in python3 python py; do
        if command -v "$c" >/dev/null 2>&1; then
            py="$c"
            break
        fi
    done
    if [[ -z "$py" ]]; then
        hint "no python found - cannot auto-download OpenOCD"
        return 1
    fi

    local out
    if out="$(cd "$ROOT" && "$py" "$helper")" && [[ -n "$out" && -x "$out" ]]; then
        printf '%s\n' "$out"
        return 0
    fi
    hint "OpenOCD download failed (see log above); or export OPENOCD=/path/to/openocd"
    return 1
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
        err "OPENOCD='$OPENOCD' not found"
        exit 2
    fi

    # Prefer the bundled Artery OpenOCD: it is known to contain the L021 flash
    # driver and matches the bundled scripts directory below.
    local b
    for b in "${BUNDLED_CANDIDATES[@]}"; do
        if [[ -x "$b" ]]; then
            printf '%s\n' "$b"
            return
        fi
    done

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
        /opt/openocd/bin/openocd
        /usr/local/bin/openocd
        /opt/homebrew/bin/openocd
        /c/AT32IDE/OpenOCD/bin/openocd.exe
        /d/AT32IDE/OpenOCD/bin/openocd.exe
        "/c/Program Files/AT32IDE/OpenOCD/bin/openocd.exe"
        "/c/Program Files (x86)/AT32IDE/OpenOCD/bin/openocd.exe"
        /c/openocd/bin/openocd.exe
        /c/tools/openocd/bin/openocd.exe
    )

    local c
    for c in "${candidates[@]}"; do
        if [[ -x "$c" ]]; then
            printf '%s\n' "$c"
            return
        fi
    done

    # Nothing usable anywhere: download the Artery build into tools/ once.
    local dl
    if dl="$(auto_download)"; then
        printf '%s\n' "$dl"
        return
    fi

    cat >&2 <<EOF
${C_ERR}error:${C_OFF} OpenOCD not found.
${C_DIM}Looked for a bundled build under: $BUNDLE/bin-*/
                'openocd' in PATH, the usual install dirs, and tried to
                download it (blocked by OPENOCD_NO_DOWNLOAD or no network).
Alternatively set OPENOCD=/path/to/openocd(.exe) (or AT32IDE_DIR), or run
  python flash/get_openocd.py
to fetch the Artery build manually.${C_OFF}
${C_WARN}Mainline OpenOCD does NOT support AT32L021 flash.${C_OFF}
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
                err "--image needs a file argument"
                exit 2
            fi
            IMAGE="$2"
            shift
            ;;
        --color|--no-color)
            : # already applied by the pre-scan at the top
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            err "unknown argument: $1"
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
    err "firmware image not found: $ROOT/$IMAGE"
    hint "run 'bash build.sh' first, or pass --image FILE"
    exit 2
fi

OC="$(find_openocd)"

# The single unified cfg (chip + flash + vector-table start) lives in flash/.
if [[ ! -f "$UNIFIED_CFG" ]]; then
    err "OpenOCD config not found: $UNIFIED_CFG"
    exit 2
fi

# Bundle scripts only supply the standard interface/*.cfg files; the target
# definition now comes from UNIFIED_CFG, never from scripts/target/.  When the
# OpenOCD came from $OPENOCD / PATH, its scripts usually sit next to the binary
# (bin-<platform>/../scripts or share/openocd/scripts), so look there too.
SCRIPTS_DIR=""
OC_DIR="$(dirname "${OC//\\//}")"   # tolerate Windows-style OPENOCD=C:\...\openocd.exe
for cand in "$BUNDLED_SCRIPTS" \
            "$OC_DIR/scripts" \
            "$OC_DIR/../scripts" \
            "$OC_DIR/../share/openocd/scripts"; do
    if [[ -f "$cand/interface/stlink.cfg" ]]; then
        SCRIPTS_DIR="$cand"
        break
    fi
done
SCRIPTS_ARG=()
if [[ -n "$SCRIPTS_DIR" ]]; then
    SCRIPTS_ARG=(-s "$SCRIPTS_DIR")
fi

if [[ "$PROFILE" == "stlink" ]]; then
    IFACE="interface/stlink.cfg"
    TRANSPORT="hla_swd"
else
    IFACE="interface/cmsis-dap.cfg"
    TRANSPORT="swd"
fi

args=(
    "${SCRIPTS_ARG[@]}"
    -f "$IFACE"
    -c "transport select $TRANSPORT"
    -c "adapter speed $SPEED"
)

# Everything else (erase / program+verify / vector-table start / shutdown)
# is handled by the one cfg.  We only pass variables to it.
if [[ "$ERASE_ONLY" -eq 1 ]]; then
    args+=(-c "set erase_only 1")
else
    case "$IMAGE" in
        *.bin|*.hex)
            args+=(-c "set image_path $IMAGE" -c "set image_base 0x08000000")
            ;;
        *)
            args+=(-c "set image_path $IMAGE")
            ;;
    esac
fi
args+=(-f "$UNIFIED_CFG")

if [[ "${DRY_RUN:-0}" == "1" ]]; then
    printf '%sDRY RUN:%s ' "$C_INFO" "$C_OFF"
    printf '%q ' "$OC" "${args[@]}"
    printf '\n'
    exit 0
fi

if [[ "$ERASE_ONLY" -eq 1 ]]; then
    info "Erasing flash via $PROFILE ($TRANSPORT) with $OC"
else
    info "Flashing $IMAGE via $PROFILE ($TRANSPORT) with $OC"
fi

# Green on success, red on failure: OpenOCD's own output stays untouched, only
# the verdict line is coloured so a failed run is obvious at a glance.
if "$OC" "${args[@]}"; then
    if [[ "$ERASE_ONLY" -eq 1 ]]; then
        ok "erase done"
    else
        ok "flash done - firmware written and verified"
    fi
else
    rc=$?
    err "flash FAILED (OpenOCD exit code $rc)"
    exit "$rc"
fi
