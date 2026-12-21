# MiniOS Testing Manual

This document details the environment setup, manual testing checklists, and subsystem verification steps used to ensure the reliability and correctness of MiniOS.

---

## 1. Test Environment

MiniOS runs in a bare-metal emulator. Tests should be run using the following host configurations:

```text
CPU Architecture : x86 (i386/i686 target)
Physical Memory  : 32 MiB (allocated via QEMU flag `-m 32M`)
Emulation Host   : QEMU emulator (v8.0 or later recommended)
Video Output     : Standard VGA Display (VGA text buffer at 0xB8000)
Input Hardware   : PS/2 Keyboard and PS/2 IntelliMouse
```

### Automatic boot test

`make test` boots the ISO in QEMU without a window, types commands and checks the replies. GitHub Actions runs it on every push. To cover a new command, add a test function to `tests/boot_test.py`.

---

## 2. Kernel Boot Verification Checklist

Ensure the boot sequence runs correctly by verifying the boot sequence output:

1. **Clean compilation**: Verify that running `make clean && make` finishes with no compiler warnings or linker errors.
2. **Launch Time**: Run `make run`. The QEMU window must load the GRUB kernel and display the console shell prompt within **3 seconds**.
3. **Subsystem Logs**: Ensure each initialization block prints `[ OK ]` on the splash screen:
   - `[ OK ] Memory manager (256 KiB heap)`
   - `[ OK ] Global Descriptor Table (GDT)`
   - `[ OK ] Interrupt Descriptor Table (IDT)`
   - `[ OK ] 8259 PIC (IRQs remapped to 0x20-0x2F)`
   - `[ OK ] Programmable Interval Timer (100 Hz)`
   - `[ OK ] PS/2 Keyboard driver (IRQ1)`
   - `[ OK ] PS/2 Mouse driver with scroll wheel (IRQ12)`
   - `[ OK ] In-memory filesystem (32 files x 256 B)`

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
| `date` | Real-time clock | Shows the current UTC date and time. | [ ] Pass |
| `bye` | Power off | The virtual machine closes. | [ ] Pass |
| `uptime` | PIT Counter Check | Shows system uptime formatting as `hh:mm:ss`. Increases dynamically. | [ ] Pass |

---

## 4. Filesystem & Text Editor (MiniEdit) Testing

Because the filesystem operates entirely in volatile memory, testing verifies read/write logic:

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
4. Run `see notes.txt` and verify that the edited content was correctly written to memory.

---

## 5. Memory Heap Check

Nothing in MiniOS calls `kmalloc()` yet: files are stored in a fixed table, not on the heap. The heap therefore cannot be leak-tested from the shell.

1. Run `memo`. It should report `Heap used  : 0 bytes`.
2. Create, write and delete a few files.
3. Run `memo` again. It should still report `0 bytes`.

Once a subsystem starts using `kmalloc()`, replace this with a real leak test: note the used bytes, allocate, free, and confirm the value returns to where it started.
