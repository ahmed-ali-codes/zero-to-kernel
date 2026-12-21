/* ============================================================================
 * kernel/syscall.c — System Call Handler
 *
 * Purpose : Carries out the requests listed in syscall.h. Nothing a program
 *           passes in is trusted: every address is checked against its own
 *           pages before the kernel reads or writes there.
 * ============================================================================ */

#include "../include/syscall.h"
#include "../include/filesystem.h"
#include "../include/idt.h"
#include "../include/keyboard.h"
#include "../include/paging.h"
#include "../include/pmm.h"
#include "../include/screen.h"
#include "../include/task.h"
#include "../include/timer.h"

#define FAILED         (-1)
#define WRITE_CHUNK    256          /* let other tasks run in between */
#define MAX_FILE_SIZE  0x7FFFFFFFu
#define RESERVED_KB    1024         /* RAM that programs cannot use up */
#define STACK_GAP      0x100000u    /* keep the heap away from the stack */

/* Read a path from the program and make it absolute */
static int get_path(uint32_t addr, char *out) {
    char path[FS_MAX_FILENAME];
    for (int i = 0; i < FS_MAX_FILENAME; i++, addr++) {
        if (!paging_allowed(task_space(), addr, 1, 0)) return -1;
        path[i] = *(const char *)addr;
        if (path[i] == '\0') return fs_resolve(task_cwd(), path, out);
    }
    return -1;                      /* too long */
}

static int sys_write(uint32_t text, uint32_t len) {
    if (!paging_allowed(task_space(), text, len, 0)) return FAILED;
    for (uint32_t done = 0; done < len && !task_is_killed(); ) {
        uint32_t n = len - done < WRITE_CHUNK ? len - done : WRITE_CHUNK;
        task_wait_for_output();
        terminal_write((const char *)text + done, n);
        done += n;
        if (done < len) task_yield();
    }
    return (int)len;
}

static int sys_read_file(uint32_t path_addr, uint32_t offset, uint32_t buf, uint32_t size) {
    char path[FS_MAX_FILENAME];
    if (get_path(path_addr, path) < 0 || size > MAX_FILE_SIZE) return FAILED;
    if (!paging_allowed(task_space(), buf, size, 1)) return FAILED;
    return fs_read(path, offset, (void *)buf, size);
}

static int sys_write_file(uint32_t path_addr, uint32_t data, uint32_t size) {
    char path[FS_MAX_FILENAME];
    if (get_path(path_addr, path) < 0 || size > MAX_FILE_SIZE) return FAILED;
    if (!paging_allowed(task_space(), data, size, 0)) return FAILED;
    if (fs_size(path) < 0 && fs_create(path) < 0) return FAILED;
    return fs_write(path, (const char *)data, size);
}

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

static void syscall_handler(registers_t *regs) {
    char path[FS_MAX_FILENAME];
    int  result = FAILED;

    /* Disk access can take a while; keep the clock running */
    __asm__ volatile ("sti");

    switch (regs->eax) {
        case SYS_EXIT:
            task_exit((int)regs->ebx);
        case SYS_WRITE:
            result = sys_write(regs->ebx, regs->ecx);
            break;
        case SYS_READ_KEY:
            result = task_is_foreground() ? (uint8_t)keyboard_getchar() : FAILED;
            break;
        case SYS_SLEEP:
            task_sleep(regs->ebx);
            result = 0;
            break;
        case SYS_UPTIME:
            result = (int)(timer_get_ticks() * (1000 / TIMER_HZ));
            break;
        case SYS_ID:
            result = task_id();
            break;
        case SYS_FILE_SIZE:
            if (get_path(regs->ebx, path) == 0) result = fs_size(path);
            break;
        case SYS_READ_FILE:
            result = sys_read_file(regs->ebx, regs->ecx, regs->edx, regs->esi);
            break;
        case SYS_WRITE_FILE:
            result = sys_write_file(regs->ebx, regs->ecx, regs->edx);
            break;
        case SYS_GROW:
            result = (int)sys_grow(regs->ebx);
            break;
        default:
            break;
    }
    __asm__ volatile ("cli");
    regs->eax = (uint32_t)result;
}

void syscall_install(void) {
    idt_set_handler(SYSCALL_VECTOR, syscall_handler);
}
