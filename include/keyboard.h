/* ============================================================================
 * include/keyboard.h — PS/2 Keyboard Driver Interface
 * ============================================================================ */

#ifndef KEYBOARD_H
#define KEYBOARD_H

/* Install the keyboard IRQ handler (call after IDT + PIC are ready). Key
 * presses go to terminal_key(). */
void keyboard_install(void);

#endif /* KEYBOARD_H */
