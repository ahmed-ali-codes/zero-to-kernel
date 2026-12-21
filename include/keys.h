/* ============================================================================
 * include/keys.h — Key Codes
 *
 * Keys that type something have the code of that character. These are the
 * others.
 * ============================================================================ */

#ifndef KEYS_H
#define KEYS_H

#define KEY_INTERRUPT    0x03      /* Ctrl+C */
#define KEY_BACKSPACE    0x08
#define KEY_TAB          0x09
#define KEY_ENTER        0x0D
#define KEY_UP_ARROW     0x11
#define KEY_DOWN_ARROW   0x12
#define KEY_RIGHT_ARROW  0x13
#define KEY_LEFT_ARROW   0x14
#define KEY_PAGE_UP      0x15
#define KEY_PAGE_DOWN    0x16
#define KEY_F4           0x17
#define KEY_ESC          0x1B
#define KEY_RESIZE       0x1C      /* not a key: the terminal has another size */

/* Keys held down at the same time */
#define MOD_SHIFT        1
#define MOD_ALT          2

#endif /* KEYS_H */
