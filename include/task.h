/* ============================================================================
 * include/task.h — Multitasking Interface
 *
 * Purpose : Runs several programs at once by switching between them on every
 *           timer tick. The shell is task 0 and part of the kernel; all other
 *           tasks are programs loaded from disk.
 *
 * A program can be interrupted at any point. Kernel code is never switched
 * away from unless it calls one of the waiting functions below, so kernel
 * data needs no locks.
 * ============================================================================ */

#ifndef TASK_H
#define TASK_H

#include <stdint.h>
#include "filesystem.h"
#include "idt.h"

#define TASK_MAX       16
#define TASK_NAME_MAX  24

/* Make the running code task 0 — call once, before interrupts are enabled */
void task_init(void);

/* Start a program. `space` holds its memory, `heap` is the first address
 * after its data. Returns the task id, or -1 if there is no room; `space` is
 * then still the caller's. */
int task_create(const char *name, const char *cwd, uint32_t *space,
                uint32_t entry, uint32_t stack, uint32_t heap);

/* --------------------------------------------------------------------------
 * For the running task
 * -------------------------------------------------------------------------- */
int         task_id(void);
const char *task_cwd(void);
uint32_t   *task_space(void);
uint32_t   *task_heap_end(void);
int         task_is_killed(void);
int         task_is_foreground(void);

void task_exit(int code) __attribute__((noreturn));
void task_yield(void);
void task_sleep(uint32_t milliseconds);

/* Wait until task_wake() is called with the same address, or the task is
 * killed. To avoid missing a wake-up, disable interrupts before checking
 * whether waiting is needed. */
void task_wait(const void *event);
void task_wake(const void *event);

/* End the running program because of a CPU exception */
void task_crash(const char *reason, uint32_t address) __attribute__((noreturn));

/* --------------------------------------------------------------------------
 * For the shell
 * -------------------------------------------------------------------------- */

/* Give the keyboard to a program and wait until it has ended */
void task_run_foreground(int id);

/* Ask a program to stop. Returns 0, or -1 if there is no such program. */
int task_kill(int id);

/* Release programs that have ended; reports those run in the background */
void task_clean_up(void);

void task_print_list(void);

/* While set, background programs that print something have to wait. Used by
 * full-screen tools such as the editor. */
void task_hold_output(int hold);
void task_wait_for_output(void);

/* --------------------------------------------------------------------------
 * For interrupt handlers
 * -------------------------------------------------------------------------- */
void task_tick(uint32_t now);
void task_interrupt_key(void);                          /* Ctrl+C */
void task_before_return(registers_t *regs, int switch_task);

#endif /* TASK_H */
