ROOT ?= ../..
FENNEC ?= $(ROOT)/fennec
ARM_CC ?= arm-none-eabi-gcc
QEMU ?= qemu-system-arm
BUILD ?= build
FENNEC_ABS := $(abspath $(FENNEC))
ROOT_ABS := $(abspath $(ROOT))
BUILD_ABS := $(abspath $(BUILD))

SECURE_SRC = examples/cortex_m_ota/secure_ota.fncx
SECURE_DEPS = $(ROOT)/$(SECURE_SRC) $(ROOT)/lib/isotp.fncx \
	$(ROOT)/lib/ota_ed25519.fncx $(ROOT)/lib/ed25519.fncx \
	$(ROOT)/lib/sha512.fncx $(ROOT)/lib/ota.fncx \
	$(ROOT)/lib/sha256.fncx $(ROOT)/lib/framing.fncx \
	$(ROOT)/examples/ota_updater/updater.fncx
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

$(BUILD)/secure_ota.c: $(SECURE_DEPS) | $(BUILD)
	cd $(ROOT_ABS) && $(FENNEC_ABS) lib $(SECURE_SRC) -o $(BUILD_ABS)/secure_ota.a --kernel

$(BUILD)/main.o: main.c include/bsp.h $(BUILD)/secure_ota.c | $(BUILD)
	$(ARM_CC) $(CFLAGS) -c $< -o $@

$(BUILD)/secure_ota.o: $(BUILD)/secure_ota.c | $(BUILD)
	$(ARM_CC) $(CFLAGS) -c $< -o $@

$(BUILD)/bsp.o: bsp/bsp.c include/bsp.h | $(BUILD)
	$(ARM_CC) $(CFLAGS) -c $< -o $@

$(BUILD)/startup.o: bsp/startup.S | $(BUILD)
	$(ARM_CC) $(CFLAGS) -c $< -o $@

$(ELF): $(BUILD)/main.o $(BUILD)/secure_ota.o $(BUILD)/bsp.o $(BUILD)/startup.o bsp/linker.ld
	$(ARM_CC) $(CFLAGS) $(BUILD)/main.o $(BUILD)/secure_ota.o $(BUILD)/bsp.o $(BUILD)/startup.o $(LDFLAGS) -o $@

run: $(ELF)
	$(QEMU) $(QEMU_FLAGS)

clean:
	rm -rf $(BUILD)
