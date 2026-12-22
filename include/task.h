/* ============================================================================
 * include/task.h — Multitasking Interface
 *
 * Purpose : Runs several programs at once by switching between them on every
 *           timer tick. Task 0 is the kernel itself: it runs the desktop,
 *           starts the shell and cleans up. It goes first whenever it has
 *           something to do. All other tasks are programs.
 *
 * A program can be interrupted at any point. Kernel code is never switched
 * away from unless it calls one of the waiting functions below, so kernel
 * data needs no locks. The filesystem is the exception: reading a disk calls
 * task_breathe(), so fs_lock() protects it.
 * ============================================================================ */

#ifndef TASK_H
#define TASK_H

#include <stdint.h>
#include "idt.h"
#include "path.h"
#include "syscall.h"
#include "terminal.h"

#define TASK_MAX       16

/* Make the running code task 0 — call once, before interrupts are enabled */
void task_init(void);

/* Start a program as a child of the running task. `space` holds its memory,
 * `heap` is the first address after its data. Returns the task id, or -1 if
 * there is no room; `space` is then still the caller's. */
int task_create(const char *name, const char *cwd, terminal_t *terminal,
                uint32_t *space, uint32_t entry, uint32_t stack, uint32_t heap);

/* --------------------------------------------------------------------------
 * For the running task
 * -------------------------------------------------------------------------- */
int         task_id(void);
const char *task_cwd(void);
void        task_set_cwd(const char *path);
terminal_t *task_terminal(void);
uint32_t   *task_space(void);
uint32_t   *task_heap_end(void);
int         task_is_killed(void);

void task_exit(int code) __attribute__((noreturn));
void task_yield(void);
void task_sleep(uint32_t milliseconds);

/* For kernel code that takes long: let others run if it is their turn */
void task_breathe(void);

/* Wait until task_wake() is called with the same address, or the task is
 * killed. To avoid missing a wake-up, disable interrupts before checking
 * whether waiting is needed. */
void task_wait(const void *event);
void task_wake(const void *event);

/* The same, but at most until the clock reaches `tick` */
void task_wait_until(const void *event, uint32_t tick);

/* End the running program because of a CPU exception */
void task_crash(const char *reason, uint32_t address) __attribute__((noreturn));

/* --------------------------------------------------------------------------
 * Other tasks
 * -------------------------------------------------------------------------- */

/* Wait until a child has ended; until then it has the keyboard. Returns 0,
 * or an error if there is no such child. */
int task_wait_for(int id, task_result_t *result);

/* Release a child that has ended. Returns its id, or 0 if there is none.
 * Tasks whose parent has ended become children of task 0. */
int task_collect(task_result_t *result);

/* Wait until task_collect() has something to return */
void task_wait_for_any(void);

/* Ask a program to stop. Returns 0, or -1 if there is no such program. */
int task_kill(int id);

/* The terminal that the running task prints to; NULL for none */
void task_set_terminal(terminal_t *terminal);

/* Would ending the running task lose work of the user? */
void task_set_unsaved(int yes);

/* A task with unsaved work, or 0; its name and terminal. With `terminal`, only
 * look at the tasks that end when it is closed. */
int         task_with_unsaved(const terminal_t *terminal);
const char *task_name(int id);
terminal_t *task_terminal_of(int id);

/* For closing a terminal: stop its programs, see whether they are gone */
void task_kill_users_of(const terminal_t *terminal);
int  task_uses_terminal(const terminal_t *terminal);

/* Make a task a child of task 0 */
void task_give_to_kernel(int id);

/* Describe up to `max` tasks. Returns how many there are. */
int task_list(task_info_t *out, int max);

/* --------------------------------------------------------------------------
 * For interrupt handlers
 * -------------------------------------------------------------------------- */
void task_tick(uint32_t now);
void task_before_return(registers_t *regs, int switch_task);

#endif /* TASK_H */
