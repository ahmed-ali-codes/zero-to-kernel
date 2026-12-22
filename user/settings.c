/* settings — volume, time zone and colours, in a window
 *
 * With the keyboard: up and down choose a line, left and right change it. */

#include "window.h"
#include "picture.h"

#define WIDTH       480
#define HEIGHT      366
#define LEFT        20
#define RIGHT       (WIDTH - 20)
#define SWATCH      40
#define GAP         12
#define REFRESH_MS  1000

#define BACKGROUND  0xF5F6F8
#define LINE        0xD5DAE1
#define TEXT        0x1C232B
#define FAINT       0x6B7480
#define ERROR       0xB03A2E

static window_t   window;
static settings_t now;
static int        has_sound;
static int        has_picture;                 /* behind the windows */
static int        sliding = 0;                 /* the volume is being dragged */
static int        error   = 0;                 /* from the last change */

enum { VOLUME, ZONE, DESKTOP, WINDOWS, ROWS };
static int row = VOLUME;                       /* the one the keyboard changes */

/* --------------------------------------------------------------------------
 * What there is to choose from
 * -------------------------------------------------------------------------- */
static const struct { uint32_t top, bottom; } backgrounds[] = {
    {0x1B2A41, 0x3F6B7D}, {0x10151F, 0x2B3648}, {0x14342B, 0x5B8C5A}, {0x2B1B3D, 0x8A4F7D},
    {0x3A1C1C, 0xB5653A}, {0x1D3F72, 0x7FB2E5}, {0x3B3F45, 0x8B929B}, {0x000000, 0x000000},
};
static const uint32_t accents[] = {
    0x2F6FDE, 0x1F8A70, 0x3C8D40, 0xB8621B, 0xB03A5B, 0x7A4FC2, 0x4A5A6E, 0x20262E,
};
#define CHOICES 8                              /* of each */

/* Summer time is not switched automatically, so some places appear twice */
static const struct { short minutes; const char *places; } zones[] = {
    {-720, "Baker Island"},                {-660, "Pago Pago"},
    {-600, "Honolulu"},                    {-570, "Marquesas Islands"},
    {-540, "Anchorage (winter)"},          {-480, "Los Angeles (winter)"},
    {-420, "Denver (winter), Phoenix"},    {-360, "Chicago (winter), Mexico City"},
    {-300, "New York (winter), Lima"},     {-240, "New York (summer), La Paz"},
    {-210, "St. John's (winter)"},         {-180, "Sao Paulo, Buenos Aires"},
    {-150, "St. John's (summer)"},         {-120, "South Georgia"},
    {-60,  "Cape Verde"},                  {0,    "London (winter), Accra"},
    {60,   "London (summer), Lagos"},      {120,  "Berlin (summer), Johannesburg"},
    {180,  "Riyadh, Istanbul, Nairobi"},   {210,  "Tehran"},
    {240,  "Dubai, Baku"},                 {270,  "Kabul"},
    {300,  "Karachi, Tashkent"},           {330,  "Delhi, Colombo"},
    {345,  "Kathmandu"},                   {360,  "Dhaka"},
    {390,  "Yangon"},                      {420,  "Bangkok, Jakarta"},
    {480,  "Singapore, Beijing, Perth"},   {525,  "Eucla"},
    {540,  "Tokyo, Seoul"},                {570,  "Darwin"},
    {600,  "Brisbane, Sydney (winter)"},   {630,  "Adelaide (summer)"},
    {660,  "Sydney (summer), Noumea"},     {720,  "Auckland (winter), Fiji"},
    {765,  "Chatham Islands (winter)"},    {780,  "Auckland (summer), Tonga"},
    {825,  "Chatham Islands (summer)"},    {840,  "Kiritimati"},
};
#define ZONES ((int)(sizeof(zones) / sizeof(zones[0])))

/* --------------------------------------------------------------------------
 * Places in the window
 * -------------------------------------------------------------------------- */
static int row_top(int which) {
    static const short tops[ROWS] = {12, 80, 160, 240};
    return tops[which];
}

static rect_t slider(void)     { return rect(LEFT, row_top(VOLUME) + 36, 360, 8); }
static rect_t earlier(void)    { return rect(LEFT, row_top(ZONE) + 26, 32, 28); }
static rect_t later(void)      { return rect(RIGHT - 32, row_top(ZONE) + 26, 32, 28); }
static rect_t defaults(void)   { return rect(RIGHT - 130, HEIGHT - 40, 130, 28); }

static rect_t swatch(int which, int index) {
    return rect(LEFT + index * (SWATCH + GAP), row_top(which) + 26, SWATCH, SWATCH - 8);
}

/* --------------------------------------------------------------------------
 * Drawing
 * -------------------------------------------------------------------------- */
static void draw_heading(const surface_t *s, int which, const char *text) {
    if (which != VOLUME) draw_rect(s, rect(LEFT, row_top(which) - 8, RIGHT - LEFT, 1), LINE);
    if (which == row) draw_rect(s, rect(LEFT - 10, row_top(which) + 3, 4, 14), now.accent);
    draw_text(s, LEFT, row_top(which) + 2, text, TEXT);
}

static void draw_swatch(const surface_t *s, rect_t r, uint32_t top, uint32_t bottom, int chosen) {
    if (chosen) {
        draw_rect(s, rect(r.x - 4, r.y - 4, r.width + 8, r.height + 8), TEXT);
        draw_rect(s, rect(r.x - 2, r.y - 2, r.width + 4, r.height + 4), BACKGROUND);
    }
    draw_rect(s, rect(r.x, r.y, r.width, r.height / 2), top);
    draw_rect(s, rect(r.x, r.y + r.height / 2, r.width, r.height - r.height / 2), bottom);
}

static void draw_volume(const surface_t *s) {
    rect_t bar = slider();
    draw_heading(s, VOLUME, "Volume");
    if (!has_sound) {
        draw_text(s, LEFT, bar.y - 4, "This computer has no sound card that MiniOS knows.", FAINT);
        return;
    }
    int at = bar.width * now.volume / 100;
    draw_rect(s, bar, LINE);
    draw_rect(s, rect(bar.x, bar.y, at, bar.height), now.accent);
    draw_rect(s, rect(bar.x + at - 5, bar.y - 6, 10, bar.height + 12), TEXT);
    char text[8];
    itoa(now.volume, text, 10);
    strcat(text, "%");
    draw_text(s, bar.x + bar.width + 24, bar.y - 4, text, TEXT);
}

static void draw_zone(const surface_t *s) {
    const char *places = "";
    char text[64];
    for (int i = 0; i < ZONES; i++) {
        if (zones[i].minutes == now.time_zone) places = zones[i].places;
    }
    draw_heading(s, ZONE, "Time zone");
    draw_button(s, earlier(), "<", 0);
    draw_button(s, later(), ">", 0);
    zone_text(text, now.time_zone);
    if (places[0]) strcat(text, "  ");
    strcat(text, places);
    int left = earlier().x + earlier().width;
    draw_centered(s, rect(left, earlier().y, later().x - left, earlier().height), text, TEXT);

    rtc_time_t time;
    if (get_time(&time) < 0) return;
    char clock[8] = {(char)('0' + time.hour / 10), (char)('0' + time.hour % 10), ':',
                     (char)('0' + time.minute / 10), (char)('0' + time.minute % 10), '\0'};
    strcpy(text, "Now: ");
    strcat(text, clock);
    draw_text(s, RIGHT - (int)strlen(text) * FONT_WIDTH, row_top(ZONE) + 2, text, FAINT);
}

static void draw(void) {
    const surface_t *s = &window.surface;
    draw_rect(s, s->clip, BACKGROUND);
    draw_volume(s);
    draw_zone(s);

    draw_heading(s, DESKTOP, has_picture ? "Desktop colour (removes the picture)" : "Desktop colour");
    draw_heading(s, WINDOWS, "Window colour");
    for (int i = 0; i < CHOICES; i++) {
        draw_swatch(s, swatch(DESKTOP, i), backgrounds[i].top, backgrounds[i].bottom,
                    !has_picture && now.background_top == backgrounds[i].top &&
                    now.background_bottom == backgrounds[i].bottom);
        draw_swatch(s, swatch(WINDOWS, i), accents[i], accents[i], now.accent == accents[i]);
    }

    draw_rect(s, rect(LEFT, HEIGHT - 50, RIGHT - LEFT, 1), LINE);
    draw_button(s, defaults(), "Reset all", 0);
    if (error < 0) {
        draw_text(s, LEFT, HEIGHT - 34, "Not saved: ", ERROR);
        draw_text(s, LEFT + 11 * FONT_WIDTH, HEIGHT - 34, error_text(error), ERROR);
    }
    window_show(&window);
}

/* --------------------------------------------------------------------------
 * Changing
 * -------------------------------------------------------------------------- */
static void use(int save) { error = change_settings(&now, save); }

static void remove_picture(void) {
    if (!has_picture) return;
    int result = wallpaper_remove();
    if (result < 0) error = result;
}

static void step_zone(int direction) {
    if (direction > 0) {
        for (int i = 0; i < ZONES; i++) {
            if (zones[i].minutes <= now.time_zone) continue;
            now.time_zone = zones[i].minutes;
            break;
        }
    } else {
        for (int i = ZONES - 1; i >= 0; i--) {
            if (zones[i].minutes >= now.time_zone) continue;
            now.time_zone = zones[i].minutes;
            break;
        }
    }
    use(1);
}

static void set_volume(int percent, int final) {
    if (!has_sound) return;
    now.volume = percent < 0 ? 0 : percent > 100 ? 100 : percent;
    use(final);
    if (final) beep(660, 80);                  /* that is how loud it is now */
}

static void choose(int which, int index) {
    if (index < 0 || index >= CHOICES) return;
    if (which == WINDOWS) {
        now.accent = accents[index];
    } else {
        now.background_top    = backgrounds[index].top;
        now.background_bottom = backgrounds[index].bottom;
    }
    use(1);
    if (which == DESKTOP) remove_picture();
}

static int chosen(int which) {
    if (which == DESKTOP && has_picture) return -1;
    for (int i = 0; i < CHOICES; i++) {
        if (which == WINDOWS ? now.accent == accents[i]
                             : now.background_top == backgrounds[i].top &&
                               now.background_bottom == backgrounds[i].bottom) return i;
    }
    return -1;                                 /* a picture, or set by hand in the file */
}

static void press_key(int key) {
    int direction = key == KEY_RIGHT_ARROW ? 1 : key == KEY_LEFT_ARROW ? -1 : 0;
    if (key == KEY_UP_ARROW && row > 0) row--;
    if (key == KEY_DOWN_ARROW && row < ROWS - 1) row++;
    if (!direction) return;
    if (row == VOLUME)    set_volume(now.volume + direction * 5, 1);
    else if (row == ZONE) step_zone(direction);
    else if (chosen(row) < 0) choose(row, 0);
    else choose(row, chosen(row) + direction);
}

static void slide(int x, int final) {
    rect_t bar = slider();
    set_volume(((x - bar.x) * 100 + bar.width / 2) / bar.width, final);
}

static void click(int x, int y) {
    rect_t bar = slider();
    for (int i = 0; i < ROWS; i++) {
        if (y >= row_top(i) - 8 && y < HEIGHT - 50) row = i;
    }
    if (has_sound && rect_has(rect(bar.x - 8, bar.y - 10, bar.width + 16, 28), x, y)) {
        sliding = 1;
        slide(x, 0);
    }
    if (rect_has(earlier(), x, y)) step_zone(-1);
    if (rect_has(later(), x, y))   step_zone(1);
    for (int i = 0; i < CHOICES; i++) {
        if (rect_has(swatch(DESKTOP, i), x, y)) choose(DESKTOP, i);
        if (rect_has(swatch(WINDOWS, i), x, y)) choose(WINDOWS, i);
    }
    if (rect_has(defaults(), x, y)) {
        static const settings_t initial = SETTINGS_DEFAULT;
        now = initial;
        use(1);
        remove_picture();
    }
}

int main(void) {
    int result = window_open(&window, "Settings", WIDTH, HEIGHT);
    if (result < 0) {
        printf("settings: %s.\n", error_text(result));
        return 1;
    }
    has_sound = volume(-1) >= 0;
    for (;;) {
        event_t event;
        screen_info_t screen = {0, 0, 0};
        if (!sliding) get_settings(&now);      /* another program may change them */
        get_screen(&screen);
        has_picture = screen.has_wallpaper;
        draw();
        result = next_event(&event, REFRESH_MS);
        while (result > 0 && event.type == EVENT_MOUSE_MOVE && !sliding) {
            result = next_event(&event, REFRESH_MS);
        }
        if (result <= 0) continue;
        if (event.type == EVENT_CLOSE) return 0;
        if (event.type == EVENT_KEY && !sliding) press_key(event.key);
        if (event.type == EVENT_MOUSE_DOWN) click(event.x, event.y);
        if (event.type == EVENT_MOUSE_MOVE && sliding) slide(event.x, 0);
        if (event.type == EVENT_MOUSE_UP && sliding) {
            slide(event.x, 1);
            sliding = 0;
        }
    }
}
