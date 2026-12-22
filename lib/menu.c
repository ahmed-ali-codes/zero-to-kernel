/* ============================================================================
 * lib/menu.c — Right-Click Menus, for the kernel and the programs
 * ============================================================================ */

#include "../include/menu.h"
#include "../include/keys.h"
#include "../include/string.h"

#define ROW         22
#define EDGE        4                    /* above and below the items */

#define BACKGROUND  0xFBFBFC
#define FRAME       0x6B7480
#define TEXT        0x1C232B
#define SELECTED    0x2F6FDE

void menu_clear(menu_t *m) { memset(m, 0, sizeof(*m)); }

void menu_add(menu_t *m, const char *label, int id) {
    if (m->count == MENU_MAX) return;
    m->labels[m->count] = label;
    m->ids[m->count++]  = id;
}

void menu_open(menu_t *m, int x, int y, rect_t bounds) {
    m->width = 0;
    for (int i = 0; i < m->count; i++) {
        int width = (int)strlen(m->labels[i]) * FONT_WIDTH + 32;
        if (width > m->width) m->width = width;
    }
    int height = m->count * ROW + 2 * EDGE;
    if (x + m->width > bounds.x + bounds.width)  x = bounds.x + bounds.width - m->width;
    if (y + height > bounds.y + bounds.height)   y = bounds.y + bounds.height - height;
    m->x = x < bounds.x ? bounds.x : x;
    m->y = y < bounds.y ? bounds.y : y;
    m->selected = -1;
    m->open     = m->count > 0;
}

rect_t menu_area(const menu_t *m) {
    if (!m->open) return rect(0, 0, 0, 0);
    return rect(m->x, m->y, m->width, m->count * ROW + 2 * EDGE);
}

void menu_draw(const surface_t *s, const menu_t *m) {
    if (!m->open) return;
    draw_rect(s, menu_area(m), BACKGROUND);
    draw_border(s, menu_area(m), FRAME);
    for (int i = 0; i < m->count; i++) {
        int y = m->y + EDGE + i * ROW, on = i == m->selected;
        if (on) draw_rect(s, rect(m->x + 1, y, m->width - 2, ROW), SELECTED);
        draw_text(s, m->x + 16, y + (ROW - FONT_HEIGHT) / 2, m->labels[i], on ? 0xFFFFFF : TEXT);
    }
}

static int item_at(const menu_t *m, int x, int y) {
    if (!rect_has(menu_area(m), x, y) || y < m->y + EDGE) return -1;
    int index = (y - m->y - EDGE) / ROW;
    return index < m->count ? index : -1;
}

int menu_move(menu_t *m, int x, int y) {
    int before = m->selected;
    m->selected = item_at(m, x, y);
    return m->selected != before;
}

int menu_click(menu_t *m, int x, int y) {
    int index = item_at(m, x, y);
    m->open = 0;
    return index < 0 ? -1 : m->ids[index];
}

int menu_key(menu_t *m, int key) {
    if (key == KEY_DOWN_ARROW) m->selected = (m->selected + 1) % m->count;
    if (key == KEY_UP_ARROW)   m->selected = m->selected > 0 ? m->selected - 1 : m->count - 1;
    if (key == KEY_ESC) m->open = 0;
    if (key != KEY_ENTER) return -1;
    m->open = 0;
    return m->selected < 0 ? -1 : m->ids[m->selected];
}
