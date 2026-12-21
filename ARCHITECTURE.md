# MiniOS System Architecture

This document describes the design, subsystems, and boot execution flow of **MiniOS**, a minimal 32-bit x86 operating system.

---

## 1. System Overview & Layers

MiniOS operates entirely in **32-bit Protected Mode** on x86 architectures. It utilizes a monolithic kernel style, where all drivers, memory management, and filesystem services reside in the kernel space.

```text
┌───────────────────────────────────────────┐
│              User applications            │
│            (Command-Line Shell)           │
├───────────────────────────────────────────┤
│            System Services Layer          │
│        (MiniEdit, File Manager, Todo)     │
├───────────────────────────────────────────┤
│                 MiniFS                    │
│      (Hierarchical In-Memory Filesystem)  │
├───────────────────────────────────────────┤
│         Memory & Heap Management          │
│       (Block-List Allocator / malloc)     │
├───────────────────────────────────────────┤
│              Hardware Drivers             │
│    (VGA Screen, Keyboard, Mouse, Timer)   │
├───────────────────────────────────────────┤
│          Descriptor Tables (GDT/IDT)      │
│          and PIC IRQ Interrupt Controller │
├───────────────────────────────────────────┤
│         Multiboot Kernel (boot.asm)       │
└───────────────────────────────────────────┘
```

---

## 2. Boot Flow Sequence

The startup sequence progresses from bare metal (or emulator reset) to the command-line shell:

```mermaid
sequenceDiagram
    autonumber
    participant BIOS as BIOS/Firmware
    participant GRUB as GRUB Bootloader
    participant BootASM as boot.asm (Assembly Entry)
    participant KernelC as kernel.c (C Main Entry)
    participant Subsystems as Subsystems Init
    participant Shell as shell.c (Shell Loop)

    BIOS->>GRUB: Load GRUB from ISO
    GRUB->>BootASM: Read Multiboot header & jump to _start
    activate BootASM
    Note over BootASM: Setup kernel stack pointer<br/>(GRUB leaves interrupts disabled)
    BootASM->>KernelC: Call kernel_main(magic, mbi)
    deactivate BootASM
    activate KernelC
    KernelC->>Subsystems: Initialize screen, heap memory, GDT, IDT, PIC, timer, drivers, & filesystem
    KernelC->>Shell: Start interactive shell shell_run()
    deactivate KernelC
    activate Shell
    Note over Shell: Enable interrupts (sti)<br/>Loop forever parsing input
    deactivate Shell
```

1. **BIOS / GRUB**: The BIOS boots the system, finds the GRUB bootloader on the CD-ROM ISO. GRUB checks the Multiboot signatures inside our kernel binary, loads the executable segments into RAM at `1 MiB`, and jumps to the entry point `_start` in `boot.asm`.
2. **`boot/boot.asm`**: 
   - Defines the Multiboot header fields (magic, flags, checksum).
   - Establishes a 16 KiB stack area in the `.bss` section.
   - Sets the stack pointer `esp`. Interrupts are already disabled when GRUB hands over control.
   - Jumps to the C-entry point `kernel_main`.
3. **`kernel/kernel.c`**: Initializes terminal output first, prints the splash screen, and proceeds to install memory managers, descriptor tables, interrupt controllers, and hardware drivers in sequence.
4. **Shell Execution**: Triggers the interactive shell, enabling CPU interrupts (`sti`) to accept hardware keyboard and mouse input.

---

## 3. Core Kernel Subsystems

### 3.1. Descriptor Tables & Interrupts
- **Global Descriptor Table (GDT)** ([gdt.c](kernel/gdt.c)): Sets up three segment descriptors using a flat memory layout model where segments span the entire 4 GiB address space:
  - **Null Descriptor** (Selector `0x00`)
  - **Kernel Code Segment** (Selector `0x08`, base `0`, limit `0xFFFFFFFF`, Ring 0, Read/Execute)
  - **Kernel Data Segment** (Selector `0x10`, base `0`, limit `0xFFFFFFFF`, Ring 0, Read/Write)
- **Interrupt Descriptor Table (IDT)** ([idt.c](kernel/idt.c)): Contains 256 interrupt gates. It registers stubs for 32 processor exceptions (vectors `0-31`) and 16 hardware interrupts (vectors `32-47`).
- **Programmable Interrupt Controller (PIC)** ([pic.c](kernel/pic.c)): Remaps the dual 8259A PIC chips. By default, IBM-compatible PCs map hardware interrupts IRQ 0-7 to CPU vectors 8-15 (conflicting with CPU exceptions like Double Faults). MiniOS remaps IRQ 0-7 to vector numbers 32-39 and IRQ 8-15 to vector numbers 40-47.

---

## 4. Memory Management

MiniOS implements a **Block-List Heap Allocator** inside [memory.c](kernel/memory.c).

```text
Heap Region: Static array in the kernel .bss section (memory.c)
Heap Size  : 256 KiB (262,144 bytes)

Block Header Structure:
┌─────────────────┬─────────────────┬─────────────────────────┐
│ size_t size     │ int free        │ struct block *next      │
└─────────────────┴─────────────────┴─────────────────────────┘
```

- **Initialization**: Carves out a fixed `256 KiB` heap buffer. The entire buffer starts as a single block marked as `free = 1`. No subsystem allocates from the heap yet.
- **`kmalloc(size)`**: Walks the linked list of blocks. It looks for the first block where `free == 1` and `size >= requested_size` (First-Fit). If the block size exceeds the request + header size, the block is split into two, leaving the remainder free.
- **`kfree(ptr)`**: Locates the header corresponding to the pointer, marks the block `free = 1`, and walks the list to coalesce adjacent free blocks to prevent memory fragmentation.

---

## 5. Hardware Drivers

### 5.1. VGA Screen Driver
- Maps directly to the memory-mapped physical text buffer at address `0xB8000`.
- The screen resolution is standard **80 columns × 25 rows**.
- Each character cell occupies 2 bytes:
  - Byte 0: ASCII character value.
  - Byte 1: Attribute byte containing foreground and background colors (4 bits each).
- Auto-scrolls the screen by shifting rows upwards when the cursor passes the 24th row (the 25th row is left unused to avoid a QEMU cropping bug on macOS).

### 5.2. PS/2 Keyboard Driver
- Operates on hardware line **IRQ1** (vector 33).
- Uses standard US QWERTY Scan Code Set 1 mapping.
- Intercepts key-down and key-up events, updating Shift/CapsLock state, and stores characters in a ring buffer.
- Features command-history scanning inside shell prompts via Up/Down arrow keys.

### 5.3. PS/2 Mouse Driver
- Operates on hardware line **IRQ12** (vector 44) through the secondary PS/2 controller port.
- Initializes the mouse by sending configuration command bytes through port `0x64` and `0x60`.
- Extends the mouse to **IntelliMouse** 4-byte scroll wheel mode.
- Intercepts scroll-wheel movements to trigger scrollback features on the console.

### 5.4. Programmable Interval Timer (PIT)
- Fired by the system clock on hardware line **IRQ0** (vector 32).
- Configured to fire at a frequency of **100 Hz** (100 times per second).
- Increments a global uptime tick counter used for CPU delays (`timer_wait`), pseudo-random number seeding (`rand`), and uptime dashboard displays.

### 5.5. Real-Time Clock (RTC)
- Reads the date and time from the CMOS clock through ports `0x70` and `0x71`.
- QEMU keeps this clock in UTC by default. VirtualBox may use local time, depending on the VM's settings.

### 5.6. Power Off
- Writes the ACPI soft-off value to the port used by QEMU (`0x604`), then the one used by VirtualBox (`0x4004`).
- If neither works, the CPU is halted with a message.

---

## 6. MiniFS (In-Memory Filesystem)

MiniFS is an custom, hierarchical in-memory filesystem implemented in [filesystem.c](kernel/filesystem.c).

- **Structure**: 
  - Supports up to **32 file/directory slots**.
  - Pathnames are stored as absolute paths (e.g. `/root/notes.txt`).
  - Max path length: **63 characters** (the full path, not just the name).
  - Max file capacity: **256 bytes** of raw text data.
- **Directories**: Directories are special slots marked with `is_dir = 1`. Paths are resolved relative to a global state variable `current_dir` maintained by the shell.
- **Persistence**: Because the files are stored in a static array in the kernel's RAM memory, all filesystem states are volatile and reset upon system reboot.
