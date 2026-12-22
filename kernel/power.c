/* ============================================================================
 * kernel/power.c — Power Control
 *
 * Purpose : Powers off or restarts the virtual machine. Powering off writes
 *           the ACPI "soft off" request to the port each supported emulator
 *           uses. A general solution would find the port by parsing the ACPI
 *           tables. The keyboard controller can restart the machine.
 * ============================================================================ */

#include "../include/power.h"
#include "../include/pic.h"
#include "../include/terminal.h"

#define QEMU_PM_PORT         0x604
#define QEMU_SOFT_OFF        0x2000
#define VIRTUALBOX_PM_PORT   0x4004
#define VIRTUALBOX_SOFT_OFF  0x3400

#define KEYBOARD_COMMAND     0x64      /* reads as the status */
#define KEYBOARD_BUSY        0x02
#define KEYBOARD_RESET_CPU   0xFE

void power_off(void) {
    __asm__ volatile ("cli");
    outw(QEMU_PM_PORT, QEMU_SOFT_OFF);
    outw(VIRTUALBOX_PM_PORT, VIRTUALBOX_SOFT_OFF);

    /* Still running: this machine uses a different port */
    terminal_emergency();
    terminal_writestring("Power off is not supported here. It is safe to close the machine.\n");
    for (;;) __asm__ volatile ("cli; hlt");
}

void power_restart(void) {
    __asm__ volatile ("cli");
    for (int i = 0; i < 100000 && (inb(KEYBOARD_COMMAND) & KEYBOARD_BUSY); i++) { }
    outb(KEYBOARD_COMMAND, KEYBOARD_RESET_CPU);
    for (int i = 0; i < 100000; i++) io_wait();

    /* Still running? An error with no usable interrupt table makes the CPU
     * reset itself. VirtualBox stops the machine instead, so this is second. */
    struct {
        uint16_t limit;
        uint32_t base;
    } __attribute__((packed)) idtr = {0, 0};
    __asm__ volatile ("cli; lidt %0; int3" : : "m"(idtr));
    for (;;) __asm__ volatile ("hlt");
}
