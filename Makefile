# AT32L021 + RT-Thread Nano Makefile (arm-none-eabi-gcc, no Cube / no vendor HAL source)
#
# Works on Linux, macOS and Windows (Git Bash / MSYS2 / MSYS make).  The recipes
# use POSIX sh syntax, so `make` must find a POSIX shell: that is the default on
# Linux/macOS, and on Windows it is what Git Bash and MSYS2 ship.  If you must
# use a native cmd.exe shell, use `bash build.sh` instead.
#
# Change DEVICE and LD_SCRIPT together when using a different part:
#   AT32L021x4 -> 16 KB flash, AT32L021x6 -> 32 KB, AT32L021x8 -> 64 KB
# Example:
#   make DEVICE=AT32L021K6T7 LD_SCRIPT=linker/AT32L021x6_FLASH.ld

# Windows defines OS=Windows_NT in the environment; Linux/macOS do not.
ifeq ($(OS),Windows_NT)
  HOST_OS := windows
else
  HOST_OS := unix
endif

TOOLCHAIN ?= arm-none-eabi-
CC       := $(TOOLCHAIN)gcc
OBJCOPY  := $(TOOLCHAIN)objcopy
SIZE     := $(TOOLCHAIN)size

# Python used by the flash/console helpers.  Windows installs answer to
# `python` (and often have no `python3`), most Linux distributions are the
# other way round, so pick per platform instead of hard-coding one name.
# Override with `make run PYTHON=/usr/bin/python3.11` if needed.
ifeq ($(HOST_OS),windows)
  PYTHON ?= python
else
  PYTHON ?= python3
endif

# Host compiler for the protocol unit test (`make hosttest`), unrelated to the
# ARM toolchain above.
HOSTCC   ?= cc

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
# PYTHON is defaulted per platform at the top of this file.
# Extra args forwarded to flash/run_console.py (e.g. script-mode self-check)
RUN_ARGS  ?=
# Extra args forwarded to flash/pack_release.py by `make release`
RELEASE_ARGS ?=

# RT-Thread Nano v4.1.1 is enabled by default; pass USE_RTTHREAD=0 to build
# the original bare-metal image (also revert startup's `bl entry` to `bl main`).
USE_RTTHREAD ?= 1
RT_DIR       := third_party/rtthread-nano

INCLUDES = -Icmsis -Isrc
ifeq ($(USE_RTTHREAD),1)
INCLUDES += -I$(RT_DIR)/include
endif
CFLAGS   = -mcpu=cortex-m0plus -mthumb -std=gnu11 -Os -g \
           -ffunction-sections -fdata-sections -MMD -MP \
           -Wall -Wextra -Wno-old-style-declaration -D$(DEVICE) $(INCLUDES)
# Third-party kernel: silence upstream unused-parameter / sign-compare noise.
RT_CFLAGS = $(CFLAGS) -Wno-unused-parameter -Wno-sign-compare
AFLAGS   = -mcpu=cortex-m0plus -mthumb -c
ifeq ($(USE_RTTHREAD),1)
AFLAGS  += -Wa,--defsym,USE_RTTHREAD=1
endif
LDFLAGS  = -mcpu=cortex-m0plus -mthumb -T$(LD_SCRIPT) \
           -Wl,--gc-sections --specs=nano.specs

ifeq ($(USE_RTTHREAD),1)
LDFLAGS += -Wl,-e,entry -Wl,-u,entry
endif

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

ifeq ($(USE_RTTHREAD),1)
# Board port (SysTick/heap/console)
SRCS += src/rt_board.c
# Kernel sources, prefixed rt_ to avoid clashing with src/clock.c etc.
RT_KERNEL = clock components cpu device idle ipc irq kservice mem memheap \
            mempool object scheduler signal slab thread timer
RT_OBJS = $(addprefix $(BUILD_DIR)/rt_,$(addsuffix .o,$(RT_KERNEL)))
RT_OBJS += $(BUILD_DIR)/rt_cpuport.o
RT_ASM_OBJ = $(BUILD_DIR)/rt_context.o
OBJS += $(RT_OBJS) $(RT_ASM_OBJ)
endif
ELF    = $(BUILD_DIR)/$(TARGET).elf
BIN    = $(BUILD_DIR)/$(TARGET).bin
HEX    = $(BUILD_DIR)/$(TARGET).hex

.PHONY: all clean size run flash console hosttest check openocd release

all: $(ELF) $(BIN) $(HEX) size

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

# Pattern rule for all C sources in two directories
$(BUILD_DIR)/%.o: cmsis/%.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/%.o: src/%.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

# RT-Thread Nano: build/rt_<name>.o <- third_party/.../src/<name>.c
$(BUILD_DIR)/rt_%.o: $(RT_DIR)/src/%.c | $(BUILD_DIR)
	$(CC) $(RT_CFLAGS) -c $< -o $@

# CPU port C file has no rt_ prefix in its source name
$(BUILD_DIR)/rt_cpuport.o: $(RT_DIR)/libcpu/arm/cortex-m0/cpuport.c | $(BUILD_DIR)
	$(CC) $(RT_CFLAGS) -c $< -o $@

# Context-switch assembly (Cortex-M0+ / GCC)
$(BUILD_DIR)/rt_context.o: $(RT_DIR)/libcpu/arm/cortex-m0/context_gcc.S | $(BUILD_DIR)
	$(CC) $(AFLAGS) -c $< -o $@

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

# ---- Host-side protocol test ----------------------------------------------
# Same command the Linux CI job runs, so `make hosttest` catches a broken test
# locally before pushing.  Needs a native compiler (gcc/clang/cc), NOT the ARM
# cross toolchain.
HOSTTEST_BIN ?= $(BUILD_DIR)/hosttest$(if $(filter windows,$(HOST_OS)),.exe,)
HOSTTEST_SRCS = tests/protocol_host_test.c src/protocol.c src/commands.c src/amp.c

hosttest:
	@mkdir -p $(BUILD_DIR)
	@set -e; \
	for hc in "$(HOSTCC)" cc gcc clang; do \
	  if command -v "$$hc" >/dev/null 2>&1 && "$$hc" --version >/dev/null 2>&1; then \
	    echo "  host compiler: $$hc"; \
	    "$$hc" -std=c11 -Wall -Wextra -Isrc $(HOSTTEST_SRCS) -o $(HOSTTEST_BIN); \
	    ./$(HOSTTEST_BIN); \
	    exit 0; \
	  fi; \
	done; \
	echo "no usable host C compiler (tried: $(HOSTCC) cc gcc clang)"; exit 1

# `make check` = compile + protocol test, the same two things CI gates on.
check: all hosttest

# ---- One-click flashable release package -------------------------------------
# `make release` builds first (via `all`, RT-Thread enabled), then packs
# dist/AT32L021_FW_<time>.zip: Flash.bat + firmware/ + at32l021.cfg +
# MANIFEST.txt (+ bundled OpenOCD when available).  `--no-build` keeps
# pack_release from re-entering make.
#
#   make release                                  # build + pack + zip into dist/
#   make release RELEASE_ARGS="--name fw_v1.2"    # custom package name
#   make release RELEASE_ARGS="--no-tools"        # skip bundled OpenOCD
#   make release RELEASE_ARGS="--no-zip --keep"   # keep the unpacked folder only
release: all
	$(PYTHON) flash/pack_release.py --no-build $(RELEASE_ARGS)

clean:
	rm -rf $(BUILD_DIR)

# ---- OpenOCD -----------------------------------------------------------------
# `make openocd` prepares the Artery OpenOCD: $OPENOCD if set, else the copy in
# tools/artery-openocd, else it downloads the prebuilt bundle once.  Every flash
# target below does the same lookup on its own, so this is just an explicit
# "get it ready now" entry point (handy before a first flash on a fresh clone).
#
#   make openocd                   # 环境变量有就用，没有就下载
#   make openocd ARGS=--force      # 忽略缓存重新下载
#   make openocd ARGS=--check      # 只检查，不下载
openocd:
	$(PYTHON) flash/get_openocd.py $(ARGS)

# ---- Flash + interactive debug console -------------------------------------
# run    : build, flash the firmware, then open an interactive USART1 console
#          (type CLI commands like help/status/mute/unmute; Ctrl+C or :q exits)
# flash  : only build + flash, no console
# console: only open the console (no flash), e.g. after a power cycle
#
#   make run                       # flash via ST-Link, console on COM6
#   make run PORT=COM3             # different debug serial port
#   make run IFACE=daplink         # CMSIS-DAP / DAP-Link probe
#   make run RUN_ARGS="--cmd status --cmd i2cstat --cmd verify --wait 2"
#                                  # script mode: flash + run self-check commands
#   make flash                     # program only
#   make console                   # attach to the running board
run: all
	$(PYTHON) flash/run_console.py $(PORT_ARG) --baud $(BAUD) --interface $(IFACE) --image $(ELF) $(RUN_ARGS)

flash: all
	$(PYTHON) flash/run_console.py $(PORT_ARG) --baud $(BAUD) --interface $(IFACE) --image $(ELF) --no-console $(RUN_ARGS)

console:
	$(PYTHON) flash/run_console.py $(PORT_ARG) --baud $(BAUD) --interface $(IFACE) --no-flash $(RUN_ARGS)
