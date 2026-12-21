/* ============================================================================
 * kernel/kernel.c — MiniOS Kernel Entry Point
 *
 * Purpose : kernel_main() is the C entry point called by boot.asm after the
 *           Multiboot bootloader (GRUB) loads the kernel. It initialises all
 *           subsystems in the correct order and then launches the shell.
 *
 * Boot sequence:
 *   1. Screen driver     — so we can print anything
 *   2. Print boot banner
 *   3. Memory manager    — find out how much RAM there is
 *   4. GDT, IDT, PIC     — segments, interrupt gates, hardware IRQs
 *   5. Paging            — protects the kernel and programs from each other
 *   6. Tasks             — the scheduler and system calls
 *   7. Timer, keyboard and mouse drivers
 *   8. Filesystem        — on the disk, or in RAM if there is none
 *   9. Desktop           — with the shell in a window; without graphics, only
 *                          the shell
 * ============================================================================ */

#include "../include/terminal.h"
#include "../include/memory.h"
#include "../include/pmm.h"
#include "../include/paging.h"
#include "../include/gfx.h"
#include "../include/screen.h"
#include "../include/desktop.h"
#include "../include/program.h"
#include "../include/task.h"
#include "../include/gdt.h"
#include "../include/idt.h"
#include "../include/pic.h"
#include "../include/keyboard.h"
#include "../include/mouse.h"
#include "../include/filesystem.h"
#include "../include/settings.h"
#include "../include/sound.h"
#include "../include/timer.h"

/* --------------------------------------------------------------------------
 * Banner (printed before shell starts)
 * -------------------------------------------------------------------------- */
static void print_banner(void) {
    terminal_setcolor(COLOR_CYAN, COLOR_BLACK);
    terminal_writestring("  __  __ _       _  ___  ____\n");
    terminal_writestring(" |  \\/  (_)_ __ (_)/ _ \\/ ___|\n");
    terminal_writestring(" | |\\/| | | '_ \\| | | | \\___ \\\n");
    terminal_writestring(" | |  | | | | | | | |_| |___) |\n");
    terminal_writestring(" |_|  |_|_|_| |_|_|\\___/|____/\n");
    terminal_writestring("\n");

    terminal_setcolor(COLOR_WHITE, COLOR_BLACK);
    terminal_writestring(" MiniOS v1.0 - A minimal x86 OS\n");
    terminal_setcolor(COLOR_LIGHT_GREY, COLOR_BLACK);
    terminal_writestring(" Built by Ahmed Ali | C99 + x86 ASM | GRUB + QEMU\n");
    terminal_writestring(" ------------------------------------------------\n");
    terminal_setcolor(COLOR_WHITE, COLOR_BLACK);
}

/* --------------------------------------------------------------------------
 * Subsystem initialisation status printer
 * -------------------------------------------------------------------------- */
static void ok(const char *name) {
    terminal_setcolor(COLOR_LIGHT_GREY, COLOR_BLACK);
    terminal_writestring(" [");
    terminal_setcolor(COLOR_LIGHT_GREEN, COLOR_BLACK);
    terminal_writestring(" OK ");
    terminal_setcolor(COLOR_LIGHT_GREY, COLOR_BLACK);
    terminal_writestring("] ");
    terminal_setcolor(COLOR_WHITE, COLOR_BLACK);
    terminal_writestring(name);
    terminal_putchar('\n');
}

/* --------------------------------------------------------------------------
 * Without a desktop: keep a shell running and release tasks that nobody else waits for
 * -------------------------------------------------------------------------- */
static void run_shell(void) {
    for (;;) {
        int shell = program_start_shell(&boot_terminal, "");
        if (shell < 0) {
            terminal_emergency();
            terminal_writestring("Could not start the shell. System halted.\n");
            for (;;) __asm__ volatile ("cli; hlt");
        }

        task_result_t result;
        int id;
        do {
            task_wait_for_any();
            id = task_collect(&result);
        } while (id != shell);

        terminal_setcolor(COLOR_YELLOW, COLOR_BLACK);
        terminal_writestring("\nStarting a new shell.\n");
        task_sleep(500);            /* in case it keeps ending at once */
    }
}

/* --------------------------------------------------------------------------
 * kernel_main — called from boot.asm
 *
 * Parameters passed by GRUB (from boot.asm):
 *   magic — should be 0x2BADB002 (Multiboot magic)
 *   mbi   — address of the multiboot info, which describes the memory and
 *           the screen
 * -------------------------------------------------------------------------- */
void kernel_main(unsigned int magic, unsigned int mbi) {
    /* 1. Screen — must be first so all subsequent prints work */
    gfx_init(magic, mbi);
    terminal_init(&boot_terminal);
    screen_init();

    /* 2. Boot banner */
    print_banner();
    terminal_writestring("\n Initialising subsystems...\n\n");

    /* 3. Memory manager */
    if (pmm_init(magic, mbi) < 0) {
        terminal_writestring(" No memory map from the boot loader. System halted.\n");
        for (;;) __asm__ volatile ("cli; hlt");
    }
    char text[48], number[12];
    /* Round up: the BIOS keeps a little for itself */
    utoa((pmm_ram_kb() + 1023) / 1024, number, 10);
    strcpy(text, "Memory manager (");
    strcat(text, number);
    strcat(text, " MB RAM)");
    ok(text);

    /* 4. CPU tables: segments, interrupts, and IRQs moved to vectors 32-47 */
    gdt_install();
    idt_install();
    pic_init();
    ok("CPU tables (GDT, IDT, PIC)");

    /* 5. Paging */
    paging_init();
    gfx_map();
    ok("Memory protection (paging)");

    /* 6. Tasks — the running code becomes task 0 */
    task_init();
    syscall_install();
    ok("Multitasking and system calls");

    /* 7. Timer */
    timer_install(TIMER_HZ);
    ok("Programmable Interval Timer (100 Hz)");

    /* 8. Keyboard */
    keyboard_install();
    ok("PS/2 Keyboard driver (IRQ1)");

    /* 9. Mouse */
    mouse_install();
    ok("PS/2 Mouse driver with scroll wheel (IRQ12)");

    /* 10. Sound */
    if (sound_init() == 0) ok("Sound card (AC'97)");

    /* 11. Filesystem */
    ok(fs_init());
    if (!fs_on_disk()) program_copy_builtins();
    settings_load();

    /* Boot complete */
    terminal_writestring("\n");
    terminal_setcolor(COLOR_YELLOW, COLOR_BLACK);
    terminal_writestring(" Boot complete. Type 'cmds' for available commands.\n");
    terminal_setcolor(COLOR_WHITE, COLOR_BLACK);

    /* 12. Desktop or shell — from here on interrupts are welcome */
    __asm__ volatile ("sti");
    desktop_run();                /* returns if there are no graphics */
    run_shell();
}
