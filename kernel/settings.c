/* ============================================================================
 * kernel/settings.c — What The User Has Chosen
 *
 * Purpose : Keeps the settings in the file SETTINGS_FILE, one per line: a name
 *           and its values. It can be edited by hand, too.
 * ============================================================================ */

#include "../include/settings.h"
#include "../include/desktop.h"
#include "../include/filesystem.h"
#include "../include/memory.h"

settings_t settings = SETTINGS_DEFAULT;

static int is_valid(const settings_t *s) {
    return s->volume >= 0 && s->volume <= 100 &&
           s->time_zone >= -MAX_TIME_ZONE && s->time_zone <= MAX_TIME_ZONE &&
           s->background_top <= 0xFFFFFF && s->background_bottom <= 0xFFFFFF &&
           s->accent <= 0xFFFFFF;
}

/* --------------------------------------------------------------------------
 * Reading
 * -------------------------------------------------------------------------- */

/* If the text goes on with this word and a space, skip them */
static int skip_word(const char **text, const char *word) {
    size_t length = strlen(word);
    if (strncmp(*text, word, length) != 0 || (*text)[length] != ' ') return 0;
    *text += length + 1;
    return 1;
}

static uint32_t read_color(const char **text) {
    uint32_t color = 0;
    while (**text == ' ') (*text)++;
    for (int i = 0; i < 6; i++, (*text)++) {
        char c = **text;
        if (c >= '0' && c <= '9')      color = color << 4 | (uint32_t)(c - '0');
        else if (c >= 'A' && c <= 'F') color = color << 4 | (uint32_t)(c - 'A' + 10);
        else if (c >= 'a' && c <= 'f') color = color << 4 | (uint32_t)(c - 'a' + 10);
        else return 0xFFFFFFFF;                          /* not a colour */
    }
    return color;
}

static void read_line(const char *line) {
    settings_t wanted = settings;
    if (skip_word(&line, "volume")) {
        wanted.volume = atoi(line);
    } else if (skip_word(&line, "timezone")) {
        wanted.time_zone = atoi(line);
    } else if (skip_word(&line, "background")) {
        wanted.background_top    = read_color(&line);
        wanted.background_bottom = read_color(&line);
    } else if (skip_word(&line, "windows")) {
        wanted.accent = read_color(&line);
    }
    if (is_valid(&wanted)) settings = wanted;
}

void settings_load(void) {
    char text[256];
    int  length = fs_read(SETTINGS_FILE, 0, text, sizeof(text) - 1);
    if (length <= 0) return;
    text[length] = '\0';
    for (const char *line = text; line; line = strchr(line, '\n')) {
        if (*line == '\n') line++;
        read_line(line);
    }
}

/* --------------------------------------------------------------------------
 * Changing
 * -------------------------------------------------------------------------- */
static void add_number(char *text, const char *name, int value) {
    char digits[12];
    itoa(value, digits, 10);
    strcat(text, name);
    strcat(text, " ");
    strcat(text, digits);
}

static void add_color(char *text, uint32_t color) {
    char digits[8] = " ";
    for (int i = 0; i < 6; i++) digits[1 + i] = "0123456789ABCDEF"[color >> (20 - 4 * i) & 15];
    digits[7] = '\0';
    strcat(text, digits);
}

static int save(void) {
    char text[128] = "";
    add_number(text, "volume", settings.volume);
    add_number(text, "\ntimezone", settings.time_zone);
    strcat(text, "\nbackground");
    add_color(text, settings.background_top);
    add_color(text, settings.background_bottom);
    strcat(text, "\nwindows");
    add_color(text, settings.accent);
    strcat(text, "\n");

    if (fs_lock() < 0) return ERR_FAILED;
    int result = fs_create(SETTINGS_FILE, 0);
    if (result == 0 || result == ERR_EXISTS) result = fs_write(SETTINGS_FILE, text, strlen(text));
    fs_unlock();
    return result < 0 ? result : 0;
}

int settings_change(const settings_t *wanted, int save_them) {
    if (!is_valid(wanted)) return ERR_FAILED;
    settings = *wanted;
    desktop_settings_changed();
    return save_them ? save() : 0;
}
