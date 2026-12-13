# AT32L021 bare-metal Makefile (arm-none-eabi-gcc, no Cube / no vendor HAL source)
#
# Change DEVICE and LD_SCRIPT together when using a different part:
#   AT32L021x4 -> 16 KB flash, AT32L021x6 -> 32 KB, AT32L021x8 -> 64 KB
# Example:
#   make DEVICE=AT32L021K6T7 LD_SCRIPT=linker/AT32L021x6_FLASH.ld

TOOLCHAIN ?= arm-none-eabi-
CC       := $(TOOLCHAIN)gcc
OBJCOPY  := $(TOOLCHAIN)objcopy
SIZE     := $(TOOLCHAIN)size

DEVICE    ?= AT32L021C8T7
LD_SCRIPT ?= linker/AT32L021x8_FLASH.ld
BUILD_DIR ?= build
TARGET    ?= firmware

# Debug console / flashing options (override on the command line, e.g.
#   make run PORT=COM3 IFACE=daplink)
# PORT unset => run_console.py auto-selects the first available COM port.
PORT      ?=
PORT_ARG  = $(if $(PORT),--port $(PORT),)
BAUD      ?= 115200
IFACE     ?= stlink
PYTHON    ?= python
# Extra args forwarded to flash/run_console.py (script-mode self-check)
RUN_ARGS  ?=

INCLUDES = -Icmsis -Isrc
CFLAGS   = -mcpu=cortex-m0plus -mthumb -std=gnu11 -Os -g \
           -ffunction-sections -fdata-sections -MMD -MP \
           -Wall -Wextra -Wno-old-style-declaration -D$(DEVICE) $(INCLUDES)
AFLAGS   = -mcpu=cortex-m0plus -mthumb -c
LDFLAGS  = -mcpu=cortex-m0plus -mthumb -T$(LD_SCRIPT) \
           -Wl,--gc-sections --specs=nano.specs

SRCS = cmsis/system_at32l021.c \
       src/main.c \
       src/clock.c \
       src/uart.c \
       src/i2c.c \
       src/protocol.c \
       src/commands.c \
       src/amp.c \
       src/fs2105se.c \
       src/fs2105se_preset.c \
       src/fs_preset_set.c \
       src/fs_preset_std.c \
       src/fs_preset_treble.c \
       src/fs_preset_voice.c \
       src/fs_preset_bypass.c \
       src/syscalls.c \
       src/debug_cli.c

OBJS = $(addprefix $(BUILD_DIR)/,$(notdir $(SRCS:.c=.o)))
ASM_OBJ = $(BUILD_DIR)/startup_at32l021.o
ELF    = $(BUILD_DIR)/$(TARGET).elf
BIN    = $(BUILD_DIR)/$(TARGET).bin
HEX    = $(BUILD_DIR)/$(TARGET).hex

.PHONY: all clean size run flash console

all: $(ELF) $(BIN) $(HEX) size

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

# Pattern rule for all C sources in two directories
$(BUILD_DIR)/%.o: cmsis/%.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/%.o: src/%.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(ASM_OBJ): cmsis/startup_at32l021.s | $(BUILD_DIR)
	$(CC) $(AFLAGS) $< -o $@

$(ELF): $(OBJS) $(ASM_OBJ) $(LD_SCRIPT)
	$(CC) $(LDFLAGS) $(OBJS) $(ASM_OBJ) -o $@

$(BIN): $(ELF)
	$(OBJCOPY) -O binary $< $@

$(HEX): $(ELF)
	$(OBJCOPY) -O ihex $< $@

size: $(ELF)
	$(SIZE) $(ELF)

# Header dependencies written by -MMD: editing a .h now rebuilds its users.
-include $(OBJS:.o=.d)

clean:
	rm -rf $(BUILD_DIR)

# ---- Flash + interactive debug console -------------------------------------
# run    : build, flash the firmware, then open an interactive USART1 console
#          (type CLI commands like help/status/mute/unmute; Ctrl+C or :q exits)
# flash  : only build + flash, no console
# console: only open the console (no flash), e.g. after a power cycle
#
#   make run                       # flash via ST-Link, console on COM6
#   make run PORT=COM3             # different debug serial port
#   make run IFACE=daplink         # CMSIS-DAP / DAP-Link probe
#   make flash                     # program only
#   make console                   # attach to the running board
run: all
	$(PYTHON) flash/run_console.py $(PORT_ARG) --baud $(BAUD) --interface $(IFACE) --image $(ELF) $(RUN_ARGS)

flash: all
	$(PYTHON) flash/run_console.py $(PORT_ARG) --baud $(BAUD) --interface $(IFACE) --image $(ELF) --no-console $(RUN_ARGS)

console:
	$(PYTHON) flash/run_console.py $(PORT_ARG) --baud $(BAUD) --interface $(IFACE) --no-flash $(RUN_ARGS)
