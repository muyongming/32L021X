#!/usr/bin/env bash
# Shared Linux CI entry point.
#
# Both pipelines call this file instead of repeating the same shell in their
# own YAML, so the GitHub and Gitee runs can never drift apart again:
#
#   .github/workflows/build.yml    (GitHub Actions, ubuntu-latest)
#   .workflow/MasterPipeline.yml   (Gitee Go, build@gcc / Ubuntu)
#
# It also runs on a developer machine (Git Bash, MSYS2, Cygwin, macOS) which is
# what makes it verifiable before pushing.
#
# Usage: bash ci/linux.sh <command> [args]
#   check              LF endings, exec bits, shell syntax, python imports,
#                      --help screens, OpenOCD fallback, missing-toolchain guard
#   hosttest           build + run the EA038 protocol test with the host compiler
#   build   [density]  build.sh, then make, and print the firmware size
#   package [density]  build, then collect artifacts/<density>, a flash zip and
#                      the ready-to-flash release package from pack_release.py
#   all     [density]  check + hosttest + package
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

# Cleaned once on exit; a per-function RETURN trap would fire on every nested
# shell-function return and delete the directory mid-run.  Built by hand rather
# than mktemp: under Cygwin mktemp hands back a mixed "C://...//Temp/x" path that
# some rm implementations refuse to delete.
# Kept inside the checkout on purpose: TMPDIR on Git Bash / MSYS is a Windows
# path ("C://Users//...//Temp"), which rm and some sandboxes refuse to delete, and
# mktemp mixes separators on Cygwin.  A relative path works everywhere.
WORK=".ci-tmp.$$.$RANDOM"
mkdir -p "$WORK"
trap 'cd "'"$ROOT"'" 2>/dev/null; rm -rf "'"$WORK"'"' EXIT

DEFAULT_DENSITY="x8"

# Python is 'python3' everywhere on Linux; Windows installations usually only
# answer to 'python'.  PYTHON=<name> overrides the probe.
find_python() {
    local c
    for c in "${PYTHON:-}" python3 python; do
        [ -n "$c" ] || continue
        if command -v "$c" >/dev/null 2>&1; then
            printf '%s\n' "$c"
            return 0
        fi
    done
    return 1
}

# Same story for the host compiler used by the protocol test.
find_hostcc() {
    local c
    for c in "${HOSTCC:-}" cc gcc clang; do
        [ -n "$c" ] || continue
        if command -v "$c" >/dev/null 2>&1; then
            printf '%s\n' "$c"
            return 0
        fi
    done
    return 1
}

# Source tree files that are executed (or parsed) on Linux and therefore must
# be stored with LF.  *.bat / *.cmd are deliberately absent: they need CRLF.
LF_CHECK_FILES=(
    Makefile build.sh
    flash/*.sh flash/*.py
    ci/*.sh
    ./*.py
    .github/workflows/*.yml
    .workflow/*.yml
)

SH_CHECK_FILES=(build.sh flash/*.sh ci/*.sh)

cmd_check() {
    local fail f bad py yaml
    local tmp="$WORK"

    echo "== 1/7 LF line endings =="
    # Count CR bytes instead of pattern matching: `grep $'\r'` loses the CR in
    # argv on MSYS, and gawk on Windows reads in text mode and strips CR before
    # any /$/ pattern sees it - both silently pass a CRLF file.
    bad=""
    for f in "${LF_CHECK_FILES[@]}"; do
        [ -e "$f" ] || continue
        if [ "$(wc -c <"$f")" -ne "$(tr -d '\r' <"$f" | wc -c)" ]; then
            bad="$bad $f"
        fi
    done
    if [ -n "$bad" ]; then
        echo "error: CRLF found in files executed on Linux:" >&2
        printf '  %s\n' $bad >&2
        echo "hint: .gitattributes keeps these LF; run 'git add --renormalize .'" >&2
        return 1
    fi
    echo "ok: all LF"

    echo "== 2/7 *.sh are executable =="
    fail=0
    for f in "${SH_CHECK_FILES[@]}"; do
        [ -e "$f" ] || continue
        if [ ! -x "$f" ]; then
            echo "error: $f is not executable (git update-index --chmod=+x $f)" >&2
            fail=1
        fi
    done
    [ "$fail" -eq 0 ] || return 1
    echo "ok"

    echo "== 3/7 shell syntax =="
    for f in "${SH_CHECK_FILES[@]}"; do
        [ -e "$f" ] || continue
        bash -n "$f"
    done
    echo "ok"

    if ! py="$(find_python)"; then
        echo "== 4-6/7 python checks skipped (no python3 on PATH) =="
    else
        echo "== 4/7 python compiles ($py) =="
        # Byte-compile into $WORK: `python -m py_compile` leaves __pycache__
        # next to the sources and dirties the checkout.
        "$py" - "$WORK" flash/*.py ./*.py <<'PYSRC'
import os, py_compile, sys

out = sys.argv[1]
for path in sys.argv[2:]:
    if path.endswith(".py") and os.path.isfile(path):
        py_compile.compile(path,
                           cfile=os.path.join(out, os.path.basename(path) + "c"),
                           doraise=True)
PYSRC
        echo "ok"

        echo "== 5/7 python entry points --help =="
        for f in flash/run_console.py flash/cli_test.py flash/eq_bench.py \
                 flash/verify_all.py flash/debug_run.py flash/pack_release.py \
                 flash/get_openocd.py convert_eq.py; do
            [ -f "$f" ] || continue
            printf '   %-26s ' "$f"
            if "$py" "$f" --help >/dev/null 2>"$tmp/help.err"; then
                echo ok
            else
                echo FAIL
                cat "$tmp/help.err" >&2
                return 1
            fi
        done

        echo "== 6/7 OpenOCD resolver degrades cleanly when nothing is installed =="
        # CI must never start a download; the env var also proves the switch.
        set +e
        OPENOCD_NO_DOWNLOAD=1 "$py" flash/get_openocd.py --check \
            >"$tmp/oc.out" 2>"$tmp/oc.err"
        local rc=$?
        set -e
        if [ "$rc" -eq 0 ]; then
            echo "ok: a system OpenOCD is present on this machine"
        else
            cat "$tmp/oc.err" >&2
            [ "$rc" -eq 1 ] || { echo "error: expected rc=1, got $rc" >&2; return 1; }
            grep -q "OpenOCD" "$tmp/oc.err" \
                || { echo "error: no actionable OpenOCD message" >&2; return 1; }
            if grep -qi "Traceback" "$tmp/oc.err"; then
                echo "error: a traceback leaked instead of a message" >&2
                return 1
            fi
            echo "ok: clean rc=1 + actionable message, no download attempted"
        fi

        # Parse the pipeline YAML when PyYAML happens to be installed.  Gitee's
        # 'step: build@gcc' style is plain YAML, so this catches typos that the
        # platform would otherwise only report after a push.
        if "$py" -c 'import yaml' >/dev/null 2>&1; then
            yaml=0
            for f in .github/workflows/*.yml .workflow/*.yml; do
                [ -f "$f" ] || continue
                "$py" -c 'import sys,yaml; yaml.safe_load(open(sys.argv[1], encoding="utf-8"))' "$f" \
                    || { echo "error: invalid YAML: $f" >&2; yaml=1; }
            done
            [ "$yaml" -eq 0 ] || return 1
            echo "   yaml: pipeline files parse cleanly"
        fi
    fi

    echo "== 7/7 build.sh reports a missing toolchain =="
    set +e
    local out
    out="$(CROSS_COMPILE=definitely-not-here- bash build.sh 2>&1)"
    local rc2=$?
    set -e
    echo "$out" | tail -n 3
    [ "$rc2" -ne 0 ] || { echo "error: missing toolchain was not reported" >&2; return 1; }
    case "$out" in
        *"not found"*) ;;
        *) echo "error: no 'not found' diagnostic" >&2; return 1 ;;
    esac
    echo "ok"

    echo "check: PASS"
}

cmd_hosttest() {
    local hc tmp
    hc="$(find_hostcc)" || { echo "error: no host C compiler (cc/gcc/clang)" >&2; return 1; }
    tmp="$WORK"
    echo "host compiler: $hc"
    "$hc" -std=c11 -Wall -Wextra -Werror -Isrc \
        tests/protocol_host_test.c \
        src/protocol.c src/commands.c src/amp.c \
        -o "$tmp/protocol_host_test"
    "$tmp/protocol_host_test"
    echo "hosttest: PASS"
}

cmd_build() {
    local density="${1:-$DEFAULT_DENSITY}"
    local prefix="${CROSS_COMPILE:-arm-none-eabi-}"
    local py
    py="$(find_python)" || { echo "error: no python3 for the Makefile helper vars" >&2; return 1; }

    echo "== build.sh $density =="
    bash build.sh "$density"

    echo "== make $density (the entry point developers actually use) =="
    # build.sh globs src/*.c while the Makefile keeps its own list, so both are
    # gated: they have drifted apart before and only this caught it.
    make clean TOOLCHAIN="$prefix" >/dev/null
    make TOOLCHAIN="$prefix" PYTHON="$py"

    echo "== size =="
    "${prefix}size" build/firmware.elf
    echo "build: PASS"
}

cmd_package() {
    local density="${1:-$DEFAULT_DENSITY}"
    local py dir zipname
    py="$(find_python)" || { echo "error: no python3 for packaging" >&2; return 1; }

    cmd_build "$density"

    dir="artifacts/$density"
    zipname="at32l021-$density-flash.zip"
    rm -rf "$dir"
    mkdir -p "$dir"
    cp build/firmware.elf build/firmware.bin build/firmware.hex "$dir/"
    cp -r flash "$dir/flash"
    cp flash/README.md "$dir/FLASH.md"

    rm -f "artifacts/$zipname"
    if command -v zip >/dev/null 2>&1; then
        ( cd "$dir" && zip -qr "../$zipname" . )
    else
        # Windows Git Bash / Cygwin ship no zip; the artefact must not depend on
        # one being installed on the builder.
        "$py" - "$dir" "artifacts/$zipname" <<'PY'
import os, sys, zipfile

src, dst = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(dst, "w", zipfile.ZIP_DEFLATED) as z:
    for root, dirs, files in os.walk(src):
        dirs.sort()
        for name in sorted(files):
            path = os.path.join(root, name)
            z.write(path, os.path.relpath(path, src))
PY
    fi
    # The ready-to-flash release package (firmware + Flash.bat + README + the
    # target cfg).  A CI runner has no tools/artery-openocd -- tools/ is
    # gitignored and the job runs with OPENOCD_NO_DOWNLOAD=1 -- so it asks for
    # --no-tools; a developer machine with the bundle present gets the full
    # one-click package instead.  Same script either way, so the two never drift.
    local rel="AT32L021_FW_$density"
    local -a packargs=(--no-build --name "$rel")
    if [ -f tools/artery-openocd/bin-windows_amd64/openocd.exe ] || \
       [ -f tools/artery-openocd/bin/openocd.exe ]; then
        echo "release: 内置 OpenOCD 存在，打完整包（含 tools/）"
    else
        packargs+=(--no-tools)
        echo "release: 无内置 Windows OpenOCD，打 --no-tools 包（不含 tools/）"
    fi
    "$py" flash/pack_release.py "${packargs[@]}" | tail -5
    cp -f "dist/$rel.zip" artifacts/

    ls -l artifacts "$dir"
    echo "package: PASS ($zipname, $rel.zip)"
}

usage() {
    cat <<'EOF'
usage: bash ci/linux.sh <command> [args]

  check              LF endings, exec bits, shell syntax, python imports,
                     --help screens, OpenOCD fallback, missing-toolchain guard
  hosttest           build + run the EA038 protocol test with the host compiler
  build   [density]  build.sh, then make, and print the firmware size
  package [density]  build, then collect artifacts/<density>, a flash zip and
                     the ready-to-flash release package from pack_release.py
  all     [density]  check + hosttest + package

density defaults to x8 (C8T7, 64K).  Only x8 fits today.
EOF
}

case "${1:-}" in
    check)     cmd_check ;;
    hosttest)  cmd_hosttest ;;
    build)     shift; cmd_build "${1:-}" ;;
    package)   shift; cmd_package "${1:-}" ;;
    all)       shift
               cmd_check
               cmd_hosttest
               cmd_package "${1:-}" ;;
    -h|--help|"") usage ;;
    *) echo "unknown command: $1" >&2; usage >&2; exit 2 ;;
esac
