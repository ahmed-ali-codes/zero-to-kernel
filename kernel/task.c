/* ============================================================================
 * kernel/task.c — Multitasking
 *
 * Purpose : Keeps the list of tasks and decides which one runs next. Every
 *           task has its own kernel stack; switching tasks means saving the
 *           stack pointer of one and loading that of another
 *           (task_switch_stack in interrupts.asm).
 * ============================================================================ */

#include "../include/task.h"
#include "../include/desktop.h"
#include "../include/gdt.h"
#include "../include/memory.h"
#include "../include/paging.h"
#include "../include/pmm.h"
#include "../include/sound.h"
#include "../include/terminal.h"
#include "../include/syscall.h"
#include "../include/timer.h"
#include "../include/window.h"

#define KERNEL_STACK_PAGES  4
#define STACK_MARK          0x4B415453u  /* at the far end of each stack */
#define TICK_MS             (1000 / TIMER_HZ)
#define EFLAGS_INTERRUPTS   0x202

typedef enum { UNUSED, READY, WAITING, SLEEPING, ENDED } state_t;

typedef struct {
    state_t     state;
    char        name[TASK_NAME_MAX];
    char        cwd[PATH_MAX];
    int         parent;           /* task that collects the result, 0 = kernel */
    terminal_t *terminal;         /* NULL = none */
    uint32_t   *space;
    uint32_t   *stack;            /* lowest address of the kernel stack */
    uint32_t    esp;              /* saved while another task runs */
    uint32_t    heap_end;
    const void *event;            /* what a WAITING task waits for */
    uint32_t    since;            /* tick at which its turn started */
    uint32_t    wake_at;          /* tick that ends SLEEPING */
    int         timed;            /* WAITING also ends at that tick */
    int         killed;           /* must end before returning to user mode */
    int         unsaved;          /* ending it would lose work of the user */
    int         crashed;
    int         exit_code;
} task_t;

static task_t tasks[TASK_MAX];
static int current = 0;
static char any_ended;            /* event: some task has ended */

/* interrupts.asm */
extern void task_switch_stack(uint32_t *save_esp, uint32_t new_esp);
extern void interrupt_return(void);

/* --------------------------------------------------------------------------
 * Switching
 * -------------------------------------------------------------------------- */
static int next_ready(void) {
    if (current != 0 && tasks[0].state == READY) return 0;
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
        terminal_emergency();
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
    strcpy(tasks[0].name, "kernel");
    strcpy(tasks[0].cwd, "/");
    tasks[0].space    = paging_kernel_space();
    tasks[0].terminal = &boot_terminal;
    tasks[0].state    = READY;
}

int task_create(const char *name, const char *cwd, terminal_t *terminal,
                uint32_t *space, uint32_t entry, uint32_t stack, uint32_t heap) {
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
    t->parent   = current;
    t->terminal = terminal;
    t->space    = space;
    t->heap_end = heap;
    t->state    = READY;             /* last: from here on it can run */
    return id;
}

void task_exit(int code) {
    interrupts_off();
    terminal_hold(0);
    window_close_all_of(current);
    sound_task_ended(current, tasks[current].killed);
    desktop_task_ended();
    for (int i = 1; i < TASK_MAX; i++) {
        if (tasks[i].state != UNUSED && tasks[i].parent == current) tasks[i].parent = 0;
    }
    tasks[current].exit_code = code;
    tasks[current].state     = ENDED;
    task_wake(&any_ended);
    /* The stack in use is released by the parent, after switching away */
    schedule();
    for (;;) { }
}

void task_crash(const char *reason, uint32_t address) {
    task_t *t = &tasks[current];
    terminal_wait_for_turn();
    if (!t->killed) {
        t->crashed = 1;
        terminal_printf("\n%s crashed: %s (address 0x%x)\n", t->name, reason, address);
        if (!t->terminal) {
            char text[TASK_NAME_MAX + 16];
            strcpy(text, t->name);
            strcat(text, " crashed.");
            desktop_notice(text);
        }
    }
    task_exit(-1);
}

int task_kill(int id) {
    if (id < 1 || id >= TASK_MAX) return -1;
    uint32_t flags = interrupts_off();
    task_t *t = &tasks[id];
    int found = t->state != UNUSED && t->state != ENDED;
    if (found) {
        t->killed = 1;
        t->state  = READY;           /* also ends any waiting */
    }
    interrupts_restore(flags);
    return found ? 0 : -1;
}

/* Report how a task ended and give its memory back */
static void release(int id, task_result_t *result) {
    task_t *t = &tasks[id];
    strcpy(result->name, t->name);
    result->code = t->exit_code;
    result->end  = t->killed ? TASK_STOPPED : t->crashed ? TASK_CRASHED : TASK_FINISHED;

    paging_destroy(t->space);
    pmm_free_pages(t->stack, KERNEL_STACK_PAGES);
    t->state = UNUSED;
}

int task_collect(task_result_t *result) {
    for (int id = 1; id < TASK_MAX; id++) {
        if (tasks[id].state != ENDED || tasks[id].parent != current) continue;
        release(id, result);
        return id;
    }
    return 0;
}

int task_wait_for(int id, task_result_t *result) {
    if (id < 1 || id >= TASK_MAX || id == current || tasks[id].state == UNUSED ||
        tasks[id].parent != current) return ERR_FAILED;

    /* Lend it the keyboard, if it is ours to give */
    terminal_t *t = tasks[current].terminal;
    int lend = t && t->foreground == current && tasks[id].terminal == t;
    if (lend) t->foreground = id;

    uint32_t flags = interrupts_off();
    while (tasks[id].state != ENDED && !tasks[current].killed) task_wait(&any_ended);
    interrupts_restore(flags);

    if (lend) t->foreground = current;
    if (tasks[id].state != ENDED) return ERR_FAILED;
    release(id, result);
    return 0;
}

void task_wait_for_any(void) {
    uint32_t flags = interrupts_off();
    int found = 0;
    for (int id = 1; id < TASK_MAX; id++) {
        if (tasks[id].state == ENDED && tasks[id].parent == current) found = 1;
    }
    if (!found) task_wait(&any_ended);
    interrupts_restore(flags);
}

/* --------------------------------------------------------------------------
 * Waiting
 * -------------------------------------------------------------------------- */
static void block(state_t state) {
    uint32_t flags = interrupts_off();
    if (!tasks[current].killed) {
        tasks[current].state = state;
        schedule();
    }
    interrupts_restore(flags);
    tasks[current].since = timer_get_ticks();
}

void task_yield(void) {
    block(READY);
}

void task_breathe(void) {
    if (tasks[current].since != timer_get_ticks()) task_yield();
}

void task_wait(const void *event) {
    tasks[current].event = event;
    tasks[current].timed = 0;
    block(WAITING);
}

void task_wait_until(const void *event, uint32_t tick) {
    tasks[current].event   = event;
    tasks[current].timed   = 1;
    tasks[current].wake_at = tick;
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

/* --------------------------------------------------------------------------
 * The running task
 * -------------------------------------------------------------------------- */
int         task_id(void)            { return current; }
const char *task_cwd(void)           { return tasks[current].cwd; }
uint32_t   *task_space(void)         { return tasks[current].space; }
uint32_t   *task_heap_end(void)      { return &tasks[current].heap_end; }
int         task_is_killed(void)     { return tasks[current].killed; }
terminal_t *task_terminal(void)      { return tasks[current].terminal; }

void task_set_cwd(const char *path)  { strcpy(tasks[current].cwd, path); }

void task_set_terminal(terminal_t *t) { tasks[current].terminal = t; }
void task_give_to_kernel(int id)      { tasks[id].parent = 0; }

void task_set_unsaved(int yes) { tasks[current].unsaved = yes; }

int task_with_unsaved(const terminal_t *terminal) {
    for (int id = 1; id < TASK_MAX; id++) {
        const task_t *t = &tasks[id];
        if (terminal && t->terminal != terminal) continue;
        if (t->unsaved && !t->killed && t->state != UNUSED && t->state != ENDED) return id;
    }
    return 0;
}

const char *task_name(int id)        { return tasks[id].name; }
terminal_t *task_terminal_of(int id) { return tasks[id].terminal; }

void task_kill_users_of(const terminal_t *terminal) {
    for (int id = 1; id < TASK_MAX; id++) {
        if (tasks[id].terminal == terminal) task_kill(id);
    }
}

int task_uses_terminal(const terminal_t *terminal) {
    for (int id = 1; id < TASK_MAX; id++) {
        if (tasks[id].state != UNUSED && tasks[id].terminal == terminal) return 1;
    }
    return 0;
}

int task_list(task_info_t *out, int max) {
    static const task_status_t status[] = {
        [READY] = TASK_READY, [WAITING] = TASK_WAITING,
        [SLEEPING] = TASK_SLEEPING, [ENDED] = TASK_ENDED,
    };
    int count = 0;
    for (int id = 0; id < TASK_MAX; id++) {
        if (tasks[id].state == UNUSED) continue;
        if (count < max) {
            out[count].id     = id;
            out[count].status = (int)status[tasks[id].state];
            strcpy(out[count].name, tasks[id].name);
        }
        count++;
    }
    return count;
}

/* --------------------------------------------------------------------------
 * Interrupts
 * -------------------------------------------------------------------------- */
void task_tick(uint32_t now) {
    for (int i = 0; i < TASK_MAX; i++) {
        int timed = tasks[i].state == SLEEPING || (tasks[i].state == WAITING && tasks[i].timed);
        if (timed && (int32_t)(now - tasks[i].wake_at) >= 0) {
            tasks[i].state = READY;
        }
    }
}

/* Called at the end of every interrupt. Only programs are switched away from
 * here; see task.h. */
void task_before_return(registers_t *regs, int switch_task) {
    if ((regs->cs & 3) == 0) return;       /* interrupted the kernel */
    if (switch_task || tasks[0].state == READY) task_yield();
    if (tasks[current].killed) task_exit(-1);
}
