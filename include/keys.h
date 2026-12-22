/* ============================================================================
 * include/keys.h — Key Codes
 *
 * Keys that type something have the code of that character. These are the
 * others.
 * ============================================================================ */

#ifndef KEYS_H
#define KEYS_H

#define KEY_HOME         0x01
#define KEY_END          0x02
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
#define KEY_F2           0x18
#define KEY_START        0x19      /* the Windows key; only for the desktop */
#define KEY_ESC          0x1B
#define KEY_RESIZE       0x1C      /* not a key: the terminal has another size */
#define KEY_PRINT        0x1D      /* Print Screen; only for the desktop */
#define KEY_SEARCH       0x1E      /* Ctrl+R in a terminal */
#define KEY_DELETE       0x7F

/* Keys held down at the same time */
#define MOD_SHIFT        1
#define MOD_ALT          2
#define MOD_CTRL         4         /* only sent with letters, always small ones */

#endif /* KEYS_H */
