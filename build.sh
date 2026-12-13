#!/usr/bin/env bash
# Manual build fallback for machines without `make`.
# Usage: bash build.sh [AT32L021x4|x6|x8]
#        USE_RTTHREAD=0 bash build.sh   -> build the original bare-metal image
set -e

DENSITY="${1:-x8}"
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$SCRIPT_DIR"

PREFIX="${PREFIX:-arm-none-eabi-}"
CC="${PREFIX}gcc"
OBJCOPY="${PREFIX}objcopy"
SIZE="${PREFIX}size"

DEVICE=AT32L021C8T7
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
for f in system_at32l021 main clock uart i2c protocol commands amp fs2105se fs2105se_preset \
         fs_preset_set fs_preset_std fs_preset_treble fs_preset_voice syscalls debug_cli; do
  src="cmsis/$f.c"
  [ -f "$src" ] || src="src/$f.c"
  build_c "$src" "build/$f.o"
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
