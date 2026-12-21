/* ============================================================================
 * include/power.h — Power Control Interface
 * ============================================================================ */

#ifndef POWER_H
#define POWER_H

/* Power off the virtual machine (QEMU or VirtualBox). On any other machine
 * the CPU is halted instead. Never returns. */
void power_off(void) __attribute__((noreturn));

/* Restart the machine. Does not return. */
void power_restart(void);

#endif /* POWER_H */
