# MiniOS System Architecture

This document describes the design, subsystems, and boot execution flow of **MiniOS**, a minimal 32-bit x86 operating system.

---

## 1. System Overview & Layers

MiniOS operates entirely in **32-bit Protected Mode** on x86 architectures. It utilizes a monolithic kernel style, where all drivers, memory management, and filesystem services reside in the kernel space. Programs run separately in user mode. The shell and the editor are still part of the kernel.

```text
        user mode     Programs from /bin (user/)
                      ──────── int 0x80 (syscall.c) ────────
        kernel mode   Shell, MiniEdit, file manager
                      Multitasking (task.c), program loader (program.c)
                      Files (filesystem.c): FAT16 (fat.c) or RAM (ramfs.c)
                      Memory: paging.c, memory.c (heap), pmm.c (pages)
                      Drivers: screen, keyboard, mouse, timer, clock, disk
                      GDT, IDT, PIC, boot.asm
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
    KernelC->>Subsystems: Initialize screen, memory, GDT, IDT, PIC, paging, tasks, drivers, & filesystem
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
- **Global Descriptor Table (GDT)** ([gdt.c](kernel/gdt.c)): Sets up six descriptors using a flat memory layout model where segments span the entire 4 GiB address space:
  - **Null Descriptor** (Selector `0x00`)
  - **Kernel Code Segment** (Selector `0x08`, base `0`, limit `0xFFFFFFFF`, Ring 0, Read/Execute)
  - **Kernel Data Segment** (Selector `0x10`, base `0`, limit `0xFFFFFFFF`, Ring 0, Read/Write)
  - **User Code and Data Segments** (Selectors `0x1B` and `0x23`, the same range, Ring 3)
  - **Task State Segment** (Selector `0x28`): tells the CPU which kernel stack to use when a program is interrupted
- **Interrupt Descriptor Table (IDT)** ([idt.c](kernel/idt.c)): Contains 256 interrupt gates. It registers stubs for 32 processor exceptions (vectors `0-31`) and 16 hardware interrupts (vectors `32-47`), and the system call gate (vector `0x80`), the only one programs may use. An exception in a program ends the program; one in the kernel stops the system with a report.
- **Programmable Interrupt Controller (PIC)** ([pic.c](kernel/pic.c)): Remaps the dual 8259A PIC chips. By default, IBM-compatible PCs map hardware interrupts IRQ 0-7 to CPU vectors 8-15 (conflicting with CPU exceptions like Double Faults). MiniOS remaps IRQ 0-7 to vector numbers 32-39 and IRQ 8-15 to vector numbers 40-47.

---

## 4. Memory Management

- **Pages** ([pmm.c](kernel/pmm.c)): GRUB passes a map of the machine's RAM. A bitmap records which 4 KiB pages are in use. RAM above 2 GB is ignored, because those addresses belong to programs.
- **Heap** ([memory.c](kernel/memory.c)): `kmalloc` serves small requests from 256 KiB blocks and gets more pages when they are full. Requests of 64 KiB or more get their own pages, which `kfree` returns at once.
- **Virtual memory** ([paging.c](kernel/paging.c)): every program has its own page directory. The kernel part is the same in all of them and closed to programs.

| Address | Use |
|---|---|
| `0x00000000` | Unmapped page, so NULL pointers are caught |
| `0x00100000` | Kernel; its code and constants are read-only |
| up to 2 GB | All RAM, at its physical address (kernel only) |
| `0x80000000` | Program code and data, then its heap |
| below `0xC0000000` | Program stack (64 KiB) |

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
- Intercepts key-down and key-up events, updating Shift/Ctrl/CapsLock state, and stores characters in a ring buffer.
- Features command-history scanning inside shell prompts via Up/Down arrow keys.

### 5.3. PS/2 Mouse Driver
- Operates on hardware line **IRQ12** (vector 44) through the secondary PS/2 controller port.
- Initializes the mouse by sending configuration command bytes through port `0x64` and `0x60`.
- Extends the mouse to **IntelliMouse** 4-byte scroll wheel mode.
- Intercepts scroll-wheel movements to trigger scrollback features on the console.

### 5.4. Programmable Interval Timer (PIT)
- Fired by the system clock on hardware line **IRQ0** (vector 32).
- Configured to fire at a frequency of **100 Hz** (100 times per second).
- Increments a global uptime tick counter used for `task_sleep`, pseudo-random number seeding (`rand`), and uptime dashboard displays.

### 5.5. Real-Time Clock (RTC)
- Reads the date and time from the CMOS clock through ports `0x70` and `0x71`.
- QEMU keeps this clock in UTC by default. VirtualBox may use local time, depending on the VM's settings.

### 5.6. Power Off
- Writes the ACPI soft-off value to the port used by QEMU (`0x604`), then the one used by VirtualBox (`0x4004`).
- If neither works, the CPU is halted with a message.

---

### 5.7. Hard Disk
- [ata.c](kernel/ata.c) uses the first hard disk on the two IDE channels, with 28-bit addresses and polling (PIO). It is simple but slow, and other tasks wait during a transfer.

---

## 6. Filesystem

[filesystem.c](kernel/filesystem.c) offers the `fs_*` functions and passes the work to one of two backends, chosen at boot:

- **FAT16** ([fat.c](kernel/fat.c)) if the disk holds that format. The whole disk is one filesystem, without a partition table. Long names are supported, upper and lower case count as the same, and Linux can read the disk. MiniOS never formats a disk.
- **RAM** ([ramfs.c](kernel/ramfs.c)) otherwise. Files are lost at power off.

Limits: 63 characters for a whole path; the top directory `/` of a new disk holds 512 entries (long names use several), other directories grow as needed. A file must fit in free RAM to be opened by the shell.

Saving writes the new contents to free space first and then switches the file over to them, so losing power leaves either the old or the new version. It can leave unused space marked as taken; `fsck.fat -a disk/minios.img` on Linux gets it back.

---

## 7. Multitasking and Programs

- **Tasks** ([task.c](kernel/task.c)): the shell is task 0, programs are tasks 1 to 15. The timer switches between programs 100 times per second, so none can block the others. Kernel code is only switched away from when it waits, which avoids locks.
- **Loading** ([program.c](kernel/program.c)): programs are ELF files linked at `0x80000000`. The loader checks the file, copies it to new pages and passes the arguments to `main()`.
- **System calls** ([syscall.c](kernel/syscall.c), list in [syscall.h](include/syscall.h)): number in `EAX`, arguments in `EBX`, `ECX`, `EDX`, `ESI`, then `int 0x80`. Every address is checked against the program's own pages.
- **Keyboard**: goes to the shell, or to the program running in the foreground. Ctrl+C ends that program.
