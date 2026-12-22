# ============================================================================
# MiniOS Makefile
#
# Purpose : Builds the MiniOS kernel from C and Assembly sources using the
#           i686-elf cross-compiler, then creates a bootable ISO with GRUB.
#
# Targets:
#   make         — build iso/minios.iso and the programs in user/
#   make iso     — only the ISO
#   make run     — build and launch in QEMU
#   make clean   — remove all build output (keeps the disk)
#   make disk    — create the disk image if needed, update its programs
#   make newdisk — replace the disk with an empty one (deletes your files!)
#   make debug   — launch in QEMU with GDB stub on port 1234
#   make test    — boot in QEMU without a window and check the shell
#
# Options:
#   RAM=128M     — memory given to the virtual machine (default 32M)
#   DISK=256M    — size of a new disk, 16M to 2047M (default 64M)
#   SOUND=none   — QEMU sound driver, normally found automatically
#
# Requirements (install via bootstrap.sh):
#   i686-elf-gcc   cross-compiler (on Linux the system gcc also works)
#   i686-elf-ld    cross-linker
#   nasm           assembler
#   qemu-system-i386 (or x86_64)
#   grub-mkrescue + xorriso
#   mkfs.fat (dosfstools) + mtools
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

# Hard disk, kept between runs. The size only matters when it is created.
DISK     ?= 64M
DISK_IMG := disk/minios.img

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
    -fno-strict-aliasing\
    -m32                \
    -march=i686         \
    -ffunction-sections \
    -fdata-sections     \
    -mgeneral-regs-only \
    -MMD -MP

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
    kernel/terminal.c   \
    kernel/clipboard.c  \
    kernel/screen.c     \
    kernel/gfx.c        \
    kernel/window.c     \
    kernel/desktop.c    \
    kernel/icons.c      \
    kernel/drag.c       \
    kernel/pmm.c        \
    kernel/memory.c     \
    kernel/gdt.c        \
    kernel/idt.c        \
    kernel/pic.c        \
    kernel/timer.c      \
    kernel/undo.c       \
    kernel/rtc.c        \
    kernel/settings.c   \
    kernel/power.c      \
    kernel/keyboard.c   \
    kernel/mouse.c      \
    kernel/pci.c        \
    kernel/sound.c      \
    kernel/ata.c        \
    kernel/fat.c        \
    kernel/ramfs.c      \
    kernel/filesystem.c \
    kernel/paging.c     \
    kernel/task.c       \
    kernel/syscall.c    \
    kernel/program.c

# Shared by the kernel and the programs
LIB_SRCS := \
    lib/string.c        \
    lib/format.c        \
    lib/path.c          \
    lib/font.c          \
    lib/draw.c          \
    lib/menu.c

# Every user/<name>.c except the libraries becomes the program /bin/<name>
PROGRAMS := $(filter-out lib window image picture trash decimal open_path dropped history complete properties,$(patsubst user/%.c,%,$(wildcard user/*.c)))

# --------------------------------------------------------------------------
# Object files
# --------------------------------------------------------------------------
ASM_OBJS := $(patsubst %.asm,  $(BUILD_DIR)/%.o, $(ASM_SRCS))
C_OBJS   := $(patsubst %.c,    $(BUILD_DIR)/%.o, $(C_SRCS))
LIB_OBJS := $(patsubst %.c,    $(BUILD_DIR)/%.o, $(LIB_SRCS))
ALL_OBJS := $(ASM_OBJS) $(C_OBJS) $(LIB_OBJS) $(BUILD_DIR)/builtin.o

USER_LIB  := $(BUILD_DIR)/user/crt0.o $(BUILD_DIR)/user/lib.o $(BUILD_DIR)/user/window.o \
             $(BUILD_DIR)/user/image.o $(BUILD_DIR)/user/picture.o \
             $(BUILD_DIR)/user/trash.o $(BUILD_DIR)/user/decimal.o \
             $(BUILD_DIR)/user/open_path.o $(BUILD_DIR)/user/dropped.o \
             $(BUILD_DIR)/user/history.o \
             $(BUILD_DIR)/user/complete.o $(BUILD_DIR)/user/properties.o $(LIB_OBJS)
USER_BINS := $(PROGRAMS:%=$(BUILD_DIR)/bin/%)

KERNEL_ELF := $(BUILD_DIR)/kernel.elf
KERNEL_BIN := $(BUILD_DIR)/kernel.bin

# --------------------------------------------------------------------------
# Default target
# --------------------------------------------------------------------------
.PHONY: all
all: iso programs

.PHONY: programs
programs: $(USER_BINS)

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
$(BUILD_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	@echo "  [CC]   $<"
	@$(CC) $(CFLAGS) -c $< -o $@

# --------------------------------------------------------------------------
# Programs
# --------------------------------------------------------------------------
$(BUILD_DIR)/bin/%: $(BUILD_DIR)/user/%.o $(USER_LIB) user/user.ld
	@mkdir -p $(dir $@)
	@echo "  [LD]   $@"
	@$(LD) -T user/user.ld -melf_i386 -s --gc-sections -o $@ $(USER_LIB) $<

# The table of programs that are part of the kernel file (kernel/program.c)
$(BUILD_DIR)/builtin.asm: $(USER_BINS) Makefile
	@{ echo 'global builtin_programs'; \
	   echo 'section .rodata'; \
	   echo 'align 4'; \
	   echo 'builtin_programs:'; \
	   $(foreach p,$(PROGRAMS),echo 'dd name_$(p), data_$(p), end_$(p) - data_$(p)';) \
	   echo 'dd 0, 0, 0'; \
	   $(foreach p,$(PROGRAMS),echo 'name_$(p): db "$(p)", 0'; echo 'align 4'; \
	       echo 'data_$(p): incbin "$(BUILD_DIR)/bin/$(p)"'; echo 'end_$(p):';) \
	   echo 'section .note.GNU-stack noalloc noexec nowrite progbits'; } > $@

$(BUILD_DIR)/builtin.o: $(BUILD_DIR)/builtin.asm
	@echo "  [NASM] $<"
	@$(NASM) $(NASMFLAGS) $< -o $@

.SECONDARY: $(USER_LIB) $(PROGRAMS:%=$(BUILD_DIR)/user/%.o)

# --------------------------------------------------------------------------
# Assemble ASM sources
# --------------------------------------------------------------------------
$(BUILD_DIR)/%.o: %.asm
	@mkdir -p $(dir $@)
	@echo "  [NASM] $<"
	@$(NASM) $(NASMFLAGS) $< -o $@

# --------------------------------------------------------------------------
# Run in QEMU
# --------------------------------------------------------------------------
QEMU_MACHINE = -cdrom $(ISO_DIR)/minios.iso -boot d -m $(RAM) -vga std \
               -drive file=$(DISK_IMG),format=raw,if=ide,index=0,media=disk \
               -audiodev $(SOUND),id=sound -device AC97,audiodev=sound

SOUND ?= $(shell tools/sound_driver.sh $(QEMU))

.PHONY: run
run: iso disk
	@echo "  [QEMU] Booting MiniOS..."
	@$(QEMU) $(QEMU_MACHINE) -serial stdio $(QEMU_DISPLAY)

# --------------------------------------------------------------------------
# Hard disk image
# --------------------------------------------------------------------------
.PHONY: disk newdisk
disk: $(DISK_IMG).programs

# Put new versions of the programs in /bin, leaving all other files alone
$(DISK_IMG).programs: $(USER_BINS) | $(DISK_IMG)
	@echo "  [DISK] Copying programs to /bin..."
	@tools/install_programs.sh $(DISK_IMG) $(USER_BINS)
	@touch $@

$(DISK_IMG):
	@echo "  [DISK] Creating $(DISK_IMG) ($(DISK))..."
	@mkdir -p $(dir $@)
	@tools/make_disk.sh $@ $(DISK)

newdisk:
	@mkdir -p $(dir $(DISK_IMG))
	@rm -f $(DISK_IMG).new
	@tools/make_disk.sh $(DISK_IMG).new $(DISK)
	@mv -f $(DISK_IMG).new $(DISK_IMG)
	@rm -f $(DISK_IMG).programs
	@$(MAKE) --no-print-directory disk

# --------------------------------------------------------------------------
# Test: boot without a window, type commands, check the replies
# --------------------------------------------------------------------------
.PHONY: test
test: iso programs
	@python3 tests/boot_test.py $(ISO_DIR)/minios.iso $(QEMU) $(BUILD_DIR)/bin $(KERNEL_ELF)

# --------------------------------------------------------------------------
# Debug: QEMU with GDB stub
# --------------------------------------------------------------------------
.PHONY: debug
debug: iso disk
	@echo "  [QEMU] Debug mode — GDB on port 1234"
	@echo "         Connect with: gdb build/kernel.elf"
	@echo "         Then:         target remote :1234"
	@$(QEMU) $(QEMU_MACHINE) $(QEMU_DISPLAY) \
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

# Header dependencies written by the compiler
-include $(C_OBJS:.o=.d) $(LIB_OBJS:.o=.d) $(wildcard $(BUILD_DIR)/user/*.d)
