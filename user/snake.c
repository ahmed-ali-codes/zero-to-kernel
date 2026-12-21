/* snake — eat, grow, do not bite yourself. Arrow keys or WASD steer. */

#include "window.h"

#define COLS        24
#define ROWS        18
#define CELL        20
#define TOP         28              /* height of the line with the score */
#define BACKGROUND  0x18202A
#define FIELD_A     0x223040
#define FIELD_B     0x263546
#define SNAKE       0x5FD068
#define HEAD        0xB6F2A0
#define FOOD        0xF25F5C

typedef struct { int x, y; } cell_t;

static window_t window;
static cell_t   snake[COLS * ROWS];           /* [0] is the head */
static int      length;
static cell_t   food;
static cell_t   step, last_step;
static int      score, best = 0, playing, paused;
static uint32_t seed;

static int random_below(int limit) {
    seed = seed * 1103515245u + 12345u;
    return (int)((seed >> 16) % (uint32_t)limit);
}

static int on_snake(cell_t c, int count) {
    for (int i = 0; i < count; i++) {
        if (snake[i].x == c.x && snake[i].y == c.y) return 1;
    }
    return 0;
}

static void place_food(void) {
    do {
        food.x = random_below(COLS);
        food.y = random_below(ROWS);
    } while (on_snake(food, length));
}

static void new_game(void) {
    length = 4;
    for (int i = 0; i < length; i++) {
        snake[i].x = COLS / 2 - i;
        snake[i].y = ROWS / 2;
    }
    step.x = 1;
    step.y = 0;
    last_step = step;
    score   = 0;
    playing = 1;
    paused  = 0;
    place_food();
}

/* Without a sound card, nothing happens */
static void game_over(void) {
    playing = 0;
    beep(330, 90);
    beep(220, 160);
    if (score > best) best = score;
}

static void move(void) {
    cell_t head = {snake[0].x + step.x, snake[0].y + step.y};
    int ate = head.x == food.x && head.y == food.y;
    last_step = step;

    /* The end of the tail moves away, unless the snake grows */
    if (head.x < 0 || head.x >= COLS || head.y < 0 || head.y >= ROWS ||
        on_snake(head, ate ? length : length - 1)) {
        game_over();
        return;
    }
    if (ate) length++;
    for (int i = length - 1; i > 0; i--) snake[i] = snake[i - 1];
    snake[0] = head;
    if (!ate) return;
    score++;
    beep(660, 30);
    beep(990, 50);
    if (length == COLS * ROWS) game_over();           /* won: the field is full */
    else place_food();
}

static void draw_block(cell_t c, int margin, uint32_t color) {
    draw_rect(&window.surface, rect(c.x * CELL + margin, TOP + c.y * CELL + margin,
                                    CELL - 2 * margin, CELL - 2 * margin), color);
}

static void draw(void) {
    const surface_t *s = &window.surface;
    char text[48] = "Score ", number[12];
    itoa(score, number, 10);
    strcat(text, number);
    strcat(text, "   Best ");
    itoa(best, number, 10);
    strcat(text, number);
    draw_rect(s, rect(0, 0, s->width, TOP), BACKGROUND);
    draw_text(s, 10, 6, text, 0xFFFFFF);

    for (int y = 0; y < ROWS; y++) {
        for (int x = 0; x < COLS; x++) {
            cell_t c = {x, y};
            draw_block(c, 0, (x + y) % 2 ? FIELD_A : FIELD_B);
        }
    }
    draw_block(food, 4, FOOD);
    for (int i = length - 1; i >= 0; i--) draw_block(snake[i], 1, i ? SNAKE : HEAD);

    if (!playing || paused) {
        rect_t box = rect(s->width / 2 - 150, s->height / 2 - 34, 300, 68);
        draw_rect(s, box, BACKGROUND);
        draw_border(s, box, 0xFFFFFF);
        box.height /= 2;
        draw_centered(s, box, paused ? "Paused" : "Game over", 0xFFFFFF);
        box.y += box.height - 6;
        draw_centered(s, box, paused ? "Space: go on" : "Enter: play again", 0xA9B4C0);
    }
    window_show(&window);
}

static void turn(int x, int y) {
    if (x == -last_step.x && y == -last_step.y) return;      /* not backwards */
    step.x = x;
    step.y = y;
}

static void key(int code) {
    switch (code) {
        case KEY_UP_ARROW:    case 'w': case 'W': turn(0, -1); break;
        case KEY_DOWN_ARROW:  case 's': case 'S': turn(0, 1);  break;
        case KEY_LEFT_ARROW:  case 'a': case 'A': turn(-1, 0); break;
        case KEY_RIGHT_ARROW: case 'd': case 'D': turn(1, 0);  break;
        case ' ':       if (playing) paused = !paused;  break;
        case KEY_ENTER: if (!playing) new_game();       break;
    }
}

/* Milliseconds per step: faster as the snake gets longer */
static uint32_t pace(void) {
    return score < 30 ? 170u - (uint32_t)score * 3 : 80;
}

int main(void) {
    int result = window_open(&window, "Snake", COLS * CELL, TOP + ROWS * CELL);
    if (result < 0) {
        printf("snake: %s.\n", error_text(result));
        return 1;
    }
    seed = uptime_ms();
    new_game();
    draw();

    uint32_t next = uptime_ms() + pace();
    for (;;) {
        event_t event;
        int left = (int)(next - uptime_ms());
        if (next_event(&event, left > 0 ? left : 0) > 0) {
            if (event.type == EVENT_CLOSE) return 0;
            if (event.type != EVENT_KEY) continue;
            key(event.key);
            draw();
        }
        if ((int)(next - uptime_ms()) > 0) continue;
        next = uptime_ms() + pace();
        if (playing && !paused) {
            move();
            draw();
        }
    }
}
