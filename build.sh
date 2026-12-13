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

# Source list is globbed, not hard-coded: a new src/*.c used to be silently
# left out of this script (CI builds with build.sh while local builds use the
# Makefile), which showed up as "undefined reference" at link time.
for src in cmsis/system_at32l021.c src/*.c; do
  obj="build/$(basename "${src%.c}").o"
  $CC $CFLAGS -c "$src" -o "$obj"
done

$CC $AFLAGS cmsis/startup_at32l021.s -o build/startup_at32l021.o
$CC $LDFLAGS build/*.o -o build/firmware.elf
$OBJCOPY -O binary build/firmware.elf build/firmware.bin
$OBJCOPY -O ihex   build/firmware.elf build/firmware.hex
$SIZE build/firmware.elf
echo "Firmware: build/firmware.elf / .bin / .hex (device $DEVICE)"
