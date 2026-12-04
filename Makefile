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

INCLUDES = -Icmsis -Isrc
CFLAGS   = -mcpu=cortex-m0plus -mthumb -std=gnu11 -Os -g \
           -ffunction-sections -fdata-sections \
           -Wall -Wextra -D$(DEVICE) $(INCLUDES)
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
       src/syscalls.c

OBJS = $(addprefix $(BUILD_DIR)/,$(notdir $(SRCS:.c=.o)))
ASM_OBJ = $(BUILD_DIR)/startup_at32l021.o
ELF    = $(BUILD_DIR)/$(TARGET).elf
BIN    = $(BUILD_DIR)/$(TARGET).bin
HEX    = $(BUILD_DIR)/$(TARGET).hex

.PHONY: all clean size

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

clean:
	rm -rf $(BUILD_DIR)

# Flash with your probe of choice. Examples (adjust paths for your setup):
#   AT-Link / CMSIS-DAP + OpenOCD:
#     openocd -f interface/cmsis-dap.cfg -f target/at32l021.cfg \
#             -c "program $(BIN) 0x08000000 verify reset exit"
#   Or use Artery's AT-Link utility / ISP tool to load $(HEX).
