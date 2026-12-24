ROOT ?= ../..
FENNEC ?= $(ROOT)/fennec
ARM_CC ?= arm-none-eabi-gcc
QEMU ?= qemu-system-arm
BUILD ?= build
FENNEC_ABS := $(abspath $(FENNEC))
ROOT_ABS := $(abspath $(ROOT))
BUILD_ABS := $(abspath $(BUILD))

UPDATER_FNC = examples/ota_updater/updater.fncx
ELF = $(BUILD)/app.elf

CFLAGS = -std=c11 -O2 -ffreestanding -Wall -Wextra -Werror -Wshadow \
	-Wconversion -Wsign-conversion -Wstrict-prototypes -Wmissing-prototypes \
	-mthumb -mcpu=cortex-m3 -ffunction-sections -fdata-sections \
	-I$(BUILD) -Iinclude -Ibsp
LDFLAGS = -nostdlib -Wl,--gc-sections -Wl,--no-warn-rwx-segments \
	-T bsp/linker.ld -lgcc

QEMU_FLAGS = -M lm3s6965evb -display none -serial stdio -monitor none \
	-semihosting-config enable=on,target=native -kernel $(ELF)

.PHONY: all run clean
.DELETE_ON_ERROR:

all: $(ELF)

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/gateway.c: $(ROOT)/examples/modbus_gateway/gateway.fncx | $(BUILD)
	cd $(ROOT_ABS) && $(FENNEC_ABS) lib examples/modbus_gateway/gateway.fncx -o $(BUILD_ABS)/gateway.a --kernel

$(BUILD)/updater.c: $(ROOT)/$(UPDATER_FNC) | $(BUILD)
	cd $(ROOT_ABS) && $(FENNEC_ABS) lib $(UPDATER_FNC) -o $(BUILD_ABS)/updater.a --kernel

$(BUILD)/main.o: main.c include/bsp.h $(BUILD)/gateway.c $(BUILD)/updater.c | $(BUILD)
	$(ARM_CC) $(CFLAGS) -c $< -o $@

$(BUILD)/gateway.o: $(BUILD)/gateway.c | $(BUILD)
	$(ARM_CC) $(CFLAGS) -c $< -o $@

$(BUILD)/updater.o: $(BUILD)/updater.c | $(BUILD)
	$(ARM_CC) $(CFLAGS) -c $< -o $@

$(BUILD)/bsp.o: bsp/bsp.c include/bsp.h | $(BUILD)
	$(ARM_CC) $(CFLAGS) -c $< -o $@

$(BUILD)/startup.o: bsp/startup.S | $(BUILD)
	$(ARM_CC) $(CFLAGS) -c $< -o $@

$(ELF): $(BUILD)/main.o $(BUILD)/gateway.o $(BUILD)/updater.o $(BUILD)/bsp.o $(BUILD)/startup.o bsp/linker.ld
	$(ARM_CC) $(CFLAGS) $(BUILD)/main.o $(BUILD)/gateway.o $(BUILD)/updater.o $(BUILD)/bsp.o $(BUILD)/startup.o $(LDFLAGS) -o $@

run: $(ELF)
	$(QEMU) $(QEMU_FLAGS)

clean:
	rm -rf $(BUILD)
