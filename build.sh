#!/usr/bin/env bash
# Manual build fallback for machines without `make`.
# Usage: bash build.sh [AT32L021x4|x6|x8]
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

CFLAGS="-mcpu=cortex-m0plus -mthumb -std=gnu11 -Os -g \
  -ffunction-sections -fdata-sections -Wall -Wextra \
  -Wno-old-style-declaration \
  -D${DEVICE} -Icmsis -Isrc"
AFLAGS="-mcpu=cortex-m0plus -mthumb -c"
LDFLAGS="-mcpu=cortex-m0plus -mthumb -T${LD_SCRIPT} \
  -Wl,--gc-sections --specs=nano.specs"

mkdir -p build
rm -f build/*.o build/firmware.elf build/firmware.bin build/firmware.hex

for f in system_at32l021 main clock uart i2c protocol commands amp fs2105se fs2105se_preset \
         fs_preset_set fs_preset_std fs_preset_treble fs_preset_voice syscalls debug_cli; do
  src="cmsis/$f.c"
  [ -f "$src" ] || src="src/$f.c"
  $CC $CFLAGS -c "$src" -o "build/$f.o"
done

$CC $AFLAGS cmsis/startup_at32l021.s -o build/startup_at32l021.o
$CC $LDFLAGS build/*.o -o build/firmware.elf
$OBJCOPY -O binary build/firmware.elf build/firmware.bin
$OBJCOPY -O ihex   build/firmware.elf build/firmware.hex
$SIZE build/firmware.elf
echo "Firmware: build/firmware.elf / .bin / .hex (device $DEVICE)"
