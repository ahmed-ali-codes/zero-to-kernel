/* clock — an analog clock in a window (UTC, like the "date" command) */

#include "window.h"

#define SIZE        220
#define TEXT_LINE   30
#define BACKGROUND  0x1E2530
#define FACE        0xF4F1EA
#define DARK        0x222B36
#define RED         0xD64541

/* Sine of 0, 6, ... 90 degrees, times 1000. One step is one minute. */
static const short quarter[16] = {
    0, 105, 208, 309, 407, 500, 588, 669, 743, 809, 866, 914, 951, 978, 995, 1000,
};

static int center_x, center_y, radius;      /* these depend on the window */

static int sine(int step) {
    step = (step % 60 + 60) % 60;
    if (step >= 30) return -sine(step - 30);
    return quarter[step <= 15 ? step : 30 - step];
}

/* The point `length` pixels from the centre, `step` minutes past 12 */
static int point_x(int step, int length) { return center_x + sine(step) * length / 1000; }
static int point_y(int step, int length) { return center_y - sine(step + 15) * length / 1000; }

static void draw_disc(const surface_t *s, int size, uint32_t color) {
    int half = size;
    for (int y = 0; y <= size; y++) {
        while (half * half + y * y > size * size) half--;
        draw_rect(s, rect(center_x - half, center_y - y, 2 * half + 1, 1), color);
        draw_rect(s, rect(center_x - half, center_y + y, 2 * half + 1, 1), color);
    }
}

static void draw_hand(const surface_t *s, int step, int length, int width, uint32_t color) {
    for (int dx = 0; dx < width; dx++) {
        for (int dy = 0; dy < width; dy++) {
            int x = dx - width / 2, y = dy - width / 2;
            draw_line(s, center_x + x, center_y + y, point_x(step, length) + x,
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
    int height = s->height - TEXT_LINE;
    center_x = s->width / 2;
    center_y = height / 2;
    radius   = (s->width < height ? s->width : height) / 2 - 14;

    draw_rect(s, s->clip, BACKGROUND);
    draw_disc(s, radius + 4, DARK);
    draw_disc(s, radius, FACE);
    for (int step = 0; step < 60; step++) {
        int length = step % 5 ? radius / 24 : radius / 8;
        draw_line(s, point_x(step, radius - 4), point_y(step, radius - 4),
                  point_x(step, radius - 4 - length), point_y(step, radius - 4 - length), DARK);
    }
    draw_hand(s, t->hour % 12 * 5 + t->minute / 12, radius * 52 / 100, 5, DARK);
    draw_hand(s, t->minute, radius * 77 / 100, 3, DARK);
    draw_hand(s, t->second, radius * 83 / 100, 1, RED);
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
    draw_centered(s, rect(0, height, s->width, TEXT_LINE - 6), text, FACE);
}

int main(void) {
    window_t   w;
    rtc_time_t now, shown = {0};
    event_t    event;
    int result = window_open(&w, "Clock", SIZE, SIZE + TEXT_LINE);
    if (result < 0) {
        printf("clock: %s.\n", error_text(result));
        return 1;
    }
    window_resizable(&w, 180, 120 + TEXT_LINE);
    for (;;) {
        if (get_time(&now) == 0 && memcmp(&now, &shown, sizeof(now)) != 0) {
            draw_clock(&w.surface, &now);
            window_show(&w);
            shown = now;
        }
        if (next_event(&event, 200) <= 0) continue;
        if (event.type == EVENT_CLOSE) return 0;
        if (event.type == EVENT_RESIZE) {
            window_resized(&w, &event);
            memset(&shown, 0, sizeof(shown));    /* draw at once */
        }
    }
}
