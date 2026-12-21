# ============================================================================
# MiniOS Makefile
#
# Purpose : Builds the MiniOS kernel from C and Assembly sources using the
#           i686-elf cross-compiler, then creates a bootable ISO with GRUB.
#
# Targets:
#   make         — build iso/minios.iso
#   make iso     — same as above
#   make run     — build and launch in QEMU
#   make clean   — remove all build output
#   make debug   — launch in QEMU with GDB stub on port 1234
#   make test    — boot in QEMU without a window and check the shell
#
# Options:
#   RAM=128M     — memory given to the virtual machine (default 32M)
#
# Requirements (install via bootstrap.sh):
#   i686-elf-gcc   cross-compiler (on Linux the system gcc also works)
#   i686-elf-ld    cross-linker
#   nasm           assembler
#   qemu-system-i386 (or x86_64)
#   grub-mkrescue + xorriso
# ============================================================================

# --------------------------------------------------------------------------
# Toolchain
# --------------------------------------------------------------------------
UNAME_S  := $(shell uname -s)

# Prefer the i686-elf cross-compiler. On Linux, fall back to Ubuntu's i686
# package (needed on ARM machines) and then to the system compiler.
CROSS    := i686-elf-
ifeq ($(UNAME_S),Linux)
ifeq ($(shell command -v i686-elf-gcc 2>/dev/null),)
    CROSS := $(if $(shell command -v i686-linux-gnu-gcc 2>/dev/null),i686-linux-gnu-)
endif
endif

CC       := $(CROSS)gcc
LD       := $(CROSS)ld
NASM     := nasm

# Memory for the virtual machine, e.g. make run RAM=128M
RAM      ?= 32M

# Homebrew installs GRUB tools as i686-elf-grub-mkrescue on macOS
GRUB_MKRESCUE := $(shell command -v i686-elf-grub-mkrescue 2>/dev/null || \
                          command -v grub-mkrescue 2>/dev/null || \
                          echo grub-mkrescue)

QEMU     := $(shell command -v qemu-system-i386 2>/dev/null || \
                     command -v qemu-system-x86_64 2>/dev/null || \
                     echo qemu-system-i386)

# Set appropriate QEMU display flags for the host OS
ifeq ($(UNAME_S),Darwin)
    QEMU_DISPLAY := -display cocoa,zoom-to-fit=on
else
    QEMU_DISPLAY := 
endif

# --------------------------------------------------------------------------
# Directories
# --------------------------------------------------------------------------
BUILD_DIR := build
ISO_DIR   := iso

# --------------------------------------------------------------------------
# Compiler / Assembler flags
# --------------------------------------------------------------------------
CFLAGS := \
    -std=c99            \
    -ffreestanding      \
    -O2                 \
    -Wall               \
    -Wextra             \
    -Iinclude           \
    -fno-stack-protector\
    -fno-pie            \
    -m32

NASMFLAGS := -f elf32

LDFLAGS := \
    -T linker.ld        \
    -melf_i386          \
    --oformat=elf32-i386

# --------------------------------------------------------------------------
# Source files
# --------------------------------------------------------------------------
ASM_SRCS := \
    boot/boot.asm       \
    boot/interrupts.asm

C_SRCS := \
    kernel/kernel.c     \
    kernel/screen.c     \
    kernel/memory.c     \
    kernel/gdt.c        \
    kernel/idt.c        \
    kernel/pic.c        \
    kernel/timer.c      \
    kernel/rtc.c        \
    kernel/power.c      \
    kernel/keyboard.c   \
    kernel/mouse.c      \
    kernel/editor.c     \
    kernel/shell.c      \
    kernel/filesystem.c

# --------------------------------------------------------------------------
# Object files
# --------------------------------------------------------------------------
ASM_OBJS := $(patsubst %.asm,  $(BUILD_DIR)/%.o, $(ASM_SRCS))
C_OBJS   := $(patsubst %.c,    $(BUILD_DIR)/%.o, $(C_SRCS))
ALL_OBJS := $(ASM_OBJS) $(C_OBJS)

KERNEL_ELF := $(BUILD_DIR)/kernel.elf
KERNEL_BIN := $(BUILD_DIR)/kernel.bin

# --------------------------------------------------------------------------
# Default target
# --------------------------------------------------------------------------
.PHONY: all
all: iso

# --------------------------------------------------------------------------
# Build the ISO
# --------------------------------------------------------------------------
.PHONY: iso
iso: $(ISO_DIR)/minios.iso

$(ISO_DIR)/minios.iso: $(KERNEL_BIN) grub/grub.cfg
	@echo "  [ISO]  Building bootable ISO..."
	@mkdir -p $(BUILD_DIR)/iso/boot/grub
	@cp $(KERNEL_BIN) $(BUILD_DIR)/iso/boot/kernel.bin
	@cp grub/grub.cfg $(BUILD_DIR)/iso/boot/grub/grub.cfg
	@mkdir -p $(ISO_DIR)
	@$(GRUB_MKRESCUE) -o $(ISO_DIR)/minios.iso $(BUILD_DIR)/iso 2>$(BUILD_DIR)/iso.log || \
	    { cat $(BUILD_DIR)/iso.log; rm -f $(ISO_DIR)/minios.iso; exit 1; }
	@echo "  [ISO]  Created: $(ISO_DIR)/minios.iso"

# --------------------------------------------------------------------------
# Link the kernel ELF
# --------------------------------------------------------------------------
$(KERNEL_ELF): $(ALL_OBJS) linker.ld
	@echo "  [LD]   Linking kernel ELF..."
	@$(LD) $(LDFLAGS) -o $@ $(ALL_OBJS)

# --------------------------------------------------------------------------
# Strip to flat binary (GRUB Multiboot works with ELF directly, but
# providing the ELF is cleaner; keep .bin as an alias target)
# --------------------------------------------------------------------------
$(KERNEL_BIN): $(KERNEL_ELF)
	@cp $(KERNEL_ELF) $(KERNEL_BIN)
	@echo "  [BIN]  kernel.bin ready"

# --------------------------------------------------------------------------
# Compile C sources
# --------------------------------------------------------------------------
$(BUILD_DIR)/kernel/%.o: kernel/%.c
	@mkdir -p $(dir $@)
	@echo "  [CC]   $<"
	@$(CC) $(CFLAGS) -c $< -o $@

# --------------------------------------------------------------------------
# Assemble ASM sources
# --------------------------------------------------------------------------
$(BUILD_DIR)/boot/%.o: boot/%.asm
	@mkdir -p $(dir $@)
	@echo "  [NASM] $<"
	@$(NASM) $(NASMFLAGS) $< -o $@

# --------------------------------------------------------------------------
# Run in QEMU
# --------------------------------------------------------------------------
.PHONY: run
run: iso
	@echo "  [QEMU] Booting MiniOS..."
	@$(QEMU) -cdrom $(ISO_DIR)/minios.iso -m $(RAM) -serial stdio \
	         -vga std \
	         $(QEMU_DISPLAY)

# --------------------------------------------------------------------------
# Test: boot without a window, type commands, check the replies
# --------------------------------------------------------------------------
.PHONY: test
test: iso
	@python3 tests/boot_test.py $(ISO_DIR)/minios.iso $(QEMU)

# --------------------------------------------------------------------------
# Debug: QEMU with GDB stub
# --------------------------------------------------------------------------
.PHONY: debug
debug: iso
	@echo "  [QEMU] Debug mode — GDB on port 1234"
	@echo "         Connect with: gdb build/kernel.elf"
	@echo "         Then:         target remote :1234"
	@$(QEMU) -cdrom $(ISO_DIR)/minios.iso -m $(RAM) \
	         -vga std \
	         $(QEMU_DISPLAY) \
	         -d int,cpu_reset \
	         -s -S

# --------------------------------------------------------------------------
# Clean
# --------------------------------------------------------------------------
.PHONY: clean
clean:
	@echo "  [CLN]  Removing build output..."
	@rm -rf $(BUILD_DIR) $(ISO_DIR)
	@echo "  [CLN]  Done."
