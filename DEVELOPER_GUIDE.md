# MiniOS Developer Guide

Welcome to the **MiniOS Developer Guide**. This document outlines how to set up the development environment, build the kernel, run tests, and debug low-level kernel routines.

---

## 1. Toolchain Setup

`bootstrap.sh` installs everything on Ubuntu/Debian (with `apt`) and macOS (with Homebrew):

```bash
./bootstrap.sh
```

- **Compiler**: the Makefile uses `i686-elf-gcc` if it is installed. On Linux it falls back to the system `gcc`, which can build the kernel because the flags below keep the C library out.
- **`nasm`**: Netwide Assembler for boot code and interrupt handlers.
- **`qemu-system-i386`**: Emulator the kernel runs in.
- **`xorriso`** and **`grub-mkrescue`**: Utilities to build bootable ISOs.
- **`dosfstools`** and **`mtools`**: Create the disk image and copy files to it.

---

## 2. Build Pipeline

The GNU Make script coordinates compilation. Below are the key build recipes:

```bash
# 1. Build the bootable ISO
make

# 2. Build the ISO and launch in QEMU immediately
make run

# 3. Boot without a window and check everything automatically
make test

# 4. Clean all build caches and targets
make clean
```

### Compiler Configurations (Makefile Flags)
- `-std=c99`: Targets the ISO C99 standard.
- `-ffreestanding`: Indicates a standalone system where standard library headers might not exist.
- `-fno-stack-protector`: Disables stack-smashing defenses (which rely on host OS support).
- `-fno-pie` / `-m32`: Generates a flat 32-bit execution model (not Position-Independent).
- `-mgeneral-regs-only`: No floating point or SSE. The kernel does not save those registers when it switches tasks, so using them ends a program.

### Writing a program

1. Create `user/name.c` and include `lib.h`. Start from `user/hello.c`.
2. Run `make run`. The Makefile finds the file, builds it and copies it to `/bin`.
3. Type `name` in MiniOS.

Programs have no C library, only the functions in [user/lib.h](user/lib.h). `float` and `double` are not supported. The stack is 64 KB; use `malloc()` for large data.

### Writing a program with a window

```c
#include "window.h"

int main(void) {
    window_t w;
    event_t  e;
    int error = window_open(&w, "Hello", 200, 100);
    if (error < 0) {
        printf("No window: %s\n", error_text(error));
        return 1;
    }
    draw_text(&w.surface, 20, 40, "Hello!", 0xFFFFFF);
    window_show(&w);
    while (next_event(&e, -1) > 0 && e.type != EVENT_CLOSE) { }
    return 0;
}
```

To let the user resize the window, call `window_resizable(&w, min_width, min_height)` once. For every `EVENT_RESIZE`, call `window_resized(&w, &e)` and draw everything again.

`beep(440, 200)` plays a tone. It returns an error without a sound card, which most programs can ignore.

Drawing functions are in [include/draw.h](include/draw.h). [user/clock.c](user/clock.c) is a short complete example, [user/snake.c](user/snake.c) a longer one. To put an app in the taskbar, add it to the list of launchers in `kernel/desktop.c`.

To add a system call: give it a number in `include/syscall.h`, handle it in `kernel/syscall.c` and add a function to `user/lib.c`. Check every address a program passes with `paging_allowed()` before using it.

---

## 3. Low-level Debugging with QEMU & GDB

Debugging kernels requires intercepting CPU behavior directly. MiniOS sets up a debugging environment using a GDB remote connection.

### 3.1. Launching QEMU with GDB server

Run:
```bash
make debug
```

This commands launches QEMU with:
- `-s`: Opens a gdbserver port on TCP `1234`.
- `-S`: Freezes the virtual CPU at startup, waiting for a debugger connection.
- `-d int,cpu_reset`: Logs interrupts and CPU resets to screen/console.

### 3.2. Connecting GDB

In a separate terminal window, launch the debugger pointing to the symbols inside `kernel.elf`:

```bash
gdb build/kernel.elf
```

Inside the GDB command line, hook onto the emulator:

```gdb
# Connect to the QEMU debug server
(gdb) target remote :1234

# Set a breakpoint inside C entry function
(gdb) break kernel_main

# Resume execution
(gdb) continue
```

### 3.3. Key Debugging Commands

| GDB Command | Description |
|---|---|
| `info registers` | Show contents of EAX, EBX, ECX, EDX, CR0, CR3, etc. |
| `x/10i $eip` | Disassemble next 10 assembly instructions at the instruction pointer. |
| `x/4xw 0xB8000` | Inspect the VGA text buffer (text mode only). |
| `step` / `next` | Single-step execution (step into vs step over). |
| `layout asm` / `layout src` | Enable visual split views for assembly and source code. |

---

## 4. Coding & Documentation Guidelines

When modifying the kernel or adding drivers, adhere to these guidelines:

1. **Header Protection**: Always use header guards `#ifndef HEADER_NAME_H` for all files in the `include/` directory.
2. **Comment Structure**: Document public functions using descriptive headers in C implementation files:
   ```c
   /**
    * @brief Allocates dynamic heap space.
    * 
    * @param size Number of bytes to allocate.
    * @return void* Pointer to the allocated buffer, or NULL if out of memory.
    */
   void *kmalloc(size_t size);
   ```
3. **Hardware Boundaries**: Never perform direct I/O port writes outside of wrapper interfaces (`outb`, `inb`, `io_wait` defined in [pic.h](include/pic.h)).
4. **Waiting in the kernel**: Kernel code is not interrupted by other tasks. It must call `task_wait`, `task_sleep` or `task_yield` when it has to wait, never loop until something changes. Kernel code that takes long calls `task_breathe()`.
5. **Interrupt handlers**: Only store what happened and wake a task. Drawing and files belong in tasks.
6. **Shared code**: Files in `lib/` are built into the kernel and into programs, so they must not call either one's own functions.
