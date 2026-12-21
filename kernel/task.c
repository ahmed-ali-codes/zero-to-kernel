/* ============================================================================
 * kernel/task.c — Multitasking
 *
 * Purpose : Keeps the list of tasks and decides which one runs next. Every
 *           task has its own kernel stack; switching tasks means saving the
 *           stack pointer of one and loading that of another
 *           (task_switch_stack in interrupts.asm).
 * ============================================================================ */

#include "../include/task.h"
#include "../include/gdt.h"
#include "../include/memory.h"
#include "../include/paging.h"
#include "../include/pmm.h"
#include "../include/screen.h"
#include "../include/syscall.h"
#include "../include/timer.h"

#define KERNEL_STACK_PAGES  4
#define STACK_MARK          0x4B415453u  /* at the far end of each stack */
#define TICK_MS             (1000 / TIMER_HZ)
#define EFLAGS_INTERRUPTS   0x202

typedef enum { UNUSED, READY, WAITING, SLEEPING, ENDED } state_t;

typedef struct {
    state_t     state;
    char        name[TASK_NAME_MAX];
    char        cwd[FS_MAX_FILENAME];
    uint32_t   *space;
    uint32_t   *stack;            /* lowest address of the kernel stack */
    uint32_t    esp;              /* saved while another task runs */
    uint32_t    heap_end;
    const void *event;            /* what a WAITING task waits for */
    uint32_t    wake_at;          /* tick that ends SLEEPING */
    int         killed;           /* must end before returning to user mode */
    int         crashed;
    int         exit_code;
} task_t;

static task_t tasks[TASK_MAX];
static int current     = 0;
static int foreground  = 0;       /* program that has the keyboard, 0 = shell */
static int output_held = 0;

/* interrupts.asm */
extern void task_switch_stack(uint32_t *save_esp, uint32_t new_esp);
extern void interrupt_return(void);

static uint32_t disable_interrupts(void) {
    uint32_t flags;
    __asm__ volatile ("pushf; pop %0; cli" : "=r"(flags) : : "memory");
    return flags;
}

static void restore_interrupts(uint32_t flags) {
    __asm__ volatile ("push %0; popf" : : "r"(flags) : "memory", "cc");
}

/* --------------------------------------------------------------------------
 * Switching
 * -------------------------------------------------------------------------- */
static int next_ready(void) {
    for (int i = 1; i <= TASK_MAX; i++) {
        int id = (current + i) % TASK_MAX;
        if (tasks[id].state == READY) return id;
    }
    return -1;
}

/* Run the next ready task. Returns when this task gets its turn again.
 * Interrupts must be disabled. */
static void schedule(void) {
    if (current != 0 && tasks[current].stack[0] != STACK_MARK) {
        terminal_writestring("\n*** KERNEL STACK OVERFLOW *** System halted.\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }

    int next;
    while ((next = next_ready()) < 0) {
        /* Nothing to do: sleep until an interrupt makes a task ready */
        __asm__ volatile ("sti; hlt; cli");
    }
    if (next == current) return;

    task_t *old = &tasks[current];
    current = next;
    if (tasks[next].stack) {
        gdt_set_kernel_stack((uint32_t)tasks[next].stack + KERNEL_STACK_PAGES * PAGE_SIZE);
    }
    paging_switch(tasks[next].space);
    task_switch_stack(&old->esp, tasks[next].esp);
}

/* --------------------------------------------------------------------------
 * Starting and ending
 * -------------------------------------------------------------------------- */
void task_init(void) {
    strcpy(tasks[0].name, "shell");
    tasks[0].space = paging_kernel_space();
    tasks[0].state = READY;
}

int task_create(const char *name, const char *cwd, uint32_t *space,
                uint32_t entry, uint32_t stack, uint32_t heap) {
    int id = 1;
    while (id < TASK_MAX && tasks[id].state != UNUSED) id++;
    if (id == TASK_MAX) return -1;

    task_t *t = &tasks[id];
    memset(t, 0, sizeof(*t));
    t->stack = pmm_alloc_pages(KERNEL_STACK_PAGES);
    if (!t->stack) return -1;
    t->stack[0] = STACK_MARK;

    /* Fill the new stack as if the program had just been interrupted at its
     * first instruction, so "returning" to it starts it */
    uint32_t *top = (uint32_t *)((uint32_t)t->stack + KERNEL_STACK_PAGES * PAGE_SIZE -
                                 sizeof(registers_t));
    registers_t *regs = (registers_t *)top;
    memset(regs, 0, sizeof(*regs));
    regs->ds      = GDT_USER_DATA_SEG;
    regs->eip     = entry;
    regs->cs      = GDT_USER_CODE_SEG;
    regs->eflags  = EFLAGS_INTERRUPTS;
    regs->useresp = stack;
    regs->ss      = GDT_USER_DATA_SEG;

    /* What task_switch_stack pops: four registers and a return address */
    *--top = (uint32_t)interrupt_return;
    for (int i = 0; i < 4; i++) *--top = 0;
    t->esp = (uint32_t)top;

    strncpy(t->name, name, TASK_NAME_MAX - 1);
    strcpy(t->cwd, cwd);
    t->space    = space;
    t->heap_end = heap;
    t->state    = READY;             /* last: from here on it can run */
    return id;
}

void task_exit(int code) {
    disable_interrupts();
    tasks[current].exit_code = code;
    tasks[current].state     = ENDED;
    task_wake(&tasks[current]);
    /* The stack in use is released by the shell, after switching away */
    schedule();
    for (;;) { }
}

void task_crash(const char *reason, uint32_t address) {
    task_t *t = &tasks[current];
    task_wait_for_output();
    if (!t->killed) {
        t->crashed = 1;
        terminal_printf("\n%s crashed: %s (address 0x%x)\n", t->name, reason, address);
    }
    task_exit(-1);
}

int task_kill(int id) {
    if (id < 1 || id >= TASK_MAX) return -1;
    uint32_t flags = disable_interrupts();
    task_t *t = &tasks[id];
    int found = t->state != UNUSED && t->state != ENDED;
    if (found) {
        t->killed = 1;
        t->state  = READY;           /* also ends any waiting */
    }
    restore_interrupts(flags);
    return found ? 0 : -1;
}

static void release(int id) {
    paging_destroy(tasks[id].space);
    pmm_free_pages(tasks[id].stack, KERNEL_STACK_PAGES);
    tasks[id].state = UNUSED;
}

/* --------------------------------------------------------------------------
 * Waiting
 * -------------------------------------------------------------------------- */
static void block(state_t state) {
    uint32_t flags = disable_interrupts();
    if (!tasks[current].killed) {
        tasks[current].state = state;
        schedule();
    }
    restore_interrupts(flags);
}

void task_yield(void) {
    block(READY);
}

void task_wait(const void *event) {
    tasks[current].event = event;
    block(WAITING);
}

void task_wake(const void *event) {
    for (int i = 0; i < TASK_MAX; i++) {
        if (tasks[i].state == WAITING && tasks[i].event == event) tasks[i].state = READY;
    }
}

void task_sleep(uint32_t milliseconds) {
    /* One extra tick, because the current one has already started */
    tasks[current].wake_at = timer_get_ticks() + milliseconds / TICK_MS +
                             (milliseconds % TICK_MS != 0) + 1;
    block(SLEEPING);
}

void task_hold_output(int hold) {
    output_held = hold;
    if (!hold) task_wake(&output_held);
}

void task_wait_for_output(void) {
    while (output_held && !task_is_foreground() && !task_is_killed()) task_wait(&output_held);
}

/* --------------------------------------------------------------------------
 * The running task
 * -------------------------------------------------------------------------- */
int         task_id(void)            { return current; }
const char *task_cwd(void)           { return tasks[current].cwd; }
uint32_t   *task_space(void)         { return tasks[current].space; }
uint32_t   *task_heap_end(void)      { return &tasks[current].heap_end; }
int         task_is_killed(void)     { return tasks[current].killed; }
int         task_is_foreground(void) { return current == foreground; }

/* --------------------------------------------------------------------------
 * The shell
 * -------------------------------------------------------------------------- */
void task_run_foreground(int id) {
    uint32_t flags = disable_interrupts();
    foreground = id;
    while (tasks[id].state != ENDED) task_wait(&tasks[id]);
    foreground = 0;
    restore_interrupts(flags);

    if (terminal_col() != 0) terminal_putchar('\n');
    if (tasks[id].killed) {
        terminal_printf("%s stopped.\n", tasks[id].name);
    } else if (!tasks[id].crashed && tasks[id].exit_code != 0) {
        terminal_printf("%s ended with code %d.\n", tasks[id].name, tasks[id].exit_code);
    }
    release(id);
}

void task_clean_up(void) {
    for (int id = 1; id < TASK_MAX; id++) {
        if (tasks[id].state != ENDED) continue;
        const char *how = tasks[id].killed ? "stopped" : tasks[id].crashed ? "crashed" : "finished";
        if (terminal_col() != 0) terminal_putchar('\n');
        terminal_printf("[%d] %s %s.\n", id, tasks[id].name, how);
        release(id);
    }
}

void task_print_list(void) {
    static const char *const names[] = {"", "ready", "waiting", "sleeping", "ended"};
    for (int id = 0; id < TASK_MAX; id++) {
        if (tasks[id].state == UNUSED) continue;
        terminal_printf("  [%d] %-24s %s\n", id, tasks[id].name,
                        id == current ? "running" : names[tasks[id].state]);
    }
}

/* --------------------------------------------------------------------------
 * Interrupts
 * -------------------------------------------------------------------------- */
void task_tick(uint32_t now) {
    for (int i = 0; i < TASK_MAX; i++) {
        if (tasks[i].state == SLEEPING && (int32_t)(now - tasks[i].wake_at) >= 0) {
            tasks[i].state = READY;
        }
    }
}

void task_interrupt_key(void) {
    if (foreground) task_kill(foreground);
}

/* Called at the end of every interrupt. Only programs are switched away from
 * here; see task.h. */
void task_before_return(registers_t *regs, int switch_task) {
    if ((regs->cs & 3) == 0) return;       /* interrupted the kernel */
    if (switch_task) task_yield();
    if (tasks[current].killed) task_exit(-1);
}
