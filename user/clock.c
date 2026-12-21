/* clock — an analog clock in a window (UTC, like the "date" command) */

#include "window.h"

#define SIZE        220
#define CENTER      (SIZE / 2)
#define RADIUS      96
#define BACKGROUND  0x1E2530
#define FACE        0xF4F1EA
#define DARK        0x222B36
#define RED         0xD64541

/* Sine of 0, 6, ... 90 degrees, times 1000. One step is one minute. */
static const short quarter[16] = {
    0, 105, 208, 309, 407, 500, 588, 669, 743, 809, 866, 914, 951, 978, 995, 1000,
};

static int sine(int step) {
    step = (step % 60 + 60) % 60;
    if (step >= 30) return -sine(step - 30);
    return quarter[step <= 15 ? step : 30 - step];
}

/* The point `length` pixels from the centre, `step` minutes past 12 */
static int point_x(int step, int length) { return CENTER + sine(step) * length / 1000; }
static int point_y(int step, int length) { return CENTER - sine(step + 15) * length / 1000; }

static void draw_disc(const surface_t *s, int radius, uint32_t color) {
    int half = radius;
    for (int y = 0; y <= radius; y++) {
        while (half * half + y * y > radius * radius) half--;
        draw_rect(s, rect(CENTER - half, CENTER - y, 2 * half + 1, 1), color);
        draw_rect(s, rect(CENTER - half, CENTER + y, 2 * half + 1, 1), color);
    }
}

static void draw_hand(const surface_t *s, int step, int length, int width, uint32_t color) {
    for (int dx = 0; dx < width; dx++) {
        for (int dy = 0; dy < width; dy++) {
            int x = dx - width / 2, y = dy - width / 2;
            draw_line(s, CENTER + x, CENTER + y, point_x(step, length) + x,
                      point_y(step, length) + y, color);
        }
    }
}

static char *two_digits(char *out, int number) {
    *out++ = (char)('0' + number / 10);
    *out++ = (char)('0' + number % 10);
    return out;
}

static void draw_clock(const surface_t *s, const rtc_time_t *t) {
    draw_rect(s, s->clip, BACKGROUND);
    draw_disc(s, RADIUS + 4, DARK);
    draw_disc(s, RADIUS, FACE);
    for (int step = 0; step < 60; step++) {
        int length = step % 5 ? 4 : 12;
        draw_line(s, point_x(step, RADIUS - 4), point_y(step, RADIUS - 4),
                  point_x(step, RADIUS - 4 - length), point_y(step, RADIUS - 4 - length), DARK);
    }
    draw_hand(s, t->hour % 12 * 5 + t->minute / 12, 50, 5, DARK);
    draw_hand(s, t->minute, 74, 3, DARK);
    draw_hand(s, t->second, 80, 1, RED);
    draw_disc(s, 4, RED);

    char text[24], *p = text;
    p = two_digits(p, t->year / 100);
    p = two_digits(p, t->year % 100);
    *p++ = '-';
    p = two_digits(p, t->month);
    *p++ = '-';
    p = two_digits(p, t->day);
    *p++ = ' ';
    *p++ = ' ';
    p = two_digits(p, t->hour);
    *p++ = ':';
    p = two_digits(p, t->minute);
    *p++ = ':';
    p = two_digits(p, t->second);
    *p = '\0';
    draw_centered(s, rect(0, SIZE, SIZE, 24), text, FACE);
}

int main(void) {
    window_t   w;
    rtc_time_t now, shown = {0};
    event_t    event;
    int result = window_open(&w, "Clock", SIZE, SIZE + 30);
    if (result < 0) {
        printf("clock: %s.\n", error_text(result));
        return 1;
    }
    for (;;) {
        if (get_time(&now) == 0 && memcmp(&now, &shown, sizeof(now)) != 0) {
            draw_clock(&w.surface, &now);
            window_show(&w);
            shown = now;
        }
        if (next_event(&event, 200) > 0 && event.type == EVENT_CLOSE) return 0;
    }
}
