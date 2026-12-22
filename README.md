# MiniOS

A small x86 operating system with a desktop, built from scratch in C99 and x86 Assembly.
Boots via GRUB 2 and runs in a virtual machine (QEMU or VirtualBox).

**Author**: Ahmed Ali  
**Stack**: C99 + x86 Assembly (NASM) · GRUB 2 · QEMU  
**Target**: x86 (i686), 32-bit protected mode

---

![The desktop with a terminal, the file manager, the calculator, the clock and the Start menu](docs/desktop.png)

| Replacing text in Notepad, properties of a folder | A picture drawn in Paint |
|---|---|
| ![Notepad replaces a word; a window shows the size of a folder](docs/notepad.png) | ![A house, a tree and the sun in Paint](docs/paint.png) |

Text mode:

<img width="1710" height="1107" alt="Screenshot 2026-06-12 at 7 02 02 AM" src="https://github.com/user-attachments/assets/eb545564-94e4-43a0-823f-59f94613b47b" />

---

## 📖 Project Documentation

For in-depth explanations of the system design, APIs, code standards, and testing procedures, please refer to the specialized documentation:

*   **[ARCHITECTURE.md](ARCHITECTURE.md)**: Details GDT/IDT tables, PIC remapping, memory, multitasking, system calls, the desktop, drivers and the filesystem.
*   **[DEVELOPER_GUIDE.md](DEVELOPER_GUIDE.md)**: Setup the cross-compiler toolchain, build command lines, coding standards, and interactive GDB kernel debugging.
*   **[API_REFERENCE.md](API_REFERENCE.md)**: Developer documentation for the kernel modules and the system calls programs can use.
*   **[TESTING.md](TESTING.md)**: The automatic boot test and manual checklists.
*   **[CHANGELOG.md](CHANGELOG.md)**: Version history, tags, and features catalog from version `v0.1` up to the current release.

---

## Features

| Subsystem | Details |
|---|---|
| Bootloader | GRUB 2 (Multiboot spec) |
| Screen | 1024×768 in 32-bit colour; VGA text mode (80×25) as a second boot entry |
| Desktop | Windows you can move, resize, minimize and close, Start menu, taskbar with clock, mouse pointer, up to 16 windows |
| Icons | Apps on the desktop, and every file and folder you put into `/desktop`; move, copy, rename or delete them there, also several at once |
| Apps | Terminal, Files, Notepad, Clock, Snake, Paint, Settings, Calculator, Pictures |
| Settings | Volume, time zone, desktop and window colours; kept after a restart |
| Pictures | PNG, JPEG and BMP, with zoom; any of them can be the desktop background |
| Files | Copy, move, rename and delete, also whole folders and several items at once; drag items into folders, to other windows and to the desktop; search by name; sort by name, date or size; properties with the size of whole folders; right-click menu; deleted files can be restored from the trash |
| Calculator | Decimal numbers with 12 digits, percent, `*` and `/` before `+` and `-` |
| Notepad | Word wrap, line numbers, find and replace, undo and redo, copy and paste |
| Screenshots | Print Screen saves a picture of the screen on the desktop |
| Paint | Pencil, lines, boxes, ovals, fill, undo and redo; saves BMP files |
| Clipboard | Copy and paste text between terminals and Notepad |
| Sound | AC'97 sound card, several programs at a time; plays WAV files |
| Memory | Uses all RAM up to 2 GB: page allocator plus a growing heap (kmalloc/kfree) |
| Memory protection | Paging; each program has its own memory and runs in user mode |
| Multitasking | Round-robin, 100 switches per second, up to 15 programs including shells |
| Programs | ELF files loaded from `/bin`, 53 system calls, sources in `user/`; they can open windows |
| Disk | IDE hard disk (DMA, or PIO if that is not possible), first disk found; other programs run while it is busy |
| Filesystem | FAT16 with long names, readable from Linux; falls back to RAM without a disk |
| Interrupts | 32 CPU exceptions, 16 hardware IRQs (8259A remapped to 32-47), `int 0x80` |
| Keyboard | IRQ1, PS/2 scancode set 1, US QWERTY, Shift/CapsLock, Ctrl, Alt+Tab, Alt+F4, Print Screen, Numpad |
| Mouse | IRQ12, PS/2 IntelliMouse, movement, left button, scroll wheel |
| Shell | 40+ commands (calculator, passgen, todo manager, notes), Tab completion, history that can be searched and is kept after a restart. A normal program: if it crashes, only its terminal starts a new one |
| Text Editor | Fullscreen editor (`MiniEdit`) with arrow-key cursor movement; ESC saves |

Known limits: paths up to 63 characters, no network, one user, one screen size, no sound recording.

---

## Project Structure

```
MiniOS/
├── boot/
│   ├── boot.asm          ; Multiboot header + stack + _start entry
│   └── interrupts.asm    ; ISR/IRQ assembly stubs + gdt_flush/idt_flush
├── kernel/
│   ├── kernel.c          ; kernel_main() — initialises all subsystems
│   ├── terminal.c        ; Text terminals: contents, scrollback, keys
│   ├── screen.c          ; Shows terminals as pixels or VGA text
│   ├── gfx.c             ; Graphics screen
│   ├── window.c          ; Windows and their events
│   ├── desktop.c         ; Taskbar, mouse pointer, moving and resizing windows
│   ├── icons.c           ; Icons on the desktop
│   ├── clipboard.c       ; Text for copy and paste
│   ├── drag.c            ; Files that are dragged with the mouse
│   ├── pmm.c             ; Page allocator (which RAM is free)
│   ├── memory.c          ; Heap allocator
│   ├── paging.c          ; Virtual memory, one address space per program
│   ├── task.c            ; Multitasking
│   ├── syscall.c         ; System calls (int 0x80)
│   ├── program.c         ; ELF program loader
│   ├── gdt.c             ; Global Descriptor Table
│   ├── idt.c             ; Interrupt Descriptor Table + dispatchers
│   ├── pic.c             ; 8259A PIC driver
│   ├── timer.c           ; Programmable Interval Timer (PIT)
│   ├── undo.c            ; The last changes to files, so that they can be undone
│   ├── settings.c        ; Volume, time zone and colours
│   ├── rtc.c             ; CMOS real-time clock (date and time)
│   ├── power.c           ; Power off for QEMU and VirtualBox
│   ├── keyboard.c        ; PS/2 keyboard IRQ1 driver
│   ├── mouse.c           ; PS/2 IntelliMouse IRQ12 driver
│   ├── pci.c             ; Finds devices on the PCI bus
│   ├── ata.c             ; IDE hard disk driver
│   ├── sound.c           ; AC'97 sound card driver
│   ├── fat.c             ; FAT16 filesystem on the disk
│   ├── ramfs.c           ; Filesystem in RAM, used without a disk
│   └── filesystem.c      ; Common file functions on top of fat.c / ramfs.c
├── lib/                  ; Code shared by the kernel and the programs (drawing, font, text, paths)
├── user/                 ; Programs for /bin and their small library: shell, editor, apps
├── include/              ; Header files for all modules
├── grub/
│   └── grub.cfg          ; GRUB menu entries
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

MiniOS boots to its desktop in a QEMU window, with a terminal open. If QEMU captures your mouse, Ctrl+Alt+G releases it. The virtual machine gets 32 MB of RAM; to change that:

```bash
make run RAM=128M
```

For the old text screen, pick "MiniOS v1.0 (text mode)" in the GRUB menu. The menu shows for one second; press an arrow key to stop it. With very little RAM (8 MB), MiniOS shows one full-screen terminal instead of the desktop.

### Using the desktop

- Open an app with its button at the bottom left.
- Drag a window by its title bar, or by its border to resize it. Snake and Settings have a fixed size.
- Minimize a window with the button next to the red one. Its taskbar button brings it back.
- Close a window with the red button or Alt+F4.
- Switch windows with a click or Alt+Tab.
- Scroll a terminal with the mouse wheel.
- In a terminal, select text with the mouse. Ctrl+C copies it and Ctrl+V pastes. Without a selection, Ctrl+C stops the running program.
- In Notepad: Ctrl+C, X, V, A, Z, Y, S, O, N, F and H, or the buttons at the top. Select with the mouse or Shift+arrows.
- Ctrl+F in Notepad finds text: Enter goes to the next place, the up arrow to the one before. Ctrl+H replaces it: Enter this one, the down arrow skips it, Ctrl+A replaces all.
- Ctrl+G in Notepad goes to a line. Ctrl+L hides the line numbers or shows them again.
- Print Screen saves the screen as `/desktop/screenshot.bmp`, then `screenshot 2.bmp` and so on. An open menu is in the picture, the mouse pointer is not. Double-click the picture to look at it; `P` opens it in Paint. If your own computer takes the key, run `screenshot` in a terminal.
- Closing a terminal also stops the programs you started in it.
- If a program does not react to the close button, click it again to stop the program.
- In Files, double-click or Enter opens an item and Backspace goes up. Programs start, WAV files are played, pictures are shown, other files open in Notepad.
- "Start" or the Windows key opens a menu with all apps, restart and power off. If a text or picture is not saved, MiniOS names the program and asks first. `bye` and `rst` stop, too; `bye now` and `rst now` go on anyway.
- Double-click an icon on the desktop to open it. Files and folders in `/desktop` get an icon, too: up to 64, as far as there is room.
- Drag icons to any place; it is kept after a restart. "Arrange icons" in the menu of the desktop puts them back in order.
- Rename or delete a file on the desktop with its right-click menu. Drop it on a folder or the trash to move it there.
- Select several icons by drawing a frame around them, or with Ctrl+click. Drag them together, or delete them with the right-click menu.
- To undo a move, copy, rename, delete or new folder, press Ctrl+Z in Files, or click the desktop background first and then press Ctrl+Z. It also works from the right-click menus and with `undo` in a terminal. The last 20 changes are kept until you restart. Ctrl+Y (or `redo`) does it again.
- In Files, click "Name", "Modified" or "Size" above the list to sort by it. A second click turns the order around.
- In Files and for icons on the desktop, Ctrl+I or "Properties" in the right-click menu shows the size of files and of whole folders, and what is in them.
- In a terminal, the Tab key completes commands, programs and names. If several fit, it lists them.
- In a terminal, Ctrl+R finds an old command: type a part of it. Ctrl+R again goes to the one before, Enter runs it, Escape cancels.
- Copying something large shows its progress. "Cancel" or Escape stops it; no half-copied file is left.
- Closing a terminal with unsaved work in `edit` asks first.
- Hold Ctrl while you drop files to copy them instead. In VirtualBox, use the left Ctrl key: the right one belongs to VirtualBox.
- If a name is taken, you can replace the old file, skip it or stop. Replaced files go to the trash.
- Right-click the desktop, an icon, a terminal, Notepad or an item in Files for a menu.
- In Files, drag items onto a folder, "Up", "Trash", another Files window or the desktop to move them there. Escape stops dragging.
- In Files, select several items with Ctrl+click, Shift+click or Shift+arrows, or all with Ctrl+A. Copy, cut, delete and restore then work on all of them.
- In Files, Ctrl+F searches the open folder and everything below it for a part of a name. "Show in folder" goes to where a result is, Escape goes back.
- In Files, Ctrl+C or Ctrl+X takes the selected items and Ctrl+V puts them into the open folder, also in another Files window. F2 renames. There are buttons for all of them.
- Delete moves the selected items to the trash. The button "Trash" opens it: there you can restore things or delete them for good. The trash takes disk space until you empty it. Shift+Delete deletes at once, after a question. `del` and `deld` in the terminal do not use the trash.
- In Calculator, use the buttons or the keyboard. Escape starts again, Ctrl+C copies the result and Ctrl+V pastes a number.
- In Settings, choose the volume, your time zone and the colours. Summer time is not switched automatically.

### Pictures

Copy a picture to MiniOS while it is closed, then double-click it in Files or type `pictures`:

```bash
mcopy -i disk/minios.img docs/desktop.png ::/root/
```

The arrow keys show the next picture in the same directory. `+`, `-` and the mouse wheel zoom, dragging moves the picture, `0` fits it to the window and `R` turns it. `D` (or the button "Desktop") shows it behind the windows, also after a restart; choosing a desktop colour in Settings removes it. `P` opens it in Paint. Large photos are made smaller while they are read. "Progressive" JPEG and interlaced PNG files need more memory: about 40 to 50 MB for 12 megapixels, so start MiniOS with `RAM=128M` for those.

### Paint

Choose a tool, a size and a colour on the left and draw with the mouse. "Solid" fills boxes and ovals. "Pick" takes a colour from the picture.

| Keys | |
|---|---|
| `Ctrl+N`, `Ctrl+O`, `Ctrl+S` | new, open, save |
| `Ctrl+Z`, `Ctrl+Y` | undo, redo |
| `P` `L` `B` `O` `F` `E` `I` | pencil, line, box, oval, fill, eraser, pick |
| `+`, `-`, `S` | size, solid |
| arrow keys, wheel | move a picture that is larger than the window |

A new picture is as large as the window. Pictures are always saved as BMP; a PNG or JPEG gets a new name.

### Sound

`make run` finds the sound driver by itself: PulseAudio or PipeWire on Ubuntu, CoreAudio on macOS. Without one, MiniOS runs silently. To choose one yourself:

```bash
make run SOUND=alsa
```

Type `play` in MiniOS for a short tune, or `play song.wav` for a file you copied to its disk.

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

Tested with VirtualBox 7.0.16 on Ubuntu, with VirtualBox interpreting the CPU in software. Not tested yet: hardware virtualization (the normal case) and the VirtualBox window itself.

VirtualBox needs the disk in its own format:

```bash
VBoxManage convertfromraw disk/minios.img minios.vdi --format VDI
```

These commands create the VM:

```bash
VBoxManage createvm --name MiniOS --ostype Other --register
VBoxManage modifyvm MiniOS --memory 64 --vram 16 --boot1 dvd --mouse ps2 --keyboard ps2 --rtc-use-utc on --audio-enabled on --audio-out on --audio-controller ac97
VBoxManage storagectl MiniOS --name IDE --add ide
VBoxManage storageattach MiniOS --storagectl IDE --port 0 --device 0 --type hdd --medium minios.vdi
VBoxManage storageattach MiniOS --storagectl IDE --port 1 --device 0 --type dvddrive --medium iso/minios.iso
```

```bash
VBoxManage startvm MiniOS
```

If you create it by hand instead: type "Other/Unknown (32-bit)", both drives on the **IDE** controller, pointing device "PS/2 Mouse", audio controller "ICH AC97". Files you save stay in `minios.vdi`, not in `disk/minios.img`.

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

Every terminal shows a `>` prompt. Available commands:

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
cpy [src][dst]— copy a file or directory
mov [src][dst]— move a file or directory into a directory
rename [s][n] — rename a file or directory
look [file]   — check whether a file exists
mkd [dir]     — create a new directory
deld [dir]    — delete an empty directory
goto [dir]    — change current directory
wdir          — print working directory
hunt[file][w] — search word inside file
find [name]   — search for files and directories by name
open [name]   — open a file, program or directory in its window
cnt [file]    — count words, lines, and bytes
top [file][n] — show the first n lines of a file
btm [file][n] — show the last n lines of a file
fm            — interactive file manager
flip          — flip a coin
dice          — roll a dice
date          — show the current date and time
alive         — show CPU uptime
calc [expr]   — mathematical calculator (+, -, *, /)
color [color] — change terminal font color (red, green, blue, yellow, etc.)
history       — show the last commands; they are kept after a restart (Ctrl+R searches)
history clear — forget them
todo [opts]   — list, add, complete, or clear todo list items
passgen [len] — generate random password strings
notes [opts]  — write, list, or view notes
sysinfo       — diagnostic dashboard
whoiam        — prints current active user (root)
rst           — triggers system soft reboot
bye           — powers off the virtual machine
exit          — closes this shell and its window
play [file]   — play a WAV file, or a short tune
volume [0-100]— show or set the volume
settings      — volume, time zone and colours
pictures [f]  — picture viewer
paint [f]     — draw pictures
wallpaper [f] — desktop picture; "off" removes it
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
| `bigfile [file] [KB]` | Writes a large file, checks it and shows the speed |
| `undo` | Takes back the last change made in Files or on the desktop |
| `redo` | Does again what was undone last |
| `play [file.wav]` | Plays a WAV file (8 or 16 bits), or a short tune |
| `volume [0-100]` | Shows or sets the volume |
| `notepad [file]` | Text editor (window) |
| `spin` | Never ends; shows that multitasking works |
| `files` | File manager (window) |
| `clock` | Clock and date (window) |
| `calculator` | Calculator (window) |
| `info [path]` | Properties of a file or folder (window); the path starts with `/` |
| `settings` | Volume, time zone and colours (window) |
| `pictures [file]` | Shows PNG, JPEG and BMP pictures (window) |
| `paint [file]` | Draws pictures (window) |
| `wallpaper [file]`, `wallpaper off` | Picture behind the windows |
| `screenshot` | Saves a picture of the screen on the desktop, like Print Screen |
| `snake` | Snake game (window) |
| `shell`, `edit` | The shell and MiniEdit are programs, too |
| `crash [how]` | Crashes on purpose; shows that memory protection works |

To write your own, add `user/name.c` with a normal `main()` and run `make run`. The available functions are in [user/lib.h](user/lib.h) and, for windows, [user/window.h](user/window.h). See the [developer guide](DEVELOPER_GUIDE.md).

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
| next | All RAM, disk, multitasking, memory protection, programs, desktop with apps, sound |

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

The font in `lib/font.c` is Spleen 8x16 by Frederic Cambus, under the BSD 2-Clause licence (text in that file).
