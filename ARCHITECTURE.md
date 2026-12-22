# MiniOS System Architecture

This document describes the design, subsystems, and boot execution flow of **MiniOS**, a minimal 32-bit x86 operating system.

---

## 1. System Overview & Layers

MiniOS operates entirely in **32-bit Protected Mode** on x86 architectures. It utilizes a monolithic kernel style, where all drivers, memory management, and filesystem services reside in the kernel space. Everything else, including the shell, the editor and the apps, runs as separate programs in user mode.

```text
        user mode     Shell, MiniEdit, Files, Clock, Snake, your programs (user/)
                      ──────── int 0x80 (syscall.c) ────────
        kernel mode   Desktop (desktop.c), windows (window.c), terminals (terminal.c)
                      Multitasking (task.c), program loader (program.c)
                      Files (filesystem.c): FAT16 (fat.c) or RAM (ramfs.c)
                      Memory: paging.c, memory.c (heap), pmm.c (pages)
                      Drivers: graphics, text screen, keyboard, mouse, timer, clock, disk
                      GDT, IDT, PIC, boot.asm
```

---

## 2. Boot Flow Sequence

The startup sequence progresses from bare metal (or emulator reset) to the desktop with a shell:

```mermaid
sequenceDiagram
    autonumber
    participant BIOS as BIOS/Firmware
    participant GRUB as GRUB Bootloader
    participant BootASM as boot.asm (Assembly Entry)
    participant KernelC as kernel.c (C Main Entry)
    participant Subsystems as Subsystems Init
    participant Desktop as desktop.c (Desktop Loop)

    BIOS->>GRUB: Load GRUB from ISO
    GRUB->>BootASM: Read Multiboot header & jump to _start
    activate BootASM
    Note over BootASM: Setup kernel stack pointer<br/>(GRUB leaves interrupts disabled)
    BootASM->>KernelC: Call kernel_main(magic, mbi)
    deactivate BootASM
    activate KernelC
    KernelC->>Subsystems: Initialize screen, memory, GDT, IDT, PIC, paging, tasks, drivers, & filesystem
    KernelC->>Desktop: Enable interrupts (sti), desktop_run()
    deactivate KernelC
    activate Desktop
    Note over Desktop: Open a terminal window with the shell program<br/>Loop forever: handle input, draw changes
    deactivate Desktop
```

1. **BIOS / GRUB**: The BIOS boots the system, finds the GRUB bootloader on the CD-ROM ISO. GRUB checks the Multiboot signatures inside our kernel binary, loads the executable segments into RAM at `1 MiB`, and jumps to the entry point `_start` in `boot.asm`.
2. **`boot/boot.asm`**: 
   - Defines the Multiboot header fields (magic, flags, checksum) and asks for a 1024x768 screen with 32-bit colour.
   - Establishes a 16 KiB stack area in the `.bss` section.
   - Sets the stack pointer `esp`. Interrupts are already disabled when GRUB hands over control.
   - Jumps to the C-entry point `kernel_main`.
3. **`kernel/kernel.c`**: Initializes terminal output first, prints the splash screen, and proceeds to install memory managers, descriptor tables, interrupt controllers, and hardware drivers in sequence.
4. **Desktop**: `desktop_run()` opens a terminal window and starts the shell in it. Without graphics it returns, and `kernel.c` keeps a shell running on the text screen.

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
| from `0xD0000000` | Graphics memory (kernel only) |

---

## 5. Hardware Drivers

### 5.1. Screen
- **Graphics** ([gfx.c](kernel/gfx.c)): GRUB sets the mode and passes the address of the pixels. The picture is put together in RAM first and only the changed parts are copied, so nothing flickers.
- **Text** ([screen.c](kernel/screen.c)): used if there is no graphics mode. Writes characters and colours to the VGA buffer at `0xB8000`, 80 columns × 25 rows. The 25th row is left unused to avoid a QEMU cropping bug on macOS.
- A kernel exception takes over the whole screen in both modes.

### 5.2. PS/2 Keyboard Driver
- Operates on hardware line **IRQ1** (vector 33).
- Uses standard US QWERTY Scan Code Set 1 mapping.
- Intercepts key-down and key-up events, updating Shift/Ctrl/Alt/CapsLock state, and passes keys to the desktop, or to the terminal in text mode.

### 5.3. PS/2 Mouse Driver
- Operates on hardware line **IRQ12** (vector 44) through the secondary PS/2 controller port.
- Initializes the mouse by sending configuration command bytes through port `0x64` and `0x60`.
- Extends the mouse to **IntelliMouse** 4-byte scroll wheel mode.
- Passes movement, the left button and the scroll wheel to the desktop.

### 5.4. Programmable Interval Timer (PIT)
- Fired by the system clock on hardware line **IRQ0** (vector 32).
- Configured to fire at a frequency of **100 Hz** (100 times per second).
- Increments a global uptime tick counter used for `task_sleep`, pseudo-random number seeding (`rand`), and uptime dashboard displays.

### 5.5. Real-Time Clock (RTC)
- Reads the date and time from the CMOS clock through ports `0x70` and `0x71`.
- QEMU keeps this clock in UTC by default. VirtualBox may use local time, depending on the VM's settings.
- MiniOS expects UTC and adds the time zone from the settings.

### 5.6. Power Off
- Restarts through the keyboard controller; if that does nothing, with a triple fault.
- Writes the ACPI soft-off value to the port used by QEMU (`0x604`), then the one used by VirtualBox (`0x4004`).
- If neither works, the CPU is halted with a message.

### 5.7. Hard Disk
- [ata.c](kernel/ata.c) uses the first hard disk on the two IDE channels, with 28-bit addresses.
- The disk controller moves the data itself (DMA) and sends IRQ 14 or 15 when it is done. Other programs run in the meantime.
- After an error the drive is reset and the command repeated. If DMA keeps failing or the controller has none, the CPU moves the data (PIO), which is much slower.

### 5.8. PCI
- [pci.c](kernel/pci.c) finds devices by their class through ports `0xCF8` and `0xCFC`. The disk and sound drivers use it.

### 5.9. Sound
- [sound.c](kernel/sound.c) drives an AC'97 card at 48000 Hz, 16 bits, stereo. Without a card, programs get an error and go on.
- The card reads a ring of 32 buffers of 21 ms each. The timer keeps three of them filled, so a sound starts after about 60 ms.
- Up to 4 programs can play at once; their samples are added together.

---

## 6. Filesystem

[filesystem.c](kernel/filesystem.c) offers the `fs_*` functions and passes the work to one of two backends, chosen at boot:

- **FAT16** ([fat.c](kernel/fat.c)) if the disk holds that format. The whole disk is one filesystem, without a partition table. Long names are supported, upper and lower case count as the same, and Linux can read the disk. MiniOS never formats a disk.
- **RAM** ([ramfs.c](kernel/ramfs.c)) otherwise. Files are lost at power off.

The FAT is kept in memory, and neighbouring clusters are moved with one disk command.

Only one task at a time may use the filesystem (`fs_lock`), because others run while the disk is busy.

Limits: 63 characters for a whole path; the top directory `/` of a new disk holds 512 entries (long names use several), other directories grow as needed. A file must fit in free RAM to be opened by a program.

Saving writes the new contents to free space first and then switches the file over to them, so losing power leaves either the old or the new version. It can leave unused space marked as taken; `fsck.fat -a disk/minios.img` on Linux gets it back.

Moving and renaming only write a new directory entry and then delete the old one; the contents stay where they are. If power is lost in between, both names exist. Delete neither in MiniOS: they share the same contents. Copy one to a safe place and run `fsck.fat`.

---

## 7. Multitasking and Programs

- **Tasks** ([task.c](kernel/task.c)): task 0 is the kernel itself, which runs the desktop. Programs are tasks 1 to 15. The timer switches between programs 100 times per second, so none can block the others. Kernel code is only switched away from when it waits, which avoids locks everywhere but in the filesystem.
- **Loading** ([program.c](kernel/program.c)): programs are ELF files linked at `0x80000000`. The loader checks the file, copies it to new pages and passes the arguments to `main()`. A copy of every program is also built into the kernel, so the shell starts even if the disk is empty or damaged.
- **System calls** ([syscall.c](kernel/syscall.c), list in [syscall.h](include/syscall.h)): number in `EAX`, arguments in `EBX`, `ECX`, `EDX`, `ESI`, then `int 0x80`. Every address is checked against the program's own pages.
- **The shell** ([user/shell.c](user/shell.c)) is a program like any other. If it crashes or is killed, the kernel starts a new one in the same terminal.
- **Tab key** ([user/complete.c](user/complete.c)): names can have spaces, so it first tries everything after the command as one name, then without the first word of that, and so on. Upper and lower case only matter if a name fits exactly.
- **Width of a terminal** ([terminal.c](kernel/terminal.c)): each row remembers whether its text goes on in the next one. When the width changes, these rows are put together and divided again, in the history as well. The cursor stays at the same letter. Full-screen programs draw themselves again instead.

---

## 8. Desktop

- **Terminals** ([terminal.c](kernel/terminal.c)): each starts with 80 × 24 characters and has 200 lines of scrollback and its own waiting keys. Resizing the window changes the number of characters. Keys go to its shell or to the program in its foreground. Ctrl+C ends that program, unless text is selected.
- **Windows** ([window.c](kernel/window.c)): up to 16, at most 4 per program. A window shows a terminal or a picture. A program draws in its own memory and passes the result to the kernel, so it can never draw outside its window.
- **Desktop** ([desktop.c](kernel/desktop.c)): interrupts only queue key presses and mouse movements. Movements in a row become one, but never across a click. Task 0 handles the queue, sends events to the front window and draws what changed, at most 50 times per second.
- **Icons** ([icons.c](kernel/icons.c)): drawn on the background, behind all windows. The filesystem counts changes, so the desktop reads `/desktop` again only after something was created, deleted or moved. If another task is using the filesystem, it tries again later instead of waiting. For a file, it starts `/bin/open`, which chooses the program ([user/open_path.c](user/open_path.c)); Files uses the same code.
- **Places of icons**: a grid. Once an icon has been moved, all places are kept in `/icons.txt`, a plain text file. New files get the first free cell.
- **Dragging files** ([drag.c](kernel/drag.c)): the program passes the paths to the kernel, which draws their names at the pointer. The window below gets events and moves the files itself when they are dropped. On the desktop and its icons, `/bin/drop` does that, because the desktop must not wait for the disk. Both use [user/dropped.c](user/dropped.c). It stops when a name is taken and goes on after the user has answered. When a copy replaces a file, the copy is made first, then the old file goes to the trash.
- **Unsaved work**: programs tell the kernel when they have some ([task.c](kernel/task.c)). Powering off then fails unless the caller insists; the desktop asks the user first.
- **Resizing**: only windows whose program allows it. The program gets an event with the new size, then draws a new picture.
- **Clipboard** ([clipboard.c](kernel/clipboard.c)): one text of up to 1 MB, kept in the kernel for all programs.
- **Closing**: a program gets an event and decides itself. If it has not read that event when the close button is clicked again, it is stopped. Closing a terminal stops all programs in it; if one of them has unsaved work, the desktop asks first.
- **Settings** ([settings.c](kernel/settings.c)): volume, time zone and colours. The kernel reads them from `/settings.txt` at boot and writes them there when the Settings app changes them. The file is plain text; lines that make no sense are ignored.
- **Command history** ([shell.c](user/shell.c)): each command is added to `/history.txt` before it runs, and a new shell reads the last 50. If the file is over 8 KB then, it is written again with only these.
- **Pictures** ([user/image.c](user/image.c)): reads PNG, JPEG and BMP in the program, not in the kernel, so a damaged file can only crash the viewer. Pictures over 2 million pixels are averaged down while they are read.
- **Desktop background**: a program scales the picture to the size of the screen, gives the pixels to the kernel and saves them as `/wallpaper.bmp`. At boot, the desktop starts `/bin/wallpaper`, which reads that file again. The kernel never reads picture files.
- **Screenshots** ([user/screenshot.c](user/screenshot.c)): the desktop starts this program for the Print Screen key. The kernel draws the whole screen once without the mouse pointer and copies the pixels to the program, which writes the BMP file.
- **Trash** ([user/trash.c](user/trash.c)): deleting in Files moves to `/trash`. The file `/trash/.places` holds the old path of each entry and is written before the move, so nothing gets there without one.
- **Undo** ([user/history.c](user/history.c), [undo.c](kernel/undo.c)): each change is a short text with its steps: what was moved where, and what is new. The kernel only keeps the last 20 of them, so that all windows share one list. A program takes the last one and does the steps backwards. Copies and new folders go to the trash, so undo never deletes anything for good. What undo does is recorded in the same way in a second list, which is all that redo needs. A new change empties that list.
- **Word wrap in Notepad** ([notepad.c](user/notepad.c)): only the display is divided, the file is not changed. A row ends after its last space or tab; a word that is longer than the window is cut.
- **Undo in Notepad** ([notepad.c](user/notepad.c)): each change keeps the text that is not there at the moment. Undo and redo are the same step: both texts change places. "Replace all" is a single change.
- **Copying** ([user/lib.c](user/lib.c)): files are copied in pieces of 256 KB. After each piece, the program can show its progress or stop; then the unfinished copy is deleted.
- **Menus** ([menu.c](lib/menu.c)): the desktop and the programs use the same code. The desktop draws its menu on top of all windows; a program draws one inside its own window.
- **Files** ([user/files.c](user/files.c)): copying puts the paths into the shared clipboard, so it works between two windows. Moving stops at the first file whose name is taken; nothing is replaced. The date of a file comes with its size from the filesystem. Programs pass the size of the structure they know, so older programs on a disk still work.
- **Calculator** ([user/calculator.c](user/calculator.c)): the kernel does not save the floating-point registers, so numbers are arrays of decimal digits ([user/decimal.c](user/decimal.c)).
- **Paint** ([user/paint.c](user/paint.c)): keeps a second copy of the picture. When the mouse button is released, the pixels that changed are taken from there and stored, so each step can be undone.
- **Little RAM**: if the desktop would leave less than 2 MB for programs, a single full-screen terminal is used instead.
