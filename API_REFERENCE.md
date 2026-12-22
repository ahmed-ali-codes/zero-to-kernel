# MiniOS Kernel API Reference

This document provides function signatures, descriptions, parameters, return values, and usage details for the public subsystems of MiniOS.

---

## 1. Terminals and Drawing (`terminal.h`, `draw.h`)

### Terminal output
```c
void terminal_putchar(char c);
void terminal_writestring(const char *str);
void terminal_printf(const char *fmt, ...);
void terminal_setcolor(vga_color_t fg, vga_color_t bg);
void terminal_clear(void);
```
- **Description**: Print to the terminal of the running task, whether it is in a window or on the text screen. `\n`, `\t` and `\b` work as usual, and the terminal scrolls at the bottom. `terminal_printf` supports `%s`, `%d`, `%u`, `%x` and `%c`.

### `terminal_read_key`
```c
int terminal_read_key(void);
```
- **Description**: Waits for a key while other tasks run.
- **Return**: The character, or a code from [keys.h](include/keys.h) for keys such as arrows. A negative error if another program has the keyboard, `0` if the task is being stopped.

### Drawing (kernel and programs)
```c
void draw_rect(const surface_t *s, rect_t r, uint32_t color);
void draw_border(const surface_t *s, rect_t r, uint32_t color);
void draw_line(const surface_t *s, int x1, int y1, int x2, int y2, uint32_t color);
void draw_text(const surface_t *s, int x, int y, const char *text, uint32_t color);
```
- **Description**: Draw into a block of pixels in memory. Colours are `0xRRGGBB`. Anything outside the surface is left out, so coordinates need no checks.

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

## 3. Windows (`window.h`)

Declared in [include/window.h](include/window.h). These are the kernel's functions; programs use [user/window.h](user/window.h), see section 7.

### `window_new` / `window_remove`
```c
window_t *window_new(const char *title, int width, int height);
void window_remove(window_t *w);
```
- **Description**: Opens a window in front, or takes one off the screen.
- **Return**: `NULL` if there are already 16 windows.

### `window_send`
```c
void window_send(window_t *w, int type, int x, int y, int key, int modifiers);
```
- **Description**: Queues an event for the program that owns the window.

---

## 4. Filesystem (`filesystem.h`)

Declared in [filesystem.h](include/filesystem.h). All paths are absolute; use `path_resolve` to get one. Functions return a negative `ERR_` code from [syscall.h](include/syscall.h) if they fail.

### `fs_lock` / `fs_unlock`
```c
int fs_lock(void);
void fs_unlock(void);
```
- **Description**: Put every use of the functions below between these two, because other tasks run while the disk is busy.
- **Return**: `0`, or `-1` if the task was killed while waiting. It then does not have the lock.

### `fs_init`
```c
const char *fs_init(void);
```
- **Description**: Uses the FAT16 disk if there is one, otherwise RAM. Creates `/root` and `/desktop` if they are missing.
- **Return**: Text for the boot screen.

### `path_resolve` (`path.h`)
```c
int path_resolve(const char *cwd, const char *arg, char *out);
```
- **Description**: Turns `arg` into an absolute path, relative to `cwd`. Handles `.`, `..` and repeated slashes. `out` holds `PATH_MAX` bytes.
- **Return**: `0` on success, negative if the path is too long.

### `fs_create`
```c
int fs_create(const char *path, int is_dir);
```
- **Description**: Creates an empty file, or a directory if `is_dir` is not 0.
- **Return**: `0` or an error.

### `fs_write`
```c
int fs_write(const char *path, const void *data, size_t len);
```
- **Description**: Replaces the contents of a file. The old contents survive a failed write.
- **Return**: `len` or an error.

### `fs_read`
```c
int fs_read(const char *path, uint32_t offset, void *buf, size_t len);
```
- **Description**: Reads up to `len` bytes of a file, starting at `offset`.
- **Return**: Number of bytes read or an error.

### `fs_size` / `fs_load`
```c
int fs_size(const char *path);
int fs_load(const char *path, void **data);
```
- **Description**: `fs_load` reads the whole file into new memory; release it with `kfree`.
- **Return**: The size in bytes or an error.

### `fs_list`
```c
int fs_list(const char *dir, void *entries, uint32_t size, int max);
```
- **Description**: Stores up to `max` entries of a directory, unsorted.
- **Return**: How many entries there are, which may be more than `max`, or an error.

### `fs_delete`
```c
int fs_delete(const char *path);
```
- **Description**: Permanently deletes a file or an empty directory.
- **Return**: `0` or an error, e.g. `ERR_NOT_EMPTY`.

---

## 5. Clock and Power (`rtc.h`, `power.h`)

### `rtc_read`
```c
int rtc_read(rtc_time_t *out);
```
- **Description**: Reads the current date and time from the CMOS clock, in the time zone of the settings.
- **Return**: `0` on success, `-1` if no stable reading was possible.
- `rtc_packed()` returns the same in one number (`PACK_TIME` in [syscall.h](include/syscall.h)), or 0.

### `power_off`
```c
void power_off(void);
```
- **Description**: Powers off the virtual machine (QEMU or VirtualBox), or halts the CPU elsewhere. Never returns.

### `pci_find` (`pci.h`)
See [pci.h](include/pci.h): finds a device by its class, switches it on and tells its ports.

### `sound_play` / `sound_volume` (`sound.h`)
```c
int sound_play(const int16_t *frames, uint32_t count);
int sound_volume(int percent);
```
- **Description**: `sound_play` queues sound of the running task, at 48000 frames per second with a left and a right sample each. It waits while more than 170 ms are queued.
- **Return**: `sound_play` returns `0`, `sound_volume` the volume. Both return `ERR_NO_SOUND` without a card.

### `settings_load` / `settings_change` (`settings.h`)
See [settings.h](include/settings.h): what the user has chosen. The current values are in `settings`.

### `clipboard_set` / `clipboard_text` (`clipboard.h`)
See [clipboard.h](include/clipboard.h): the text for copy and paste.

### `drag_request` / `drag_read` (`drag.h`)
See [drag.h](include/drag.h): the files that are dragged with the mouse.

### `undo_push` / `undo_pop` (`undo.h`)
See [undo.h](include/undo.h): the last changes to files, as text.

---

## 6. Tasks and Programs (`task.h`, `program.h`)

### `program_start`
```c
int program_start(const char *path, const char *line, const char *cwd, terminal_t *terminal);
```
- **Description**: Loads an ELF program and starts it on a terminal. `line` is split at spaces into `argv`.
- **Return**: Task id or an error.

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

## 7. Functions for Programs

Functions that return an `int` return a negative error code if they fail; `error_text()` turns it into words. The system calls behind them are listed in [syscall.h](include/syscall.h).

From [user/lib.h](user/lib.h):

| Function | Description |
|---|---|
| `exit(code)` | End the program. Returning from `main` does the same |
| `sleep_ms(ms)`, `uptime_ms()`, `my_id()` | Pause, time since boot, own task id |
| `print(text)`, `printf(format, ...)` | Print on the terminal |
| `read_key()`, `read_line(buffer, size)` | Wait for input; fails in the background |
| `clear_screen()`, `set_color(text, background)`, `move_cursor(row, column)`, `put_at(...)` | Full-screen text programs |
| `file_size(path)`, `file_info(path, info)` | Size and type |
| `read_file(path, offset, buffer, size)` | Number of bytes read |
| `load_file(path, &text)` | Whole file in new memory; `free()` it |
| `write_file(path, data, size)` | Create or replace a file |
| `append_file(path, data, size, expected)` | Add to the end. `expected` is the final size if it is known, or 0 |
| `watch_copying(step)` | `step(kb)` is called after each piece that `copy_file()` has copied. If it returns 0, the copy stops with `ERR_STOPPED` |
| `create_file(path)`, `make_directory(path)`, `delete_file(path)` | Create and delete |
| `copy_file(from, to)`, `move_file(from, to)` | Files or whole directories. They never replace anything |
| `delete_all(path)` | Delete a file, or a directory with everything in it, for good |
| `free_name(directory, name, path)` | A path that is not in use: "a.txt", "a 2.txt", ... |
| `trash_put(path)`, `trash_restore(name, path)` | The trash, see [user/trash.h](user/trash.h) |
| `history_start()`, `history_finish(label)`, `history_undo(message)`, `history_redo(message)` | Undo and redo for changes to files, see [user/history.h](user/history.h) |
| `open_path(path)` | Open any file with the right program, see [user/open_path.h](user/open_path.h) |
| `join_arguments(argc, argv, first, path)` | Put a file name with spaces together again |
| `decimal_add(a, b, out)` and others | Decimal numbers, see [user/decimal.h](user/decimal.h) |
| `read_directory(path, &entries)` | Entries sorted by name; `free()` them |
| `find_files(directory, text, max, &results)` | Everything below a directory with this text in its name; `free()` the results |
| `malloc(bytes)`, `free(memory)` | Memory; `NULL` if none is left |
| `more_memory(bytes)` | New zeroed memory that stays until the program ends |
| `start_program(path, line)`, `wait_for(id, result)`, `kill(id)` | Other programs |
| `get_time(time)`, `get_system(info)` | Date and time, memory and disk |
| `get_settings(&settings)`, `change_settings(&settings, save)` | Volume, time zone and colours |
| `get_screen(&screen)`, `show_wallpaper(pixels, width, height)` | Size of the screen, picture behind the windows |
| `copy_screen(pixels, width, height)` | What is on the screen, without the mouse pointer; the size has to be that of `get_screen()` |
| `copy_text(...)`, `paste_text(...)` | The clipboard |
| `start_drag(paths, length, label)` | Files are dragged out of our window from now on. Tabs separate the paths |
| `dropped_paths(&paths)` | What was dragged, after `EVENT_DROP`; to move or copy it, see [user/dropped.h](user/dropped.h) |
| `notice(text)` | A short message above the taskbar |
| `beep(frequency, ms)`, `play(samples, frames)` | Sound; the program can go on while it is played |
| `volume(percent)` | Set the volume; `-1` only returns it |
| `set_unsaved(yes)` | Do we have work that is not saved? The user is asked before MiniOS ends |
| `power_off(anyway)`, `restart(anyway)` | The virtual machine. `ERR_UNSAVED` if there is unsaved work and `anyway` is 0 |

From [user/window.h](user/window.h):

| Function | Description |
|---|---|
| `window_open(&w, title, width, height)` | Open a window; fails in text mode |
| `window_show(&w)`, `window_show_part(&w, part)` | Show what was drawn on `w.surface` |
| `window_resizable(&w, min_width, min_height)` | Let the user change the size |
| `window_resized(&w, &event)` | Call it for `EVENT_RESIZE`, then draw everything again |
| `next_event(&event, timeout_ms)` | `1` for an event, `0` after the time is over; `-1` waits forever |
| `window_close(&w)` | Close it. Ending the program does the same |
| `open_terminal(command)` | Open a terminal window that runs a command |
| `draw_centered(...)`, `draw_button(...)` | Text in the middle of a rectangle, buttons |

Events: `EVENT_KEY`, `EVENT_MOUSE_DOWN`, `EVENT_MOUSE_UP`, `EVENT_MOUSE_MOVE`, `EVENT_SCROLL`, `EVENT_CLOSE`, `EVENT_RESIZE`, `EVENT_RIGHT_DOWN`, `EVENT_DRAG` (files are held over the window; -1, -1 when they leave) and `EVENT_DROP`. Clicks and drops also tell which of Shift, Ctrl and Alt are held. For a right-click menu, see [menu.h](include/menu.h). The keys are in [keys.h](include/keys.h); with Ctrl, a letter comes as the small letter and `MOD_CTRL`.
