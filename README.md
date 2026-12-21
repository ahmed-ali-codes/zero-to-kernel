# MiniOS

A minimal, text-mode x86 operating system built from scratch in C99 and x86 Assembly.
Boots via GRUB 2 and runs inside the QEMU emulator.

**Author**: Ahmed Ali  
**Stack**: C99 + x86 Assembly (NASM) · GRUB 2 · QEMU  
**Target**: x86 (i686), 32-bit protected mode

---

<img width="1710" height="1107" alt="Screenshot 2026-06-12 at 7 02 02 AM" src="https://github.com/user-attachments/assets/eb545564-94e4-43a0-823f-59f94613b47b" />

---

## 📖 Project Documentation

For in-depth explanations of the system design, APIs, code standards, and testing procedures, please refer to the specialized documentation:

*   **[ARCHITECTURE.md](ARCHITECTURE.md)**: Details GDT/IDT tables, PIC remapping, memory, multitasking, system calls, drivers and the filesystem.
*   **[DEVELOPER_GUIDE.md](DEVELOPER_GUIDE.md)**: Setup the cross-compiler toolchain, build command lines, coding standards, and interactive GDB kernel debugging.
*   **[API_REFERENCE.md](API_REFERENCE.md)**: Developer documentation for the kernel modules and the system calls programs can use.
*   **[TESTING.md](TESTING.md)**: The automatic boot test and manual checklists.
*   **[CHANGELOG.md](CHANGELOG.md)**: Version history, tags, and features catalog from version `v0.1` up to the current release.

---

## Features

| Subsystem | Details |
|---|---|
| Bootloader | GRUB 2 (Multiboot spec) |
| Screen driver | VGA text buffer (0xB8000), 80×25, 16 colours, auto-scroll, printf |
| Memory | Uses all RAM up to 2 GB: page allocator plus a growing heap (kmalloc/kfree) |
| Memory protection | Paging; each program has its own memory and runs in user mode |
| Multitasking | Round-robin, 100 switches per second, up to 15 programs next to the shell |
| Programs | ELF files loaded from `/bin`, 10 system calls, sources in `user/` |
| Disk | IDE hard disk (PIO), first disk found |
| Filesystem | FAT16 with long names, readable from Linux; falls back to RAM without a disk |
| Interrupts | 32 CPU exceptions, 16 hardware IRQs (8259A remapped to 32-47), `int 0x80` |
| Keyboard | IRQ1, PS/2 scancode set 1, US QWERTY, Shift/CapsLock, Ctrl+C, Numpad digits and arrows (Numpad Enter and `/` not yet supported) |
| Mouse | IRQ12, PS/2 IntelliMouse, scroll wheel scrolls the terminal |
| Shell | 40+ commands (calculator, passgen, todo manager, notes) |
| Text Editor | Fullscreen editor (`MiniEdit`) with arrow-key cursor movement; ESC saves |

Known limits: paths up to 63 characters, no network, no sound, text mode only, one user. The shell itself is still part of the kernel.

---

## Project Structure

```
MiniOS/
├── boot/
│   ├── boot.asm          ; Multiboot header + stack + _start entry
│   └── interrupts.asm    ; ISR/IRQ assembly stubs + gdt_flush/idt_flush
├── kernel/
│   ├── kernel.c          ; kernel_main() — initialises all subsystems
│   ├── screen.c          ; VGA text mode driver
│   ├── pmm.c             ; Page allocator (which RAM is free)
│   ├── memory.c          ; Heap allocator + string/memory utilities
│   ├── paging.c          ; Virtual memory, one address space per program
│   ├── task.c            ; Multitasking
│   ├── syscall.c         ; System calls (int 0x80)
│   ├── program.c         ; ELF program loader
│   ├── gdt.c             ; Global Descriptor Table
│   ├── idt.c             ; Interrupt Descriptor Table + dispatchers
│   ├── pic.c             ; 8259A PIC driver
│   ├── timer.c           ; Programmable Interval Timer (PIT)
│   ├── rtc.c             ; CMOS real-time clock (date and time)
│   ├── power.c           ; Power off for QEMU and VirtualBox
│   ├── keyboard.c        ; PS/2 keyboard IRQ1 driver
│   ├── mouse.c           ; PS/2 IntelliMouse IRQ12 driver
│   ├── editor.c          ; MiniEdit text editor interface
│   ├── shell.c           ; Interactive command shell
│   ├── ata.c             ; IDE hard disk driver
│   ├── fat.c             ; FAT16 filesystem on the disk
│   ├── ramfs.c           ; Filesystem in RAM, used without a disk
│   └── filesystem.c      ; Common file functions on top of fat.c / ramfs.c
├── user/                 ; Programs for /bin and their small library
├── include/              ; Header files for all modules
├── grub/
│   └── grub.cfg          ; GRUB menu entry
├── tools/                ; Scripts that create and fill the disk image
├── tests/boot_test.py    ; Automatic boot test (runs on every push)
├── linker.ld             ; Linker script (kernel at 1 MiB)
├── Makefile              ; Build, clean, run, debug targets
├── bootstrap.sh          ; One-shot toolchain installer (Ubuntu/Debian, macOS)
└── README.md
```

---

## Quick Start

### 1. Install the toolchain

Run the install script. It works on Ubuntu/Debian and macOS:

```bash
./bootstrap.sh
```

*   **Ubuntu/Debian**: installs `gcc`, `make`, `nasm`, QEMU, the GRUB tools, `xorriso`, `mtools`, `dosfstools` and `python3` with `apt`. No cross-compiler is needed, but `i686-elf-gcc` is used if you have it.
*   **macOS**: installs `i686-elf-gcc`, `nasm`, `qemu`, `xorriso`, `mtools`, `dosfstools` and `grub-mkrescue` via Homebrew.

### 2. Build and run

```bash
make run
```

MiniOS will boot in a QEMU window and present a shell prompt. The virtual machine gets 32 MB of RAM; to change that:

```bash
make run RAM=128M
```

### Your disk

The first `make run` creates a 64 MB hard disk in `disk/minios.img`. Your files stay there between runs; `make clean` does not touch it.

```bash
make newdisk DISK=256M
```

creates an empty disk of another size (16M to 2047M) and **deletes the files on the old one**.

Copy a file from Linux to MiniOS while MiniOS is closed:

```bash
mcopy -i disk/minios.img notes.txt ::/root/
```

### VirtualBox

Not tested yet. VirtualBox needs the disk in its own format:

```bash
VBoxManage convertfromraw disk/minios.img minios.vdi --format VDI
```

Create a VM of type "Other/Unknown (32-bit)", attach `minios.vdi` to the **IDE** controller as primary master and `iso/minios.iso` as the CD drive, and boot from the CD.

### 3. Manual tool verification

```bash
gcc --version             # on macOS: i686-elf-gcc --version
nasm --version            # NASM 2.x or higher
qemu-system-i386 --version
grub-mkrescue --version
```

---

## Makefile Targets

| Target | Description |
|---|---|
| `make` | Build `iso/minios.iso` and the programs in `user/` |
| `make run` | Build everything, create the disk if needed and launch in QEMU |
| `make disk` | Create the disk if needed and update the programs in `/bin` |
| `make newdisk` | Replace the disk with an empty one (deletes your files) |
| `make test` | Boot in QEMU without a window, type commands and check the replies |
| `make debug` | QEMU with GDB stub on port 1234 |
| `make clean` | Remove all build output, but not the disk |

---

## Shell Commands

Once MiniOS boots, you'll see a `>` prompt. Available commands:

```text
cmds          — show this list
osinfo        — show OS info and author
cls           — clear the screen
wrt [text]    — print text back to screen
memo          — show RAM and heap usage
run [prog] [&]— run a program from /bin (& = in the background)
tasks         — list running programs
kill [id]     — stop a program
new [file]    — create a new file
edit [file]   — launch MiniEdit text editor
write [file]  — prompt for text and write it to the file
see [file]    — display file contents
laf           — list all files
del [file]    — permanently deletes a file
cpy [src][dst]— copy a file
mov [src][dst]— move a file into a directory
rename [s][n] — rename a file
look [file]   — check whether a file exists
mkd [dir]     — create a new directory
deld [dir]    — delete an empty directory
goto [dir]    — change current directory
wdir          — print working directory
hunt[file][w] — search word inside file
cnt [file]    — count words, lines, and bytes
top [file][n] — show the first n lines of a file
btm [file][n] — show the last n lines of a file
fm            — interactive file manager
flip          — flip a coin
dice          — roll a dice
date          — show the current date and time (UTC)
alive         — show CPU uptime
calc [expr]   — mathematical calculator (+, -, *, /)
color [color] — change terminal font color (red, green, blue, yellow, etc.)
history       — show last 10 commands run
todo [opts]   — list, add, complete, or clear todo list items
passgen [len] — generate random password strings
notes [opts]  — write, list, or view notes
sysinfo       — diagnostic dashboard
whoiam        — prints current active user (root)
rst           — triggers system soft reboot
bye           — powers off the virtual machine
disk          — where files are stored, size and free space
dtree         — prints nested folder hierarchy visual tree
ref [cmd]     — show help for one command
ver           — show the MiniOS version
splash        — show the welcome banner
```

### Example session

```
minios:/root> wrt hello from MiniOS
hello from MiniOS

minios:/root> new notes.txt
Created: /root/notes.txt

minios:/root> write notes.txt
Enter text: This is my first OS file
Written to /root/notes.txt (24 bytes)

minios:/root> laf
  notes.txt                 (24 bytes)
  1 item(s)

minios:/root> memo
RAM total : 32255 KB
RAM free  : 31148 KB
Heap used : 0 bytes

minios:/root> osinfo
  MiniOS v1.0
  Built by Ahmed Ali
  Stack: C99 + x86 Assembly, GRUB 2, QEMU

minios:/root> xyz
Unknown command: 'xyz'
Type 'cmds' for a list of commands.
```

---

## Programs

Type a program's name to run it, `run` to list all, and Ctrl+C to stop one. Add `&` to run it in the background.

| Program | What it does |
|---|---|
| `hello [name]` | Says hello |
| `counter [n]` | Counts to n, twice a second |
| `guess` | Guess-the-number game |
| `bigfile [file] [KB]` | Writes a large file and checks it |
| `spin` | Never ends; shows that multitasking works |
| `crash [how]` | Crashes on purpose; shows that memory protection works |

To write your own, add `user/name.c` with a normal `main()` and run `make run`. The available functions are in [user/lib.h](user/lib.h). See the [developer guide](DEVELOPER_GUIDE.md).

---

## Debugging

### Triple-fault / silent crash

```bash
make debug
# In another terminal:
gdb build/kernel.elf
(gdb) target remote :1234
(gdb) continue
```

Or add QEMU debug flags directly:

```bash
qemu-system-i386 -cdrom iso/minios.iso -d int,cpu_reset -no-reboot
```

### GDB tips

```gdb
(gdb) info registers          # all CPU registers
(gdb) x/10i $eip              # disassemble 10 instructions at EIP
(gdb) x/4xw 0x100000          # inspect memory at kernel load address
(gdb) break kernel_main        # set breakpoint
```

---

## Learning Milestones

| Version | Milestone |
|---|---|
| v0.1 | Bootable kernel — "proof of life" VGA write |
| v0.2 | Screen driver with colour, scroll, printf |
| v0.3 | GDT + IDT + PIC + PS/2 keyboard IRQ |
| v0.4 | Interactive shell with 4 commands |
| v0.5 | Heap allocator (kmalloc/kfree) + `mem` |
| v1.0 | In-memory filesystem + `create/write/read/ls` |
| next | All RAM, disk, multitasking, memory protection, programs |

---

## References

*   [OSDev Wiki](https://wiki.osdev.org) — The definitive beginner reference
*   [James Molloy's Kernel Dev Tutorial](http://www.jamesmolloy.co.uk/tutorial_html/) — GDT/IDT/keyboard
*   [Bran's Kernel Dev Tutorial](http://www.osdever.net/bkerndev/) — VGA + shell
*   [Nick Blundell — Writing a Simple OS from Scratch (PDF)](https://www.cs.bham.ac.uk/~exr/lectures/opsys/10_11/lectures/os-dev.pdf)
*   [QEMU Documentation](https://www.qemu.org/docs/master/) — debug flags

---

## License

MIT — build it, break it, learn from it.
