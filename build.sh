#!/usr/bin/env bash
# Manual build fallback for machines without `make`, and the entry point CI
# uses.  Works on Linux, macOS and Windows (Git Bash / MSYS2).
# Usage: bash build.sh [AT32L021x4|x6|x8]
#        USE_RTTHREAD=0 bash build.sh   -> build the original bare-metal image
set -e

DENSITY="${1:-x8}"
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$SCRIPT_DIR"

# Help must work even without a toolchain installed.
case "$DENSITY" in
  -h|--help)
    echo "usage: bash build.sh [x4|x6|x8]   (default x8; only x8/C8T7 fits today)"
    echo "       USE_RTTHREAD=0 bash build.sh   -> bare-metal image, no RT-Thread"
    exit 0
    ;;
esac

# CROSS_COMPILE is the conventional name (it may carry a full path or a prefix);
# PREFIX is kept for backwards compatibility.
PREFIX="${CROSS_COMPILE:-${PREFIX:-arm-none-eabi-}}"
CC="${PREFIX}gcc"
OBJCOPY="${PREFIX}objcopy"
SIZE="${PREFIX}size"

if ! command -v "$CC" >/dev/null 2>&1; then
    cat >&2 <<EOF
error: '$CC' not found.
Install the GNU Arm Embedded toolchain and put its bin/ on PATH:
  Windows : winget install Arm.GnuArmEmbeddedToolchain
            (or the xPack / AT32 IDE bundle; then reopen the terminal)
  Linux   : sudo apt-get install gcc-arm-none-eabi binutils-arm-none-eabi
  macOS   : brew install --cask gcc-arm-embedded
Or point CROSS_COMPILE at it, e.g.
  CROSS_COMPILE=/opt/gcc-arm-none-eabi/bin/arm-none-eabi- bash build.sh
EOF
    exit 1
fi

case "$DENSITY" in
  x4) DEVICE=AT32L021C4T7 ;;
  x6) DEVICE=AT32L021C6T7 ;;
  x8) DEVICE=AT32L021C8T7 ;;
  *) echo "usage: $0 [x4|x6|x8]"; exit 1 ;;
esac
LD_SCRIPT="linker/AT32L021${DENSITY}_FLASH.ld"

# RT-Thread Nano v4.1.1 (default ON).  Set USE_RTTHREAD=0 for a bare-metal build.
USE_RTTHREAD="${USE_RTTHREAD:-1}"
RT_DIR="third_party/rtthread-nano"

CFLAGS="-mcpu=cortex-m0plus -mthumb -std=gnu11 -Os -g \
  -ffunction-sections -fdata-sections -Wall -Wextra \
  -Wno-old-style-declaration \
  -D${DEVICE} -Icmsis -Isrc"

AFLAGS="-mcpu=cortex-m0plus -mthumb -c"

LDFLAGS="-mcpu=cortex-m0plus -mthumb -T${LD_SCRIPT} \
  -Wl,--gc-sections --specs=nano.specs"

OBJS=""

build_c() {
  local src="$1" out="$2" flags="${3:-$CFLAGS}"
  $CC $flags -c "$src" -o "$out"
  OBJS="$OBJS $out"
}

mkdir -p build
rm -f build/*.o build/firmware.elf build/firmware.bin build/firmware.hex

# ---- Application / CMSIS sources (always) ----
# Globbed, not hard-coded: this list and the Makefile's SRCS used to be
# maintained by hand and drifted (fs_preset_bypass.c was missing here, which
# shows up as "undefined reference" only when linking with build.sh).
APP_SRCS=(cmsis/system_at32l021.c)
for src in src/*.c; do
  # rt_board.c pulls in RT-Thread headers, so it is compiled below with the
  # RT include paths (and only when USE_RTTHREAD=1).
  if [ "$src" = "src/rt_board.c" ]; then
    continue
  fi
  APP_SRCS+=("$src")
done
for src in "${APP_SRCS[@]}"; do
  build_c "$src" "build/$(basename "${src%.c}").o"
done

# ---- RT-Thread Nano sources ----
if [ "$USE_RTTHREAD" = "1" ]; then
  CFLAGS="$CFLAGS -I$RT_DIR/include"
  # Nano upstream sources carry unused-parameter warnings under -Wextra;
  # silence those for the third-party tree only (do not edit vendor code).
  RT_CFLAGS="$CFLAGS -Wno-unused-parameter -Wno-sign-compare"
  # Board port (SysTick, heap, console) lives in src/rt_board.c
  build_c "src/rt_board.c" "build/rt_board.o"

  for f in clock components cpu device idle ipc irq kservice mem memheap mempool object scheduler signal slab thread timer; do
    build_c "$RT_DIR/src/$f.c" "build/rt_$f.o" "$RT_CFLAGS"
  done
  # Cortex-M0+ port: context switch assembly + CPU port
  build_c "$RT_DIR/libcpu/arm/cortex-m0/cpuport.c" "build/rt_cpuport.o" "$RT_CFLAGS"
  $CC $AFLAGS "$RT_DIR/libcpu/arm/cortex-m0/context_gcc.S" -o build/rt_context.o
  OBJS="$OBJS build/rt_context.o"

  # startup calls entry() (RT-Thread's GCC entry).  Keep it under --gc-sections.
  LDFLAGS="$LDFLAGS -Wl,-e,entry -Wl,-u,entry"
  AFLAGS="$AFLAGS -Wa,--defsym,USE_RTTHREAD=1"
fi

# ---- Startup assembly ----
$CC $AFLAGS cmsis/startup_at32l021.s -o build/startup_at32l021.o
OBJS="$OBJS build/startup_at32l021.o"

$CC $LDFLAGS $OBJS -o build/firmware.elf
$OBJCOPY -O binary build/firmware.elf build/firmware.bin
$OBJCOPY -O ihex   build/firmware.elf build/firmware.hex
$SIZE build/firmware.elf
echo "Firmware: build/firmware.elf / .bin / .hex (device $DEVICE, RT-Thread=$USE_RTTHREAD)"
