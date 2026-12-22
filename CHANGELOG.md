# Changelog

All notable changes to the **MiniOS** operating system will be documented in this file. The project adheres to Semantic Versioning (`Major.Minor.Patch`).

---

## [Unreleased]

### Added
- Desktop in 1024x768: windows you can move, resize, minimize and close, taskbar, mouse pointer, Alt+Tab and Alt+F4.
- Apps: Terminal, Files, Notepad, Clock, Snake, Paint, Settings, Calculator and Pictures.
- Trash: Files moves deleted files and folders to `/trash`, where they can be restored. Folders no longer have to be empty.
- Calculator with decimal numbers.
- Files: select several items with Ctrl, Shift or Ctrl+A; copy, move, delete and restore them together.
- Search by name: Ctrl+F in Files, `find` in the terminal.
- Right-click menus on the desktop and its icons and in Files, terminals and Notepad.
- Icons on the desktop for apps and for everything in `/desktop`.
- Files: drag items into a folder, a level up, to the trash, to another window or to the desktop.
- Icons can be moved, renamed and deleted on the desktop. Their places are kept in `/icons.txt`.
- Start menu with all apps, restart and power off; the Windows key opens it.
- Warning about unsaved work before restart and power off, also for `bye` and `rst`.
- Hold Ctrl while dropping files to copy them. If a name is taken, MiniOS asks before it replaces anything.
- Select several icons on the desktop with a frame or Ctrl+click; move, copy or delete them together.
- Undo with Ctrl+Z in Files and on the desktop, or with `undo`.
- Redo with Ctrl+Y or `redo`.
- Files shows when each file was changed and sorts by name, date or size.
- The Tab key completes commands and names in the terminal.
- Notepad finds text with Ctrl+F.
- Files shows the properties of files and folders, with the size of everything in them.
- Icons on the desktop have properties, too.
- Notepad can redo and replace text.
- The command history is kept after a restart. `history clear` deletes it.
- Long lines in a terminal wrap again when its window gets wider or narrower.
- Print Screen (or `screenshot`) saves a picture of the screen on the desktop.
- Ctrl+R in a terminal searches the command history.
- Notepad divides long lines between words.
- Notepad shows line numbers and goes to a line with Ctrl+G. The bottom line counts lines instead of rows.
- Progress and a Cancel button while copying large files.
- Warning before a terminal with unsaved work is closed.
- `open` opens a file, program or directory from a terminal.
- Settings window for volume, time zone and colours. They are kept in `/settings.txt`.
- Picture viewer for PNG, JPEG and BMP files.
- Any picture can be the desktop background.
- Paint: draw, undo, redo and save pictures.
- Tested in VirtualBox.
- Files: copy, cut, paste and rename, also whole folders. `cpy`, `mov` and `rename` work with folders, too.
- Copy and paste: select text in a terminal with the mouse, Ctrl+C and Ctrl+V.
- Notepad: text editor in a window, with undo and mouse selection.
- Sound on AC'97 cards: `play` for WAV files, `volume`, and sounds in Snake.
- Programs can open windows, draw in them and receive keys and clicks.
- Text mode as a second entry in the GRUB menu.
- `exit` closes a shell and its window.
- All RAM given to the virtual machine is used (up to 2 GB). The heap grows as needed.
- Hard disk: files are stored on a FAT16 disk image and survive a reboot. Without a disk, MiniOS keeps files in RAM as before.
- No more limits of 32 files and 256 bytes per file.
- Multitasking: programs run at the same time as the shell, also while the disk is busy.
- Memory protection: a program that crashes is ended; the system keeps running.
- Programs are loaded from `/bin` on the disk: `hello`, `counter`, `guess`, `bigfile`, `spin`, `crash`, and the apps above. Sources are in `user/`.
- New commands `run`, `tasks` and `kill`; Ctrl+C stops the running program.
- `make disk` and `make newdisk`.
- `bootstrap.sh` supports Ubuntu/Debian, and Linux builds work with the system `gcc`.
- `make test` boots MiniOS in QEMU and checks the shell. It runs on every push.
- `make run RAM=128M` sets the memory of the virtual machine.
- `date` shows the real date and time from the CMOS clock.
- `bye` powers off the virtual machine (QEMU and VirtualBox ports).
- MiniEdit: move the cursor with the arrow keys, insert and delete anywhere, status row with position and file size.

### Changed
- The disk controller moves the data itself (DMA), and the FAT is kept in memory. Writing and checking 6 MB in QEMU takes about 0.05 s instead of 2 s.
- `date` and the clocks follow the time zone in Settings.
- Files opens text files in Notepad and pictures in the viewer.
- The shell and MiniEdit are normal programs outside the kernel. If the shell crashes, a new one starts.
- `memo` shows RAM and heap use, `disk` shows the storage in use and its free space.
- Paths may contain `.`, `..` and repeated slashes; `goto ..` works from `/root`.
- MiniEdit keeps your text and asks what to do if a file cannot be saved.

### Fixed
- Quick mouse drags were lost while the desktop was busy.
- `mov` and `rename` no longer copy the file: they are immediate and need no free space.
- `rst` restarts VirtualBox machines; before, they stopped with an error.
- Serial output is complete in VirtualBox.
- Numpad Enter and Numpad `/` work.
- Caps Lock now affects letters only; digits and symbols are unchanged.
- `calc`, `todo add` and `notes view` no longer write past their buffers on long input.
- `calc` handles negative numbers and reports overflow and invalid input.
- `hunt`, `cnt` and `fm` resolve paths relative to the current directory.
- `deld` refuses non-empty, current and system directories; `del` refuses directories.
- `cmds` lists every command.
- MiniOS boots on its own instead of waiting at the GRUB menu.

---

## [1.0.0] - 2026-06-12

### Added
- **MiniFS Directory Structure**: Added support for hierarchical directory nesting (`/`, `/root`, and user directories) using path-resolution routines.
- **Nested Filesystem Commands**: Added `mkd` (make directory), `deld` (delete directory), `wdir` (working directory), `goto` (change directory), and `dtree` (print filesystem tree).
- **MiniEdit Text Editor**: A built-in terminal text editor with fullscreen screen refreshing, character insertion, Backspace deletion, and saving changes upon pressing `ESC`.
- **PS/2 Mouse Scroll Support**: Added mouse initialization code using IntelliMouse command sequences; enabled console scrollback using the scroll wheel.
- **Programmable Interval Timer (PIT)**: Added PIT timer configuration (100 Hz frequency interrupts on IRQ0) for tracking uptime metrics.
- **Expanded Command Line Utilities**:
  - `calc` (addition, subtraction, multiplication, division math expression parsing).
  - `passgen` (pseudo-random password generation with character filters).
  - `todo` (in-memory todo list task tracker).
  - `notes` (convenience notes saver).
  - `sysinfo` (system uptime, memory availability, and command statistics dashboard).
  - `color` (runtime VGA console font coloring change).

---

## [0.5.0] - 2026-05-20

### Added
- **Dynamic Heap Memory Manager**: Implemented First-Fit memory block allocator (`kmalloc` and `kfree`) with memory coalescing to prevent block fragmentation.
- **Memory Diagnostic Utility**: Added the `memo` shell command displaying dynamic allocated/free heap memory metrics.
- **Standard Memory Utilities**: Written freestanding C utilities for `memset`, `memcpy`, `memcmp`, and string utilities (`strlen`, `strcmp`, `strcpy`, `atoi`, etc.).

---

## [0.4.0] - 2026-04-15

### Added
- **Command Line Shell Interface**: Added interactive prompt (`>`), input buffer processing, command dispatcher, and history tracking.
- **Shell Commands**: Built-in shell commands including `cmds` (help menu), `osinfo` (version/author details), `cls` (clear terminal display), and `wrt` (string echo console).

---

## [0.3.0] - 2026-03-25

### Added
- **Descriptor Tables**: Implemented 32-bit Global Descriptor Table (GDT) and Interrupt Descriptor Table (IDT) configuration.
- **PIC Remapping**: Programmed dual 8259A PIC chips, remapping hardware interrupts away from exception vectors to vectors `32-47`.
- **Keyboard Driver**: Keyboard interrupt handler routine hooked onto IRQ1. Maps hardware scan codes to US QWERTY characters.

---

## [0.2.0] - 2026-02-10

### Added
- **VGA Text Screen Driver**: Wraps direct write access to VGA memory `0xB8000`. Supports cursor positioning, scrolling, text colors, and `printf` formatted string writing.

---

## [0.1.0] - 2026-01-05

### Added
- **Kernel Boot Code**: Assembly file `boot.asm` with Multiboot signature validation, stack configuration, and switch to C entry point.
- **Build Pipeline**: Created initial compiler configurations and linker scripts compiling the kernel to x86 ELF formats. Bootable ISO generation using GRUB 2 and `grub-mkrescue`.
