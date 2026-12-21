# MiniOS Kernel API Reference

This document provides function signatures, descriptions, parameters, return values, and usage details for the public subsystems of MiniOS.

---

## 1. VGA Screen Driver (`screen.h`)

Declared in [screen.h](include/screen.h). All functions print to the VGA memory buffer at `0xB8000`.

### `terminal_init`
```c
void terminal_init(void);
```
- **Description**: Initializes the VGA text terminal. Clears memory buffers, sets default colors to light grey text on a black background, and sets the hardware cursor to `(0, 0)`.

### `terminal_clear`
```c
void terminal_clear(void);
```
- **Description**: Clears the display screen by filling the 80x25 characters with blank characters (' ') with current color attributes.

### `terminal_putchar`
```c
void terminal_putchar(char c);
```
- **Description**: Prints a single character `c` to the screen at the current cursor position. Handles special control characters:
  - `\n`: Carriage return and moves cursor to the next line.
  - `\t`: Advances to the next 8-column tab stop.
  - `\b` (Backspace): Moves the cursor back one slot.
  - Auto-scrolls the screen if printing reaches the bottom row.

### `terminal_writestring`
```c
void terminal_writestring(const char *str);
```
- **Description**: Writes a null-terminated ASCII string to the console.
- **Parameters**: 
  - `str`: Pointer to the string character buffer.

### `terminal_printf`
```c
void terminal_printf(const char *fmt, ...);
```
- **Description**: Prints a formatted string to the console. Supported formats:
  - `%s`: Character string.
  - `%d` / `%u`: Signed and unsigned integers.
  - `%x`: Hexadecimal format.
  - `%c`: Individual character.

---

## 2. Heap Memory Manager (`memory.h`)

Declared in [memory.h](include/memory.h). Manages dynamic memory allocation.

### `kmalloc`
```c
void *kmalloc(size_t size);
```
- **Description**: Allocates a block of `size` bytes from the kernel heap.
- **Parameters**: 
  - `size`: Bytes to allocate.
- **Return**: Pointer to the allocated block, or `NULL` if heap memory is exhausted.

### `kfree`
```c
void kfree(void *ptr);
```
- **Description**: Deallocates memory previously reserved by `kmalloc`.
- **Parameters**:
  - `ptr`: Pointer returned by a previous `kmalloc` call.

### `memory_print_stats`
```c
void memory_print_stats(void);
```
- **Description**: Prints the total and free RAM and the heap bytes in use.

### `pmm_alloc_pages` / `pmm_free_pages` (`pmm.h`)
```c
void *pmm_alloc_pages(uint32_t count);
void pmm_free_pages(void *addr, uint32_t count);
```
- **Description**: Allocates or releases `count` neighbouring 4 KiB pages. New pages are not cleared.
- **Return**: Address of the first page, or `NULL` if there is no such run.

---

## 3. Keyboard Input Subsystem (`keyboard.h`)

Declared in [keyboard.h](include/keyboard.h).

### `keyboard_getchar`
```c
char keyboard_getchar(void);
```
- **Description**: Waits for a key while other tasks run, then returns the corresponding ASCII character.
- **Return**: The ASCII code of the key pressed. Handles Arrow keys via special control constants:
  - `KEY_UP_ARROW` (`0x11`)
  - `KEY_DOWN_ARROW` (`0x12`)
  - `KEY_RIGHT_ARROW` (`0x13`)
  - `KEY_LEFT_ARROW` (`0x14`)

### `keyboard_readline`
```c
int keyboard_readline(char *buf, size_t len);
```
- **Description**: Reads a full line of keyboard input until the user presses Enter (`\n`). Echoes printable characters to the screen. Supports Backspace.
- **Parameters**:
  - `buf`: Target character array buffer.
  - `len`: Capacity of the target buffer.
- **Return**: Number of characters read (excluding null terminator).

---

## 4. Filesystem (`filesystem.h`)

Declared in [filesystem.h](include/filesystem.h). All paths are absolute; use `fs_resolve` to get one.

### `fs_init`
```c
const char *fs_init(void);
```
- **Description**: Uses the FAT16 disk if there is one, otherwise RAM. Creates `/root` if it is missing.
- **Return**: Text for the boot screen.

### `fs_resolve`
```c
int fs_resolve(const char *cwd, const char *arg, char *out);
```
- **Description**: Turns `arg` into an absolute path, relative to `cwd`. Handles `.`, `..` and repeated slashes. `out` holds `FS_MAX_FILENAME` bytes.
- **Return**: `0` on success, `-1` if the path is too long.

### `fs_create`
```c
int fs_create(const char *name);
```
- **Description**: Creates a new empty file.
- **Parameters**:
  - `name`: Absolute path of the file (e.g., `/root/notes.txt`).
- **Return**: `0` on success, `-1` on failure (e.g., the name exists or the disk is full).

### `fs_create_dir`
```c
int fs_create_dir(const char *name);
```
- **Description**: Creates a new directory.
- **Return**: `0` on success, `-1` on error.

### `fs_write`
```c
int fs_write(const char *name, const char *data, size_t len);
```
- **Description**: Writes contents to a file, replacing its existing contents.
- **Parameters**:
  - `name`: Path of the target file.
  - `data`: Pointer to the source data buffer.
  - `len`: Length of data to write.
- **Return**: Number of bytes written, or `-1` on error. The old contents survive a failed write.

### `fs_read`
```c
int fs_read(const char *name, uint32_t offset, void *buf, size_t len);
```
- **Description**: Reads up to `len` bytes of a file, starting at `offset`.
- **Parameters**:
  - `name`: Path of the target file.
  - `buf`: Destination memory buffer.
  - `len`: Size of `buf`.
- **Return**: Number of bytes read, or `-1` if the file does not exist.

### `fs_size` / `fs_load`
```c
int fs_size(const char *name);
char *fs_load(const char *name, int *size);
```
- **Description**: `fs_size` returns the size in bytes, or `-1` if there is no such file. `fs_load` reads the whole file into new memory and adds a final `\0`; release it with `kfree`.

### `fs_delete`
```c
int fs_delete(const char *name);
```
- **Description**: Permanently deletes a file or an empty directory.
- **Return**: `0` on success, `-1` if the entry is not found, `-2` if the directory is not empty.

---

## 5. MiniEdit Text Editor (`editor.h`)

Declared in [editor.h](include/editor.h).

### `editor_open`
```c
void editor_open(const char *filename);
```
- **Description**: Launches the fullscreen console text editor (MiniEdit) for the specified file path. Loads content if the file exists, or sets up a new blank buffer. Blocks execution until `ESC` is pressed, which saves changes and returns control to the shell.
- **Parameters**:
  - `filename`: Absolute path to open or create.

---

## 6. Clock and Power (`rtc.h`, `power.h`)

### `rtc_read`
```c
int rtc_read(rtc_time_t *out);
```
- **Description**: Reads the current date and time from the CMOS clock.
- **Return**: `0` on success, `-1` if no stable reading was possible.

### `power_off`
```c
void power_off(void);
```
- **Description**: Powers off the virtual machine (QEMU or VirtualBox), or halts the CPU elsewhere. Never returns.

---

## 7. Tasks and Programs (`task.h`, `program.h`)

### `program_start`
```c
int program_start(const char *path, const char *line, const char *cwd);
```
- **Description**: Loads an ELF program and starts it. `line` is split at spaces into `argv`.
- **Return**: Task id, or `-1` after printing an error.

### `task_wait` / `task_wake`
```c
void task_wait(const void *event);
void task_wake(const void *event);
```
- **Description**: `task_wait` lets other tasks run until `task_wake` is called with the same address, or the task is killed. Interrupt handlers may call `task_wake`.

### `task_sleep` / `task_kill`
```c
void task_sleep(uint32_t milliseconds);
int task_kill(int id);
```
- **Description**: Pauses the running task; asks a program to stop.

---

## 8. System Calls (for programs)

Programs use the functions in [user/lib.h](user/lib.h):

| Function | Description |
|---|---|
| `exit(code)` | End the program. Returning from `main` does the same |
| `write(text, length)`, `print(text)` | Print on the screen |
| `read_key()` | Wait for a key; `-1` in the background |
| `sleep_ms(ms)` | Pause |
| `uptime_ms()` | Time since boot |
| `my_id()` | Own task id |
| `file_size(path)` | Size in bytes, or `-1` |
| `read_file(path, offset, buffer, size)` | Number of bytes read, or `-1` |
| `write_file(path, data, size)` | Create or replace a file; bytes written, or `-1` |
| `more_memory(bytes)` | New zeroed memory, or `NULL` |
