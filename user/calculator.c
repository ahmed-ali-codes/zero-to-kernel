/* calculator — a calculator in a window
 *
 * With the keyboard: digits, + - * /, %, Enter or =, Backspace, and Escape or C
 * to start again. Ctrl+C copies the result and Ctrl+V pastes a number.
 *
 * As on paper, * and / come before + and -: 2 + 3 * 4 is 14. */

#include "decimal.h"
#include "window.h"

#define BUTTON_W    56
#define BUTTON_H    40
#define GAP         8
#define COLS        4
#define ROWS        5
#define DISPLAY     84
#define WIDTH       (GAP + COLS * (BUTTON_W + GAP))
#define HEIGHT      (DISPLAY + ROWS * (BUTTON_H + GAP))
#define BIG         2                          /* the number is this much larger */

#define BACKGROUND  0x1E2530
#define KEY_COLOR   0x3A4553
#define OP_COLOR    0x2F6FDE
#define EXTRA_COLOR 0x566273
#define TEXT        0xFFFFFF
#define FAINT       0x9AA6B4
#define RED         0xE5776F

#define SIGN        's'                        /* the key for +/- */

static const char keys[ROWS * COLS + 1] = "c\b%/" "789*" "456-" "123+" "s0.=";

static window_t window;

/* What has been calculated and what still waits for the next number. In
 * 2 + 3 * 4 that is "2 +" in waiting[0] and "3 *" in waiting[1]. */
typedef struct {
    decimal_t now;                             /* the number in the display */
    struct {
        decimal_t left;
        char      op;                          /* 0 = nothing */
    } waiting[2];
    char      line[160];                       /* the small text at the top */
    int       error;
} state_t;

static state_t state;
static state_t before;                         /* the last + - * / was pressed */
static char    typed[DECIMAL_TEXT + 1] = "";   /* the number being typed */
static enum { NUMBER, OPERATOR, RESULT } last = NUMBER;

/* --------------------------------------------------------------------------
 * Calculating
 * -------------------------------------------------------------------------- */
static void start_again(void) {
    memset(&state, 0, sizeof(state));
    typed[0] = '\0';
    last     = NUMBER;
}

/* Finish what waits there, with the number in the display */
static void calculate(int level) {
    const decimal_t *left = &state.waiting[level].left;
    decimal_t *now = &state.now;
    int error = 0;
    switch (state.waiting[level].op) {
        case '+': error = decimal_add(left, now, now);      break;
        case '-': error = decimal_subtract(left, now, now); break;
        case '*': error = decimal_multiply(left, now, now); break;
        case '/': error = decimal_divide(left, now, now);   break;
    }
    state.waiting[level].op = 0;
    if (error && !state.error) state.error = error;
}

/* Add to the text at the top; if it gets too long, the start goes */
static void add_to_line(const char *text) {
    int length   = strlen(state.line);
    int too_long = length + (int)strlen(text) + 1 - (int)sizeof(state.line);
    for (int i = too_long; too_long > 0 && i <= length; i++) state.line[i - too_long] = state.line[i];
    strcat(state.line, text);
}

static void add_number_to_line(void) {
    char text[DECIMAL_TEXT];
    decimal_text(&state.now, text);
    add_to_line(text);
}

static void press_operator(char op) {
    char text[4] = {' ', op, ' ', '\0'};
    if (last == OPERATOR) state = before;      /* another one instead */
    if (last == RESULT) state.line[0] = '\0';
    before = state;
    add_number_to_line();
    add_to_line(text);
    calculate(1);
    int level = op == '*' || op == '/';
    if (!level) calculate(0);
    state.waiting[level].left = state.now;
    state.waiting[level].op   = op;
    typed[0] = '\0';
    last     = OPERATOR;
}

static void press_equals(void) {
    if (last == RESULT) return;
    if (last == OPERATOR) state = before;      /* "5 + =" is 5 */
    add_number_to_line();
    add_to_line(" =");
    calculate(1);
    calculate(0);
    typed[0] = '\0';
    last     = RESULT;
}

/* 200 + 10 % is 200 + 20, and 200 * 10 % is 200 * 0.1 */
static void press_percent(void) {
    decimal_t hundred;
    if (last == OPERATOR) return;
    decimal_read("100", &hundred);
    if (last == RESULT) state.line[0] = '\0';
    if (state.waiting[0].op && !state.waiting[1].op) {
        state.error = decimal_multiply(&state.now, &state.waiting[0].left, &state.now);
    }
    if (!state.error) state.error = decimal_divide(&state.now, &hundred, &state.now);
    typed[0] = '\0';
    last     = NUMBER;
}

static void press_sign(void) {
    static const decimal_t zero;
    if (last == OPERATOR) return;
    if (last == RESULT) state.line[0] = '\0';
    decimal_subtract(&zero, &state.now, &state.now);
    if (typed[0]) {
        char number[sizeof(typed)];
        strcpy(number, typed[0] == '-' ? typed + 1 : typed);
        strcpy(typed, typed[0] == '-' ? "" : "-");
        strcat(typed, number);
    }
    last = NUMBER;
}

static void press_digit(char c) {
    int length = strlen(typed), digits = 0;
    if (last == RESULT) state.line[0] = '\0';
    last = NUMBER;
    for (int i = 0; i < length; i++) digits += typed[i] >= '0' && typed[i] <= '9';
    if (c == '.') {
        if (strchr(typed, '.')) return;
        if (!length) strcpy(typed, "0");
    } else {
        if (digits == DECIMAL_SHOWN) return;
        const char *number = typed[0] == '-' ? typed + 1 : typed;
        if (strcmp(number, "0") == 0) typed[length - 1] = '\0';
    }
    length = strlen(typed);
    typed[length]     = c;
    typed[length + 1] = '\0';
    decimal_read(typed, &state.now);
}

static void press_backspace(void) {
    int length = strlen(typed);
    if (!length) return;                       /* results stay as they are */
    typed[length - 1] = '\0';
    if (!typed[0] || strcmp(typed, "-") == 0) strcpy(typed, "0");
    decimal_read(typed, &state.now);
}

static void press_key(int key) {
    if (key == 'c' || key == 'C' || key == KEY_ESC || key == KEY_DELETE) {
        start_again();
        return;
    }
    if (state.error) return;                   /* only C goes on from here */
    if (key >= '0' && key <= '9') press_digit((char)key);
    else if (key == '.' || key == ',') press_digit('.');
    else if (key == '+' || key == '-' || key == '*' || key == '/') press_operator((char)key);
    else if (key == 'x' || key == 'X') press_operator('*');
    else if (key == '=' || key == KEY_ENTER) press_equals();
    else if (key == '%') press_percent();
    else if (key == SIGN) press_sign();
    else if (key == KEY_BACKSPACE) press_backspace();
}

static void copy(void) {
    char text[DECIMAL_TEXT];
    if (state.error) return;
    decimal_text(&state.now, text);
    copy_text(text, strlen(text));
}

static void paste(void) {
    char *text;
    decimal_t number;
    if (state.error || paste_text(&text) < 0) return;
    if (decimal_read(text, &number) == 0) {
        if (last == RESULT) state.line[0] = '\0';
        state.now = number;
        typed[0]  = '\0';
        last      = NUMBER;
    }
    free(text);
}

/* --------------------------------------------------------------------------
 * The window
 * -------------------------------------------------------------------------- */
static rect_t button(int index) {
    return rect(GAP + index % COLS * (BUTTON_W + GAP), DISPLAY + index / COLS * (BUTTON_H + GAP),
                BUTTON_W, BUTTON_H);
}

/* Text that ends at x, each pixel BIG times as large */
static void draw_big(const surface_t *s, int x, int y, const char *text, uint32_t color) {
    static uint32_t pixels[(DECIMAL_TEXT + 1) * FONT_WIDTH * FONT_HEIGHT];
    int width = (int)strlen(text) * FONT_WIDTH;
    surface_t small = surface(pixels, width, FONT_HEIGHT);
    draw_rect(&small, small.clip, 0);
    draw_text(&small, 0, 0, text, 1);
    for (int i = 0; i < width * FONT_HEIGHT; i++) {
        if (!pixels[i]) continue;
        draw_rect(s, rect(x + (i % width - width) * BIG, y + i / width * BIG, BIG, BIG), color);
    }
}

static void draw(int held) {
    const surface_t *s = &window.surface;
    draw_rect(s, s->clip, BACKGROUND);

    int length = strlen(state.line), most = (WIDTH - 2 * GAP) / FONT_WIDTH;
    const char *line = state.line + (length > most ? length - most : 0);
    draw_text(s, WIDTH - GAP - (int)strlen(line) * FONT_WIDTH, 10, line, FAINT);

    char text[DECIMAL_TEXT + 1];
    if (state.error) {
        const char *error = state.error == DECIMAL_BY_ZERO ? "Cannot divide by zero"
                                                           : "The number is too large";
        draw_text(s, WIDTH - GAP - (int)strlen(error) * FONT_WIDTH, 44, error, RED);
    } else {
        if (typed[0]) strcpy(text, typed);
        else decimal_text(&state.now, text);
        draw_big(s, WIDTH - GAP, 36, text, TEXT);
    }

    for (int i = 0; i < ROWS * COLS; i++) {
        char key = keys[i], label[8] = {key, '\0'};
        if (key == 'c')  strcpy(label, "C");
        if (key == '\b') strcpy(label, "Back");
        if (key == SIGN) strcpy(label, "+/-");
        uint32_t color = i % COLS == COLS - 1 ? OP_COLOR : i < COLS ? EXTRA_COLOR : KEY_COLOR;
        draw_rect(s, button(i), i == held ? FAINT : color);
        draw_centered(s, button(i), label, TEXT);
    }
    window_show(&window);
}

int main(void) {
    int result = window_open(&window, "Calculator", WIDTH, HEIGHT);
    if (result < 0) {
        printf("calculator: %s.\n", error_text(result));
        return 1;
    }
    start_again();
    int held = -1;                             /* the button under the mouse */
    for (;;) {
        event_t event;
        draw(held);
        do {
            result = next_event(&event, -1);
        } while (result == 0 || (result > 0 && event.type == EVENT_MOUSE_MOVE));
        if (result < 0 || event.type == EVENT_CLOSE) return 0;
        if (event.type == EVENT_MOUSE_UP) held = -1;
        if (event.type == EVENT_KEY) {
            if (!(event.modifiers & MOD_CTRL)) press_key(event.key);
            else if (event.key == 'c') copy();
            else if (event.key == 'v') paste();
        }
        if (event.type != EVENT_MOUSE_DOWN) continue;
        for (int i = 0; i < ROWS * COLS; i++) {
            if (!rect_has(button(i), event.x, event.y)) continue;
            held = i;
            press_key(keys[i]);
        }
    }
}
