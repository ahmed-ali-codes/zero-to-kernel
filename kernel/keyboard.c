/* ============================================================================
 * kernel/keyboard.c — PS/2 Keyboard Driver (IRQ1)
 *
 * Purpose : Turns the scan codes that arrive with IRQ1 into characters, using
 *           a US QWERTY table, and hands them to the desktop.
 * ============================================================================ */

#include "../include/keyboard.h"
#include "../include/desktop.h"
#include "../include/idt.h"
#include "../include/keys.h"
#include "../include/pic.h"

/* --------------------------------------------------------------------------
 * Keyboard I/O port
 * -------------------------------------------------------------------------- */
#define KEYBOARD_DATA_PORT  0x60

/* --------------------------------------------------------------------------
 * US QWERTY scancode → ASCII map (scan set 1, make codes 0x00-0x58)
 * -------------------------------------------------------------------------- */
static const char scancode_map_lower[128] = {
    0,    27,  '1', '2', '3', '4', '5', '6', '7', '8',  /* 0x00-0x09 */
    '9', '0', '-', '=',   8,    9, 'q', 'w', 'e', 'r',  /* 0x0A-0x13 */
    't', 'y', 'u', 'i', 'o', 'p', '[', ']',  13,    0,  /* 0x14-0x1D */
    'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';',  /* 0x1E-0x27 */
    '\'','`',   0, '\\','z', 'x', 'c', 'v', 'b', 'n',  /* 0x28-0x31 */
    'm', ',', '.', '/',   0,  '*',   0,  ' ',   0,   0,  /* 0x32-0x3B */
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,    /* 0x3C-0x45 */
    0,  '7', '8', '9', '-', '4', '5', '6', '+', '1',    /* 0x46-0x4F */
   '2', '3', '0', '.',   0,   0,   0,   0,   0,   0,    /* 0x50-0x59 */
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,    /* 0x5A-0x63 */
    0,   0,   0,   0,   0,   0,   0,   0               /* 0x64-0x6B */
};

static const char scancode_map_upper[128] = {
    0,    27,  '!', '@', '#', '$', '%', '^', '&', '*',
    '(', ')', '_', '+',   8,    9, 'Q', 'W', 'E', 'R',
    'T', 'Y', 'U', 'I', 'O', 'P', '{', '}',  13,    0,
    'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', ':',
    '"', '~',   0,  '|','Z', 'X', 'C', 'V', 'B', 'N',
    'M', '<', '>', '?',   0,  '*',   0,  ' ',   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,  '7', '8', '9', '-', '4', '5', '6', '+', '1',
   '2', '3', '0', '.',   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0
};

/* Shift key scan codes */
#define SCANCODE_LSHIFT_DOWN  0x2A
#define SCANCODE_RSHIFT_DOWN  0x36
#define SCANCODE_LSHIFT_UP    0xAA
#define SCANCODE_RSHIFT_UP    0xB6

/* Ctrl (the right one has the same codes after an 0xE0 byte) */
#define SCANCODE_CTRL_DOWN    0x1D
#define SCANCODE_CTRL_UP      0x9D

/* Alt (both, like Ctrl) */
#define SCANCODE_ALT_DOWN     0x38
#define SCANCODE_ALT_UP       0xB8
#define SCANCODE_F4           0x3E
#define SCANCODE_F2           0x3C
#define SCANCODE_START_LEFT   0x5B      /* the Windows keys, after 0xE0 */
#define SCANCODE_START_RIGHT  0x5C
#define SCANCODE_PRINT        0x37      /* Print Screen, after 0xE0 */
#define SCANCODE_ALT_PRINT    0x54      /* the same key while Alt is held */

/* Caps Lock */
#define SCANCODE_CAPSLOCK     0x3A

/* Num Lock */
#define SCANCODE_NUMLOCK      0x45

/* Keyboard state */
static int shift_held   = 0;
static int ctrl_held    = 0;
static int alt_held     = 0;
static int print_held   = 0;
static int capslock_on  = 0;
static int numlock_on   = 0;

/* --------------------------------------------------------------------------
 * IRQ1 handler — called by irq_handler in idt.c
 * -------------------------------------------------------------------------- */
static void keyboard_irq_handler(registers_t *regs) {
    (void)regs;

    uint8_t scancode = inb(KEYBOARD_DATA_PORT);

    /* Handle extended keys */
    static int e0_mode = 0;
    if (scancode == 0xE0) {
        e0_mode = 1;
        return;
    }
    int is_e0 = e0_mode;
    e0_mode = 0;

    /* Some keys come wrapped in a made-up Shift press; ignore that one */
    if (is_e0 && ((scancode & 0x7F) == SCANCODE_LSHIFT_DOWN ||
                  (scancode & 0x7F) == SCANCODE_RSHIFT_DOWN)) return;

    /* Track modifier keys */
    if (scancode == SCANCODE_LSHIFT_DOWN || scancode == SCANCODE_RSHIFT_DOWN) {
        shift_held = 1;
        return;
    }
    if (scancode == SCANCODE_LSHIFT_UP || scancode == SCANCODE_RSHIFT_UP) {
        shift_held = 0;
        return;
    }
    if (scancode == SCANCODE_CTRL_DOWN) {
        ctrl_held = 1;
        return;
    }
    if (scancode == SCANCODE_CTRL_UP) {
        ctrl_held = 0;
        return;
    }
    if (scancode == SCANCODE_ALT_DOWN || scancode == SCANCODE_ALT_UP) {
        alt_held = scancode == SCANCODE_ALT_DOWN;
        return;
    }
    if (scancode == SCANCODE_CAPSLOCK) {
        capslock_on = !capslock_on;
        return;
    }
    if (scancode == SCANCODE_NUMLOCK) {
        numlock_on = !numlock_on;
        return;
    }

    /* Print Screen repeats while it is held, but one picture is enough */
    if ((is_e0 && (scancode & 0x7F) == SCANCODE_PRINT) || (scancode & 0x7F) == SCANCODE_ALT_PRINT) {
        int down = !(scancode & 0x80);
        if (down && !print_held && desktop_is_on()) desktop_key(KEY_PRINT, 0);
        print_held = down;
        return;
    }

    /* Ignore key-release events (bit 7 set) */
    if (scancode & 0x80) return;

    if (ctrl_held) {
        char letter = scancode_map_lower[scancode];
        if (letter >= 'a' && letter <= 'z' && !is_e0) {
            desktop_key(letter, MOD_CTRL | (shift_held ? MOD_SHIFT : 0));
        }
        return;
    }

    if (is_e0 && (scancode == SCANCODE_START_LEFT || scancode == SCANCODE_START_RIGHT)) {
        if (desktop_is_on()) desktop_key(KEY_START, 0);
        return;
    }

    char c = 0;
    int numpad = scancode >= 0x47 && scancode <= 0x53 && scancode != 0x4A && scancode != 0x4E;

    if (is_e0 || (numpad && !numlock_on)) {
        switch (scancode) {
            case 0x48: c = KEY_UP_ARROW;    break;
            case 0x50: c = KEY_DOWN_ARROW;  break;
            case 0x4B: c = KEY_LEFT_ARROW;  break;
            case 0x4D: c = KEY_RIGHT_ARROW; break;
            case 0x47: c = KEY_HOME;        break;
            case 0x4F: c = KEY_END;         break;
            case 0x53: c = KEY_DELETE;      break;
            case 0x49: c = KEY_PAGE_UP;     break;
            case 0x51: c = KEY_PAGE_DOWN;   break;
            case 0x1C: c = KEY_ENTER;       break;    /* on the number pad */
            case 0x35: c = '/';             break;
        }
    } else if (scancode == SCANCODE_F4) {
        c = KEY_F4;
    } else if (scancode == SCANCODE_F2) {
        c = KEY_F2;
    } else {
        /* Caps Lock only applies to letters */
        char base = scancode_map_lower[scancode];
        int is_letter = (base >= 'a' && base <= 'z');
        c = (shift_held ^ (is_letter && capslock_on)) ? scancode_map_upper[scancode] : base;
    }
    if (c) desktop_key(c, (shift_held ? MOD_SHIFT : 0) | (alt_held ? MOD_ALT : 0));
}

int keyboard_modifiers(void) {
    return (shift_held ? MOD_SHIFT : 0) | (alt_held ? MOD_ALT : 0) | (ctrl_held ? MOD_CTRL : 0);
}

void keyboard_install(void) {
    /* Flush the keyboard buffer in case there are unread keys from GRUB */
    while (inb(0x64) & 1) {
        inb(0x60);
    }

    idt_set_handler(33, keyboard_irq_handler);  /* IRQ1 = vector 33 */
    pic_unmask_irq(1);
}
