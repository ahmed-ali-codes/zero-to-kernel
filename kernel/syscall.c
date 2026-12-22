/* ============================================================================
 * kernel/syscall.c — System Call Handler
 *
 * Purpose : Carries out the requests listed in syscall.h. Nothing a program
 *           passes in is trusted: every address is checked against its own
 *           pages before the kernel reads or writes there.
 * ============================================================================ */

#include "../include/syscall.h"
#include "../include/clipboard.h"
#include "../include/desktop.h"
#include "../include/drag.h"
#include "../include/filesystem.h"
#include "../include/idt.h"
#include "../include/memory.h"
#include "../include/paging.h"
#include "../include/pmm.h"
#include "../include/power.h"
#include "../include/program.h"
#include "../include/rtc.h"
#include "../include/settings.h"
#include "../include/sound.h"
#include "../include/task.h"
#include "../include/terminal.h"
#include "../include/timer.h"
#include "../include/undo.h"
#include "../include/window.h"

#define WRITE_CHUNK    256          /* let other tasks run in between */
#define MAX_FILE_SIZE  0x7FFFFFFFu
#define MAX_ENTRIES    100000u      /* keeps size calculations from overflowing */
#define RESERVED_KB    1024         /* RAM that programs cannot use up */
#define STACK_GAP      0x100000u    /* keep the heap away from the stack */
#define LINE_MAX       256

/* --------------------------------------------------------------------------
 * Checking what the program passed in
 * -------------------------------------------------------------------------- */
static int readable(uint32_t addr, uint32_t size) {
    return paging_allowed(task_space(), addr, size, 0);
}

static int writable(uint32_t addr, uint32_t size) {
    return paging_allowed(task_space(), addr, size, 1);
}

static int get_text(uint32_t addr, char *out, int size) {
    for (int i = 0; i < size; i++, addr++) {
        if (!readable(addr, 1)) return ERR_FAILED;
        out[i] = *(const char *)addr;
        if (out[i] == '\0') return 0;
    }
    return ERR_PATH_TOO_LONG;
}

/* Read a path and make it absolute */
static int get_path(uint32_t addr, char *out) {
    char path[LINE_MAX];
    int result = get_text(addr, path, sizeof(path));
    if (result < 0) return result;
    return path_resolve(task_cwd(), path, out) < 0 ? ERR_PATH_TOO_LONG : 0;
}

/* --------------------------------------------------------------------------
 * Terminal
 * -------------------------------------------------------------------------- */
static int sys_write(uint32_t text, uint32_t len) {
    if (!readable(text, len)) return ERR_FAILED;
    for (uint32_t done = 0; done < len && !task_is_killed(); ) {
        uint32_t n = len - done < WRITE_CHUNK ? len - done : WRITE_CHUNK;
        terminal_wait_for_turn();
        terminal_write((const char *)text + done, n);
        done += n;
        if (done < len) task_yield();
    }
    return (int)len;
}

static int sys_put_at(int row, int col, uint32_t text, uint32_t len) {
    if (!readable(text, len)) return ERR_FAILED;
    terminal_put_at(row, col, (const char *)text, len);
    return 0;
}

static int sys_cursor(int row, int col) {
    if (row >= 0 || col >= 0) terminal_setcursor(row, col);
    return terminal_row() * 256 + terminal_col();
}

/* --------------------------------------------------------------------------
 * Files. `path` is already absolute.
 * -------------------------------------------------------------------------- */
static int sys_read_file(const char *path, uint32_t offset, uint32_t buf, uint32_t size) {
    if (size > MAX_FILE_SIZE || !writable(buf, size)) return ERR_FAILED;
    return fs_read(path, offset, (void *)buf, size);
}

static int sys_write_file(const char *path, uint32_t data, uint32_t size) {
    if (size > MAX_FILE_SIZE || !readable(data, size)) return ERR_FAILED;
    int existed = fs_size(path) != ERR_NOT_FOUND;
    int result  = existed ? 0 : fs_create(path, 0);
    if (result == 0) result = fs_write(path, (const void *)data, size);
    if (result < 0 && !existed) fs_delete(path);     /* no empty file instead */
    return result;
}

static int sys_append(const char *path, uint32_t data, uint32_t size, uint32_t expected) {
    if (size > MAX_FILE_SIZE || expected > MAX_FILE_SIZE || !readable(data, size)) return ERR_FAILED;
    return fs_append(path, (const void *)data, size, expected);
}

/* How much of file_info_t the program knows, or 0 if that makes no sense */
static uint32_t info_size(uint32_t size) {
    if (size == 0) return offsetof(file_info_t, modified);
    return size == sizeof(file_info_t) ? size : 0;
}

static int sys_file_info(const char *path, uint32_t info, uint32_t size) {
    file_info_t found;
    size = info_size(size);
    if (!size || !writable(info, size)) return ERR_FAILED;
    int result = fs_info(path, &found);
    if (result == FS_OK) memcpy((void *)info, &found, size);
    return result;
}

static int sys_list_dir(const char *path, uint32_t entries, uint32_t max,
                        uint32_t size) {
    size = info_size(size);
    if (!size || max > MAX_ENTRIES || !writable(entries, max * size)) return ERR_FAILED;
    return fs_list(path, (void *)entries, size, (int)max);
}

static int sys_go_to(const char *path) {
    if (!fs_is_dir(path)) return ERR_NO_DIRECTORY;
    task_set_cwd(path);
    return 0;
}

static int locked_file_call(const registers_t *r, const char *path) {
    switch (r->eax) {
        case SYS_FILE_SIZE:  return fs_size(path);
        case SYS_READ_FILE:  return sys_read_file(path, r->ecx, r->edx, r->esi);
        case SYS_WRITE_FILE: return sys_write_file(path, r->ecx, r->edx);
        case SYS_APPEND:     return sys_append(path, r->ecx, r->edx, r->esi);
        case SYS_FILE_INFO:  return sys_file_info(path, r->ecx, r->edx);
        case SYS_LIST_DIR:   return sys_list_dir(path, r->ecx, r->edx, r->esi);
        case SYS_CREATE:     return fs_create(path, r->ecx != 0);
        case SYS_DELETE:     return fs_delete(path);
        case SYS_GO_TO:      return sys_go_to(path);
        case SYS_MOVE: {
            char new_path[PATH_MAX];
            int result = get_path(r->ecx, new_path);
            return result < 0 ? result : fs_move(path, new_path);
        }
        case SYS_START: {
            char line[LINE_MAX];
            if (get_text(r->ecx, line, sizeof(line)) < 0) return ERR_FAILED;
            return program_start(path, line, task_cwd(), task_terminal());
        }
    }
    return ERR_FAILED;
}

static int file_call(const registers_t *r) {
    char path[PATH_MAX];
    int result = get_path(r->ebx, path);
    if (result < 0) return result;
    if (fs_lock() < 0) return ERR_FAILED;
    result = locked_file_call(r, path);
    fs_unlock();
    return result;
}

/* --------------------------------------------------------------------------
 * Memory, tasks and the machine
 * -------------------------------------------------------------------------- */
static uint32_t sys_grow(uint32_t bytes) {
    uint32_t *end   = task_heap_end();
    uint32_t  start = *end;
    if (bytes > USER_END - STACK_GAP - start) return 0;

    /* The page that holds the current end is already mapped, unless the end
     * is exactly on a page boundary */
    uint32_t page = (start + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    for (; page < start + bytes; page += PAGE_SIZE) {
        /* After a failure, pages mapped so far are found again next time */
        if (pmm_free_kb() < RESERVED_KB || paging_map(task_space(), page, 1) < 0) return 0;
    }
    *end = (start + bytes + 15) & ~15u;
    return start;
}

static int sys_kill(int id) {
    if (task_kill(id) < 0) return ERR_NOT_FOUND;
    task_yield();                   /* let it end now */
    return 0;
}

static int sys_tasks(uint32_t out, uint32_t max) {
    if (max > MAX_ENTRIES || !writable(out, max * sizeof(task_info_t))) return ERR_FAILED;
    return task_list((task_info_t *)out, (int)max);
}

static int sys_system(uint32_t out) {
    if (!writable(out, sizeof(system_info_t))) return ERR_FAILED;
    system_info_t *info = (system_info_t *)out;
    memset(info, 0, sizeof(*info));
    info->ram_kb      = pmm_ram_kb();
    info->ram_free_kb = pmm_free_kb();
    info->heap_bytes  = memory_used();
    if (fs_lock() < 0) return ERR_FAILED;
    strncpy(info->storage, fs_storage(&info->disk_kb, &info->disk_free_kb),
            sizeof(info->storage) - 1);
    fs_unlock();
    return 0;
}

/* --------------------------------------------------------------------------
 * Windows
 * -------------------------------------------------------------------------- */
static int sys_window_open(uint32_t title, int width, int height) {
    char text[LINE_MAX];
    if (get_text(title, text, sizeof(text)) < 0) return ERR_FAILED;
    return window_open(text, width, height);
}

static int sys_window_draw(int id, uint32_t pixels, uint32_t area) {
    int width, height;
    int result = window_size(id, &width, &height);
    if (result < 0) return result;
    if (!readable(area, sizeof(rect_t)) ||
        !readable(pixels, (uint32_t)(width * height) * sizeof(uint32_t))) return ERR_FAILED;
    return window_draw(id, (const uint32_t *)pixels, *(const rect_t *)area);
}

static int sys_screen(uint32_t info) {
    if (!writable(info, sizeof(screen_info_t))) return ERR_FAILED;
    return desktop_screen((screen_info_t *)info);
}

static int sys_screenshot(uint32_t pixels, int width, int height) {
    screen_info_t info;
    int result = desktop_screen(&info);
    if (result < 0) return result;
    if (width != info.width || height != info.height ||
        !writable(pixels, (uint32_t)(width * height) * sizeof(uint32_t))) return ERR_FAILED;
    return desktop_screenshot((uint32_t *)pixels);
}

static int sys_wallpaper(uint32_t pixels, int width, int height) {
    screen_info_t info;
    int result = desktop_screen(&info);
    if (result < 0 || !pixels) return result < 0 ? result : desktop_wallpaper(0);
    if (width != info.width || height != info.height ||
        !readable(pixels, (uint32_t)(width * height) * sizeof(uint32_t))) return ERR_FAILED;
    return desktop_wallpaper((const uint32_t *)pixels);
}

static int sys_window_event(uint32_t event, int timeout) {
    if (!writable(event, sizeof(event_t))) return ERR_FAILED;
    return window_next_event((event_t *)event, timeout);
}

static int sys_terminal(uint32_t command) {
    char text[LINE_MAX];
    if (get_text(command, text, sizeof(text)) < 0) return ERR_FAILED;
    return desktop_open_terminal(text);
}

static int sys_copy(uint32_t text, uint32_t length) {
    if (!readable(text, length)) return ERR_FAILED;
    return clipboard_set((const char *)text, length);
}

static int sys_paste(uint32_t buffer, uint32_t size) {
    uint32_t length = clipboard_length();
    if (size > length) size = length;
    if (!writable(buffer, size)) return ERR_FAILED;
    memcpy((void *)buffer, clipboard_text(), size);
    return (int)length;
}

static int sys_drag(uint32_t paths, uint32_t length, uint32_t label) {
    char text[DRAG_LABEL_MAX];
    if (!readable(paths, length) || get_text(label, text, sizeof(text)) < 0) return ERR_FAILED;
    return drag_request((const char *)paths, length, text);
}

static int sys_dropped(uint32_t buffer, uint32_t size) {
    if (size > CLIPBOARD_MAX) size = CLIPBOARD_MAX;
    if (!writable(buffer, size)) return ERR_FAILED;
    return drag_read((char *)buffer, size);
}

static int sys_remember(uint32_t text, uint32_t length, int kind) {
    if (!readable(text, length)) return ERR_FAILED;
    return undo_push((const char *)text, length, kind);
}

static int sys_undo(uint32_t buffer, uint32_t size, int redo) {
    if (!writable(buffer, size)) return ERR_FAILED;
    return undo_pop((char *)buffer, size, redo);
}

static int sys_notice(uint32_t text) {
    char copy[DRAG_LABEL_MAX];
    if (get_text(text, copy, sizeof(copy)) < 0) return ERR_FAILED;
    desktop_notice(copy);
    return 0;
}

static int sys_sound(uint32_t samples, uint32_t frames) {
    if (frames > MAX_FILE_SIZE / 4 || samples % 2 || !readable(samples, frames * 4)) return ERR_FAILED;
    return sound_play((const int16_t *)samples, frames);
}

static int system_call(const registers_t *r) {
    switch (r->eax) {
        case SYS_EXIT:
            task_exit((int)r->ebx);
        case SYS_SLEEP:
            task_sleep(r->ebx);
            return 0;
        case SYS_UPTIME:   return (int)(timer_get_ticks() * (1000 / TIMER_HZ));
        case SYS_ID:       return task_id();
        case SYS_GROW:     return (int)sys_grow(r->ebx);

        case SYS_WRITE:    return sys_write(r->ebx, r->ecx);
        case SYS_READ_KEY: return terminal_read_key();
        case SYS_CLEAR:
            terminal_wait_for_turn();
            terminal_clear();
            return 0;
        case SYS_COLOR:
            terminal_setcolor(r->ebx & 15, r->ecx & 15);
            return 0;
        case SYS_CURSOR:   return sys_cursor((int)r->ebx, (int)r->ecx);
        case SYS_PUT_AT:   return sys_put_at((int)r->ebx, (int)r->ecx, r->edx, r->esi);
        case SYS_TEXT_SIZE: return terminal_size();
        case SYS_HOLD:
            terminal_hold(r->ebx != 0);
            return 0;

        case SYS_FILE_SIZE: case SYS_READ_FILE: case SYS_WRITE_FILE:
        case SYS_FILE_INFO: case SYS_LIST_DIR:  case SYS_CREATE:
        case SYS_DELETE:    case SYS_GO_TO:     case SYS_START:
        case SYS_MOVE:      case SYS_APPEND:
            return file_call(r);

        case SYS_WAIT:
            if (!writable(r->ecx, sizeof(task_result_t))) return ERR_FAILED;
            return task_wait_for((int)r->ebx, (task_result_t *)r->ecx);
        case SYS_COLLECT:
            if (!writable(r->ebx, sizeof(task_result_t))) return ERR_FAILED;
            return task_collect((task_result_t *)r->ebx);
        case SYS_KILL:     return sys_kill((int)r->ebx);
        case SYS_TASKS:    return sys_tasks(r->ebx, r->ecx);

        case SYS_WINDOW_OPEN:  return sys_window_open(r->ebx, (int)r->ecx, (int)r->edx);
        case SYS_WINDOW_DRAW:  return sys_window_draw((int)r->ebx, r->ecx, r->edx);
        case SYS_WINDOW_EVENT: return sys_window_event(r->ebx, (int)r->ecx);
        case SYS_WINDOW_LIMITS:
            return window_limits((int)r->ebx, (int)r->ecx, (int)r->edx);
        case SYS_WINDOW_SIZE:  return window_set_size((int)r->ebx, (int)r->ecx, (int)r->edx);
        case SYS_WINDOW_CLOSE: return window_close((int)r->ebx);
        case SYS_COPY:         return sys_copy(r->ebx, r->ecx);
        case SYS_PASTE:        return sys_paste(r->ebx, r->ecx);
        case SYS_DRAG:         return sys_drag(r->ebx, r->ecx, r->edx);
        case SYS_DROPPED:      return sys_dropped(r->ebx, r->ecx);
        case SYS_REMEMBER:     return sys_remember(r->ebx, r->ecx, (int)r->edx);
        case SYS_UNDO:         return sys_undo(r->ebx, r->ecx, (int)r->edx);
        case SYS_NOTICE:       return sys_notice(r->ebx);
        case SYS_SOUND:        return sys_sound(r->ebx, r->ecx);
        case SYS_VOLUME:       return sound_volume((int)r->ebx);
        case SYS_SETTINGS:
            if (!writable(r->ebx, sizeof(settings_t))) return ERR_FAILED;
            *(settings_t *)r->ebx = settings;
            return 0;
        case SYS_CHANGE: {
            if (!readable(r->ebx, sizeof(settings_t))) return ERR_FAILED;
            settings_t wanted = *(const settings_t *)r->ebx;
            return settings_change(&wanted, r->ecx != 0);
        }
        case SYS_SCREEN:       return sys_screen(r->ebx);
        case SYS_SCREENSHOT:   return sys_screenshot(r->ebx, (int)r->ecx, (int)r->edx);
        case SYS_WALLPAPER:    return sys_wallpaper(r->ebx, (int)r->ecx, (int)r->edx);
        case SYS_TERMINAL:     return sys_terminal(r->ebx);

        case SYS_TIME:
            if (!writable(r->ebx, sizeof(rtc_time_t))) return ERR_FAILED;
            return rtc_read((rtc_time_t *)r->ebx);
        case SYS_SYSTEM:   return sys_system(r->ebx);
        case SYS_UNSAVED:
            task_set_unsaved(r->ebx != 0);
            return 0;
        case SYS_POWER:
            if (!r->ecx && task_with_unsaved(0)) return ERR_UNSAVED;
            if (fs_lock() < 0) return ERR_FAILED;     /* not halfway a write */
            if (r->ebx == POWER_RESTART) power_restart();
            power_off();
    }
    return ERR_FAILED;
}

static void syscall_handler(registers_t *regs) {
    /* Disk access can take a while; keep the clock running */
    __asm__ volatile ("sti");
    int result = system_call(regs);
    __asm__ volatile ("cli");
    regs->eax = (uint32_t)result;
}

void syscall_install(void) {
    idt_set_handler(SYSCALL_VECTOR, syscall_handler);
}
