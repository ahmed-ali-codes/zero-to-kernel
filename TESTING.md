# MiniOS Testing Manual

This document details the environment setup, manual testing checklists, and subsystem verification steps used to ensure the reliability and correctness of MiniOS.

---

## 1. Test Environment

MiniOS runs in a bare-metal emulator. Tests should be run using the following host configurations:

```text
CPU Architecture : x86 (i386/i686 target)
Physical Memory  : 32 MiB by default (`make run RAM=...`)
Hard Disk        : FAT16 image, 64 MiB by default
Emulation Host   : QEMU emulator (v8.0 or later recommended)
Video Output     : 1024x768 in 32-bit colour, or VGA text mode
Input Hardware   : PS/2 Keyboard and PS/2 IntelliMouse
```

### Automatic boot test

`make test` boots the ISO in several virtual machines at once, types commands, uses the mouse and checks the replies and the screen. It covers files, reboots, running without a disk, 128 MB of RAM, crashing programs, multitasking, Ctrl+C, windows, copy and paste, the apps, sound (recorded and compared), settings, pictures, Paint, text mode and a machine with 8 MB of RAM, and checks the disks with `fsck.fat`. It uses its own temporary disks, never yours. GitHub Actions runs it on every push. To cover a new command, add a test function to `tests/boot_test.py`.

---

## 2. Kernel Boot Verification Checklist

Ensure the boot sequence runs correctly by verifying the boot sequence output:

1. **Clean compilation**: Verify that running `make clean && make` finishes with no compiler warnings or linker errors.
2. **Launch Time**: Run `make run`. The QEMU window must load the GRUB kernel and display the desktop with a shell prompt within a few seconds.
3. **Subsystem Logs**: Ensure each initialization block prints `[ OK ]`. The desktop covers these lines quickly; they stay on the screen in text mode:
   - `[ OK ] Memory manager (32 MB RAM)`
   - `[ OK ] CPU tables (GDT, IDT, PIC)`
   - `[ OK ] Memory protection (paging)`
   - `[ OK ] Multitasking and system calls`
   - `[ OK ] Programmable Interval Timer (100 Hz)`
   - `[ OK ] PS/2 Keyboard driver (IRQ1)`
   - `[ OK ] PS/2 Mouse driver with scroll wheel (IRQ12)`
   - `[ OK ] Filesystem on disk (FAT16)`

---

## 3. Shell Command Verification Suite

Test the terminal shell commands to ensure appropriate behavior:

| Command | Action | Expected Output | Status |
|---|---|---|---|
| `cls` | Clear Screen | The screen is wiped clean, and the cursor is placed back at `(0,0)`. | [ ] Pass |
| `wrt hello` | Echo input string | Output: `hello` | [ ] Pass |
| `osinfo` | Show OS Metadata | Output shows Author name (`Ahmed Ali`) and compiler tools stack. | [ ] Pass |
| `calc 10 * 5` | Mathematical Calculator | Output: `Result: 50` | [ ] Pass |
| `passgen 10` | Random Password Generator | Displays a 10-character string of letters, digits and symbols. | [ ] Pass |
| `flip` / `dice` | RNG tests | Random coin flip or dice number generated. | [ ] Pass |
| `date` | Real-time clock | Shows the current date and time in the time zone of Settings (UTC at first). | [ ] Pass |
| `bye` | Power off | The virtual machine closes. | [ ] Pass |
| `uptime` | PIT Counter Check | Shows system uptime formatting as `hh:mm:ss`. Increases dynamically. | [ ] Pass |

---

## 4. Filesystem & Text Editor (MiniEdit) Testing

Files must still be there after `bye` and another `make run`.

### 4.1. File Creation & Directory Nesting Test
1. Create a directory: `mkd docs`
2. Enter directory: `goto docs`
3. Verify directory tree path: `wdir` (should display `/root/docs`)
4. Create a new file: `new notes.txt`
5. Print files list: `laf` (should show `notes.txt (0 bytes)`)

### 4.2. File Write & Read Verification
1. Run `write notes.txt`
2. Enter a test string when prompted: `Hello World MiniOS!`
3. Verify file storage sizes using `laf` (should report `19 bytes`).
4. Read the file contents using `see notes.txt` (must print `Hello World MiniOS!`).

### 4.3. MiniEdit Fullscreen Text Editor Integration
1. Run `edit notes.txt`
2. The screen should switch to the editor layout. Type some test paragraphs, then use the arrow keys to insert and delete text in the middle.
3. Press `ESC` to save and close the editor.
4. Run `see notes.txt` and verify the edited content.

---

## 5. Memory Leak Check

1. Run `hello` once, so the heap has its first block, then `memo`.
2. Run `bigfile test.bin 3000` a few times.
3. Run `memo` again. All three numbers should be the same as before.

---

## 6. Multitasking and Protection

1. Run `spin &`, then `counter 5 &`. The counter must keep counting and the shell must stay usable.
2. `tasks` lists both. `kill 1` stops `spin`.
3. Run `spin` without `&` and press Ctrl+C.
4. Run `crash null`, `crash kernel` and `crash stack`. Each must end with a "crashed" message and return to the prompt.
5. Run `kill` with the id of the shell from `tasks`. The terminal must say "Starting a new shell." and show a new prompt.

---

## 7. Desktop

1. Drag the terminal by its title bar, also partly off the screen and back. Nothing may be left behind.
2. Open all apps from the Start menu, also with the Windows key. Alt+Tab switches between them, Alt+F4 closes the front one.
3. The clock shows the same time as `date`.
4. In Files, make a folder, open it, go back up, and delete it. Copy a folder into another one, rename it and move it back out. Double-click a text file: it opens in Notepad.
5. Run `crash window`. Its window must disappear and the desktop must keep working.
6. Close a terminal in which `spin &` runs, then check with `tasks` in a new terminal that `spin` is gone.
7. Boot "MiniOS v1.0 (text mode)" from the GRUB menu. The shell must work, and `clock` must report that there are no graphics.
8. Resize a terminal, Files and Clock at each border and corner. Minimize a window and bring it back from the taskbar.
9. Select text in a terminal, press Ctrl+C, and paste it in Notepad with Ctrl+V.
10. Close Notepad with unsaved text: it must ask first.
11. Run `play`. You must hear a short tune without clicks. `volume 20` makes it quieter.
12. In Settings, change everything, then restart. Everything must be as you left it.
13. Copy a photo to the disk and open it in Files. Zoom with the wheel, drag it, and turn it with R. Press D: it must be the desktop background, also after a restart.
14. Draw something in Paint, undo and redo it, save it and open it in Files.
15. In Files, delete a folder with files in it, open the trash and restore it. Delete it again and empty the trash.
16. In Calculator, `0.1 + 0.2` must give 0.3, and `1 / 0` an error. `C` clears it.
17. In Files, mark some files with Ctrl+click and Shift+click, cut them and paste them in another folder. Delete several at once and restore them.
18. Search in Files with Ctrl+F. Open a result, and use "Show in folder" on another one.
19. Right-click the desktop, a file and an empty place in Files. Use the menus with the mouse and with the arrow keys and Enter. Escape closes them.
20. Double-click icons on the desktop. Save a file in `/desktop`: its icon must appear. Right-click it and choose "Show in folder".
21. In Files, drag one and then several items onto a folder, "Up" and "Trash". Press Escape while dragging: nothing may move.
22. In a terminal and in Notepad, copy and paste with the right-click menus.
23. Open two Files windows and drag files from one to the other, to the desktop, to a folder there and back.
24. Move icons, restart, and check that they are still there. Rename and delete a file with its menu. "Arrange icons" must put them in order.
25. Type something in Notepad, then choose "Power off" in the Start menu: it must warn, and "Show unsaved work" must show Notepad. `bye` must stop as well.
26. Hold Ctrl while dropping a file: it must be copied. Do it twice and try each answer to "Replace?".
27. Draw a frame around several icons, then move, copy and delete them together.
28. Type something in `edit` and close the terminal: it must ask.
29. Move, copy, rename and delete in Files and on the desktop, then press Ctrl+Z until "Nothing to undo" appears. Everything must be as before. Ctrl+Y must do it all again.
30. Copy a file of 100 MB or more: the progress must show, and "Cancel" must leave no half-copied file.
31. In Files, click each heading twice: the order and the small arrow must change.
32. In a terminal, press Tab after `se`, after `see /b` and on an empty line.
33. In Notepad, find a word that is there several times, and one that is not.
34. In Files, select a folder and press Ctrl+I: size and number of files must be right.
35. Type a long line in a terminal, make the window narrower and wider, then go on typing.
36. In Notepad, replace a word everywhere (Ctrl+H, Ctrl+A), then undo and redo that.
37. Select several icons on the desktop and press Ctrl+I.
38. Run some commands, restart, and press the up arrow.
39. Press Print Screen, also with the Start menu open. Open the picture from its icon.
40. In a terminal, press Ctrl+R and type a part of an old command. Try Ctrl+R again, Enter and Escape.
41. In Notepad, press Ctrl+G and go to a line. Hide the line numbers with Ctrl+L.
42. Type a long line in Notepad and change the width of the window: words must stay whole.
43. In VirtualBox: `rst` must restart and `bye` must power off.
