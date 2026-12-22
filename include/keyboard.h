/* ============================================================================
 * include/keyboard.h — PS/2 Keyboard Driver Interface
 * ============================================================================ */

#ifndef KEYBOARD_H
#define KEYBOARD_H

/* Install the keyboard IRQ handler (call after IDT + PIC are ready). Key
 * presses go to desktop_key(). */
void keyboard_install(void);

/* The keys held down now: MOD_SHIFT, MOD_ALT and MOD_CTRL, see keys.h */
int keyboard_modifiers(void);

#endif /* KEYBOARD_H */
