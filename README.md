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

*   **[ARCHITECTURE.md](ARCHITECTURE.md)**: Details GDT/IDT tables, PIC remapping, memory management internals, hardware drivers, and the hierarchical `MiniFS` filesystem.
*   **[DEVELOPER_GUIDE.md](DEVELOPER_GUIDE.md)**: Setup the cross-compiler toolchain, build command lines, coding standards, and interactive GDB kernel debugging.
*   **[API_REFERENCE.md](API_REFERENCE.md)**: Developer documentation for kernel module entry points, terminal writers, memory allocation, keyboard buffers, and filesystem APIs.
*   **[TESTING.md](TESTING.md)**: Manual verification checklists for boot routines, shell commands, filesystems, and memory leak tests.
*   **[CHANGELOG.md](CHANGELOG.md)**: Version history, tags, and features catalog from version `v0.1` up to the current release.

---

## Features (v1.0)

| Subsystem | Details |
|---|---|
| Bootloader | GRUB 2 (Multiboot spec) |
| Screen driver | VGA text buffer (0xB8000), 80×25, 16 colours, auto-scroll, printf |
| GDT | Flat memory model — null, kernel code, kernel data |
| IDT | 32 CPU exception handlers + 16 hardware IRQ gates |
| PIC | 8259A remapped (IRQ 0-15 → vectors 32-47) |
| Keyboard | IRQ1, PS/2 scancode set 1, US QWERTY, ring buffer, Shift/CapsLock, Numpad digits and arrows (Numpad Enter and `/` not yet supported) |
| Mouse | IRQ12, PS/2 IntelliMouse scroll support, scroll-wheel terminal interaction |
| Shell | 40+ interactive shell utilities (calculator, passgen, todo manager, notes) |
| Memory | 256 KiB heap, block-list allocator, kmalloc/kfree with coalescing |
| Filesystem | In-memory filesystem with directories (`MiniFS`) — 32 files/directories, 256 bytes per file, `/root` path resolution |
| Text Editor | Fullscreen interactive C editor (`MiniEdit`) with arrow-key cursor movement; ESC saves |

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
│   ├── memory.c          ; Heap allocator + string/memory utilities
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
│   └── filesystem.c      ; In-memory filesystem (MiniFS)
├── include/              ; Header files for all modules
├── grub/
│   └── grub.cfg          ; GRUB menu entry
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

*   **Ubuntu/Debian**: installs `gcc`, `make`, `nasm`, QEMU, the GRUB tools, `xorriso`, `mtools` and `python3` with `apt`. No cross-compiler is needed, but `i686-elf-gcc` is used if you have it.
*   **macOS**: installs `i686-elf-gcc`, `nasm`, `qemu`, `xorriso` and `grub-mkrescue` via Homebrew.

### 2. Build and run

```bash
make run
```

MiniOS will boot in a QEMU window and present a shell prompt. The virtual machine gets 32 MB of RAM; to change that:

```bash
make run RAM=128M
```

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
| `make` / `make iso` | Build `iso/minios.iso` |
| `make run` | Build ISO and launch in QEMU |
| `make test` | Boot in QEMU without a window, type commands and check the replies |
| `make debug` | QEMU with GDB stub on port 1234 |
| `make clean` | Remove all build output |

---

## Shell Commands

Once MiniOS boots, you'll see a `>` prompt. Available commands:

```text
cmds          — show this list
osinfo        — show OS info and author
cls           — clear the screen
wrt [text]    — print text back to screen
memo          — show heap usage stats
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
disk          — prints memory-filesystem statistics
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
Heap total : 262144 bytes
Heap used  : 0 bytes
Heap free  : 262144 bytes

(Files live in a fixed table, not on the heap, so heap use stays at 0.)

minios:/root> osinfo
  MiniOS v1.0
  Built by Ahmed Ali
  Stack: C99 + x86 Assembly, GRUB 2, QEMU

minios:/root> xyz
Unknown command: 'xyz'
Type 'cmds' for a list of commands.
```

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
