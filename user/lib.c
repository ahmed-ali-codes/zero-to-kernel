/* user/lib.c — Functions for MiniOS programs, linked into each of them */

#include "lib.h"
#include "../include/format.h"

/* --------------------------------------------------------------------------
 * System calls (described in include/syscall.h)
 * -------------------------------------------------------------------------- */
static int call4(int number, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    int result;
    __asm__ volatile ("int $0x80" : "=a"(result)
                      : "a"(number), "b"(a), "c"(b), "d"(c), "S"(d) : "memory");
    return result;
}

#define CALL(number, a, b, c, d) \
    call4(number, (uint32_t)(a), (uint32_t)(b), (uint32_t)(c), (uint32_t)(d))

void exit(int code) {
    CALL(SYS_EXIT, code, 0, 0, 0);
    for (;;) { }
}

void     sleep_ms(uint32_t ms)              { CALL(SYS_SLEEP, ms, 0, 0, 0); }
uint32_t uptime_ms(void)                    { return (uint32_t)CALL(SYS_UPTIME, 0, 0, 0, 0); }
int      my_id(void)                        { return CALL(SYS_ID, 0, 0, 0, 0); }
void    *more_memory(size_t bytes)          { return (void *)CALL(SYS_GROW, bytes, 0, 0, 0); }

int      write(const char *text, size_t n)  { return CALL(SYS_WRITE, text, n, 0, 0); }
int      read_key(void)                     { return CALL(SYS_READ_KEY, 0, 0, 0, 0); }
void     clear_screen(void)                 { CALL(SYS_CLEAR, 0, 0, 0, 0); }
void     set_color(vga_color_t t, vga_color_t b) { CALL(SYS_COLOR, t, b, 0, 0); }
void     move_cursor(int row, int col)      { CALL(SYS_CURSOR, row, col, 0, 0); }
void     hold_output(int on)                { CALL(SYS_HOLD, on, 0, 0, 0); }

int      file_size(const char *path)        { return CALL(SYS_FILE_SIZE, path, 0, 0, 0); }
int      file_info(const char *path, file_info_t *i) { return CALL(SYS_FILE_INFO, path, i, sizeof(*i), 0); }
int      create_file(const char *path)      { return CALL(SYS_CREATE, path, 0, 0, 0); }
int      make_directory(const char *path)   { return CALL(SYS_CREATE, path, 1, 0, 0); }
int      delete_file(const char *path)      { return CALL(SYS_DELETE, path, 0, 0, 0); }
int      move_file(const char *from, const char *to) { return CALL(SYS_MOVE, from, to, 0, 0); }
int      go_to_directory(const char *path)  { return CALL(SYS_GO_TO, path, 0, 0, 0); }

int      start_program(const char *path, const char *line) { return CALL(SYS_START, path, line, 0, 0); }
int      wait_for(int id, task_result_t *result)  { return CALL(SYS_WAIT, id, result, 0, 0); }
int      collect(task_result_t *result)     { return CALL(SYS_COLLECT, result, 0, 0, 0); }
int      kill(int id)                       { return CALL(SYS_KILL, id, 0, 0, 0); }
int      list_tasks(task_info_t *tasks, int max)  { return CALL(SYS_TASKS, tasks, max, 0, 0); }

int      get_time(rtc_time_t *time)         { return CALL(SYS_TIME, time, 0, 0, 0); }
int      get_settings(settings_t *s)         { return CALL(SYS_SETTINGS, s, 0, 0, 0); }
int      change_settings(const settings_t *s, int save) { return CALL(SYS_CHANGE, s, save, 0, 0); }
int      get_system(system_info_t *info)    { return CALL(SYS_SYSTEM, info, 0, 0, 0); }
int      power_off(int anyway)              { return CALL(SYS_POWER, POWER_OFF, anyway, 0, 0); }
int      restart(int anyway)                { return CALL(SYS_POWER, POWER_RESTART, anyway, 0, 0); }

int read_file(const char *path, uint32_t offset, void *buffer, size_t size) {
    return CALL(SYS_READ_FILE, path, offset, buffer, size);
}

int write_file(const char *path, const void *data, size_t size) {
    return CALL(SYS_WRITE_FILE, path, data, size, 0);
}

void put_at(int row, int col, const char *text, size_t length) {
    CALL(SYS_PUT_AT, row, col, text, length);
}

void get_cursor(int *row, int *col) {
    int at = CALL(SYS_CURSOR, -1, -1, 0, 0);
    *row = at / 256;
    *col = at % 256;
}

void get_size(int *rows, int *cols) {
    int size = CALL(SYS_TEXT_SIZE, 0, 0, 0, 0);
    *rows = size / 256;
    *cols = size % 256;
}

/* --------------------------------------------------------------------------
 * Printing and reading text
 * -------------------------------------------------------------------------- */
void print(const char *text) { write(text, strlen(text)); }
void print_char(char c)      { write(&c, 1); }
void print_number(int n)     { printf("%d", n); }

/* Collects characters, because every write() is a system call */
typedef struct {
    char   text[128];
    size_t length;
} buffer_t;

static void put_in_buffer(char c, void *ctx) {
    buffer_t *b = ctx;
    if (b->length == sizeof(b->text)) {
        write(b->text, b->length);
        b->length = 0;
    }
    b->text[b->length++] = c;
}

void printf(const char *format, ...) {
    buffer_t b;
    va_list  args;
    b.length = 0;
    va_start(args, format);
    format_text(put_in_buffer, &b, format, args);
    va_end(args);
    write(b.text, b.length);
}

const char *error_text(int error) {
    switch (error) {
        case ERR_NOT_FOUND:     return "not found";
        case ERR_NOT_EMPTY:     return "not empty";
        case ERR_NO_SPACE:      return "no space left";
        case ERR_IO:            return "disk error";
        case ERR_BAD_NAME:      return "name has a character the disk does not allow";
        case ERR_EXISTS:        return "already exists";
        case ERR_NO_DIRECTORY:  return "no such directory";
        case ERR_IS_DIRECTORY:  return "is a directory";
        case ERR_PATH_TOO_LONG: return "path too long";
        case ERR_NO_MEMORY:     return "out of memory";
        case ERR_NOT_PROGRAM:   return "not a program";
        case ERR_OTHER_SYSTEM:  return "built for another system";
        case ERR_DAMAGED:       return "damaged file";
        case ERR_NO_GRAPHICS:   return "needs graphics, but MiniOS runs in text mode";
        case ERR_TOO_MANY:      return "too many are open";
        case ERR_NO_SOUND:      return "no sound card";
        case ERR_STOPPED:       return "stopped";
        case ERR_UNSAVED:       return "there is unsaved work";
        case ERR_INTO_ITSELF:   return "cannot be put into itself";
        default:                return "not possible";
    }
}

int read_line(char *buffer, size_t size) {
    size_t length = 0;
    while (length < size - 1) {
        int key = read_key();
        if (key < 0) return key;
        if (key == KEY_ENTER) {
            print_char('\n');
            break;
        }
        if (key == KEY_BACKSPACE && length > 0) {
            length--;
            print_char('\b');
        }
        if (key < 32 || key > 126) continue;
        buffer[length++] = (char)key;
        print_char((char)key);
    }
    buffer[length] = '\0';
    return (int)length;
}

int get_screen(screen_info_t *screen) { return CALL(SYS_SCREEN, screen, 0, 0, 0); }

int copy_screen(uint32_t *pixels, int width, int height) {
    return CALL(SYS_SCREENSHOT, pixels, width, height, 0);
}

int show_wallpaper(const uint32_t *pixels, int width, int height) {
    return CALL(SYS_WALLPAPER, pixels, width, height, 0);
}

static char small_letter(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

int has_ending(const char *name, const char *ending) {
    size_t length = strlen(name), wanted = strlen(ending);
    if (length <= wanted) return 0;
    for (size_t i = 0; i < wanted; i++) {
        if (small_letter(name[length - wanted + i]) != ending[i]) return 0;
    }
    return 1;
}

int is_picture(const char *name) {
    return has_ending(name, ".png") || has_ending(name, ".jpg") || has_ending(name, ".jpeg") ||
           has_ending(name, ".bmp");
}

void zone_text(char *text, int zone) {
    int minutes = zone < 0 ? -zone : zone;
    strcpy(text, "UTC");
    if (!zone) return;
    strcat(text, zone < 0 ? "-" : "+");
    itoa(minutes / 60, text + strlen(text), 10);
    if (minutes % 60 == 0) return;
    strcat(text, minutes % 60 < 10 ? ":0" : ":");
    itoa(minutes % 60, text + strlen(text), 10);
}

int to_number(const char *text) {
    int number = 0;
    while (*text >= '0' && *text <= '9' && number < 100000000) {
        number = number * 10 + (*text++ - '0');
    }
    return number;
}

/* --------------------------------------------------------------------------
 * Memory: a list of blocks, ordered by address. free() merges neighbours;
 * memory is never given back to the kernel before the program ends.
 * -------------------------------------------------------------------------- */
typedef struct block {
    struct block *next;
    size_t        size;             /* without this header */
    int           used;
    int           unused;           /* keeps the header at 16 bytes */
} block_t;

#define MINIMUM_GROWTH  (32 * 1024)

static block_t *blocks = NULL;

static block_t *take(size_t size) {
    for (block_t *b = blocks; b; b = b->next) {
        if (b->used || b->size < size) continue;
        if (b->size >= size + 2 * sizeof(block_t)) {        /* split off the rest */
            block_t *rest = (block_t *)((char *)(b + 1) + size);
            rest->next = b->next;
            rest->size = b->size - size - sizeof(block_t);
            rest->used = 0;
            b->next = rest;
            b->size = size;
        }
        b->used = 1;
        return b;
    }
    return NULL;
}

void *malloc(size_t bytes) {
    if (bytes == 0 || bytes > 0x40000000u) return NULL;
    size_t   size = (bytes + 15) & ~(size_t)15;
    block_t *b = take(size);
    if (!b) {
        size_t growth = size + sizeof(block_t);
        if (growth < MINIMUM_GROWTH) growth = MINIMUM_GROWTH;
        block_t *fresh = more_memory(growth);
        if (!fresh) return NULL;
        fresh->next = NULL;
        fresh->size = growth - sizeof(block_t);
        fresh->used = 1;
        block_t **end = &blocks;
        while (*end) end = &(*end)->next;
        *end = fresh;
        free(fresh + 1);                 /* joins it with free space before it */
        b = take(size);
    }
    return b ? b + 1 : NULL;
}

void free(void *memory) {
    if (!memory) return;
    ((block_t *)memory - 1)->used = 0;
    for (block_t *b = blocks; b; ) {
        block_t *next = b->next;
        if (next && !b->used && !next->used && (char *)(b + 1) + b->size == (char *)next) {
            b->size += sizeof(block_t) + next->size;
            b->next  = next->next;
        } else {
            b = next;
        }
    }
}

/* --------------------------------------------------------------------------
 * Sound
 * -------------------------------------------------------------------------- */
int play(const int16_t *samples, int frames) { return CALL(SYS_SOUND, samples, frames, 0, 0); }
int volume(int percent)                      { return CALL(SYS_VOLUME, percent, 0, 0, 0); }

int beep(int frequency, int ms) {
    enum { FRAMES = 480, LOUD = 9000, SOFT_EDGE = 240 };       /* 10 ms at a time */
    int16_t  samples[FRAMES * 2];
    uint32_t wave = 0, step = (uint32_t)frequency * (65536 * 16 / SOUND_RATE) +
                              (uint32_t)frequency * (65536 * 16 % SOUND_RATE) / SOUND_RATE;
    int total = ms * (SOUND_RATE / 1000);
    for (int done = 0; done < total; ) {
        int n = 0;
        for (; n < FRAMES && done < total; n++, done++) {
            int at = (int)(wave / 16 % 65536), level = 0;
            if (frequency) level = (at < 32768 ? at : 65535 - at) * 2 * LOUD / 32768 - LOUD;
            /* Starting or ending suddenly would click */
            int edge = done < total - done ? done : total - done;
            if (edge < SOFT_EDGE) level = level * edge / SOFT_EDGE;
            samples[n * 2] = samples[n * 2 + 1] = (int16_t)level;
            wave += step;
        }
        int result = play(samples, n);
        if (result < 0) return result;
    }
    return 0;
}

/* --------------------------------------------------------------------------
 * Copy and paste
 * -------------------------------------------------------------------------- */
int copy_text(const char *text, size_t length) { return CALL(SYS_COPY, text, length, 0, 0); }

int start_drag(const char *paths, size_t length, const char *label) {
    return CALL(SYS_DRAG, paths, length, label, 0);
}

void set_unsaved(int yes) {
    static int last = 0;
    if (yes != last) CALL(SYS_UNSAVED, yes, 0, 0, 0);
    last = yes;
}

void notice(const char *text) {
    char shown[60];                              /* more does not fit */
    strncpy(shown, text, sizeof(shown) - 1);
    shown[sizeof(shown) - 1] = '\0';
    CALL(SYS_NOTICE, shown, 0, 0, 0);
}

static int get_shared_text(int number, char **text, int which) {
    /* Somebody else can put another text there between the two calls */
    for (int size = 1024; ; ) {
        *text = malloc((size_t)size + 1);
        if (!*text) return ERR_NO_MEMORY;
        int length = CALL(number, *text, size, which, 0);
        if (length >= 0 && length <= size) {
            (*text)[length] = '\0';
            return length;
        }
        free(*text);
        if (length < 0) return length;
        size = length;
    }
}

int paste_text(char **text)     { return get_shared_text(SYS_PASTE, text, 0); }
int dropped_paths(char **paths) { return get_shared_text(SYS_DROPPED, paths, 0); }
int last_change(char **text, int redo) { return get_shared_text(SYS_UNDO, text, redo); }
int remember_change(const char *text, size_t length, int kind) {
    return CALL(SYS_REMEMBER, text, length, kind, 0);
}

/* --------------------------------------------------------------------------
 * Files
 * -------------------------------------------------------------------------- */
/* The kernel puts the arguments one after another, with a '\0' in place of each
 * space. So all spaces can be restored, also several in a row. */
void join_arguments(int argc, char **argv, int first, char *path) {
    path[0] = '\0';
    if (first >= argc) return;
    const char *start = argv[first], *end = argv[argc - 1] + strlen(argv[argc - 1]);
    size_t length = (size_t)(end - start);
    if (length > PATH_MAX - 1) length = PATH_MAX - 1;
    for (size_t i = 0; i < length; i++) path[i] = start[i] ? start[i] : ' ';
    path[length] = '\0';
}

int is_directory(const char *path) {
    file_info_t info;
    return file_info(path, &info) == 0 && info.is_dir;
}

int append_file(const char *path, const void *data, size_t size, uint32_t expected) {
    return CALL(SYS_APPEND, path, data, size, expected);
}
int load_file(const char *path, char **text) {
    int size = file_size(path);
    if (size < 0) return size;
    *text = malloc((size_t)size + 1);
    if (!*text) return ERR_NO_MEMORY;
    int n = read_file(path, 0, *text, (size_t)size);
    if (n < 0) {
        free(*text);
        return n;
    }
    (*text)[n] = '\0';
    return n;
}

int read_directory(const char *path, file_info_t **entries) {
    /* Other programs can add files between the two calls */
    for (int room = 32; ; room *= 2) {
        file_info_t *list = malloc((size_t)room * sizeof(file_info_t));
        if (!list) return ERR_NO_MEMORY;
        int count = CALL(SYS_LIST_DIR, path, list, room, sizeof(file_info_t));
        if (count > room) {
            free(list);
            continue;
        }
        if (count < 0) {
            free(list);
            return count;
        }
        for (int i = 1; i < count; i++) {
            file_info_t moving = list[i];
            int k = i;
            for (; k > 0 && strcmp(list[k - 1].name, moving.name) > 0; k--) list[k] = list[k - 1];
            list[k] = moving;
        }
        *entries = list;
        return count;
    }
}

/* --------------------------------------------------------------------------
 * Copying and deleting files and directories
 * -------------------------------------------------------------------------- */
/* Does `path` start with `start`? Upper and lower case are the same, as on the
 * disk. */
static int starts_with(const char *path, const char *start) {
    for (; *start; path++, start++) {
        char a = *path, b = *start;
        if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
        if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
        if (a != b) return 0;
    }
    return 1;
}

int is_system_directory(const char *path) {
    static const char *const names[] = {"/", "/bin", "/root", "/desktop", "/trash"};
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (same_path(path, names[i])) return 1;
    }
    return 0;
}

int same_path(const char *a, const char *b) {
    return strlen(a) == strlen(b) && starts_with(a, b);
}

int is_inside(const char *path, const char *directory) {
    if (strcmp(directory, "/") == 0) return strcmp(path, "/") != 0;
    return starts_with(path, directory) && path[strlen(directory)] == '/';
}

int free_name(const char *directory, const char *name, char *path) {
    const char *dot = strrchr(name, '.');
    size_t length = dot && dot != name ? (size_t)(dot - name) : strlen(name);
    if (path_resolve(directory, name, path) < 0) return ERR_PATH_TOO_LONG;
    for (int number = 2; number < 1000; number++) {
        file_info_t info;
        char        other[PATH_MAX + 16] = "", digits[12];
        int result = file_info(path, &info);
        if (result < 0) return result == ERR_NOT_FOUND ? 0 : result;
        strncat(other, name, length);
        strcat(other, " ");
        itoa(number, digits, 10);
        strcat(other, digits);
        strcat(other, name + length);
        if (path_resolve(directory, other, path) < 0) return ERR_PATH_TOO_LONG;
    }
    return ERR_EXISTS;
}

#define COPY_PIECE  (256 * 1024)

static int (*copy_step)(uint32_t kb) = NULL;

void watch_copying(int (*step)(uint32_t kb)) { copy_step = step; }

/* In pieces, so that files can be larger than the free memory and other programs
 * can use the disk in between */
static int copy_one(const char *from, const char *to) {
    int size = file_size(from), done = 0;
    if (size < 0) return size;
    char *piece = malloc(size < COPY_PIECE ? (size_t)size + 1 : COPY_PIECE);
    if (!piece) return ERR_NO_MEMORY;
    int result = create_file(to);
    if (result < 0) {
        free(piece);
        return result;
    }
    while (result == 0 && done < size) {
        int n = size - done < COPY_PIECE ? size - done : COPY_PIECE;
        result = read_file(from, (uint32_t)done, piece, (size_t)n);
        if (result >= 0) result = result == n ? append_file(to, piece, (size_t)n, (uint32_t)size) : ERR_IO;
        if (result >= 0) result = copy_step && copy_step(((uint32_t)n + 1023) / 1024) ? ERR_STOPPED : 0;
        done += n;
    }
    if (result < 0) delete_file(to);
    free(piece);
    return result;
}

uint32_t size_in_kb(const char *path) {
    file_info_t *entries, info;
    char inside[PATH_MAX];
    uint32_t total = 0;
    if (file_info(path, &info) < 0) return 0;
    if (!info.is_dir) return ((uint32_t)info.size + 1023) / 1024;
    int count = read_directory(path, &entries);
    if (count < 0) return 0;
    for (int i = 0; i < count; i++) {
        if (!entries[i].is_dir) total += ((uint32_t)entries[i].size + 1023) / 1024;
        else if (path_resolve(path, entries[i].name, inside) == 0) total += size_in_kb(inside);
    }
    free(entries);
    return total;
}

int delete_all(const char *path) {
    if (is_directory(path)) {
        file_info_t *entries;
        char inside[PATH_MAX];
        int result = 0, count = read_directory(path, &entries);
        if (count < 0) return count;
        for (int i = 0; i < count && result == 0; i++) {
            result = path_resolve(path, entries[i].name, inside) < 0 ? ERR_PATH_TOO_LONG
                                                                     : delete_all(inside);
        }
        free(entries);
        if (result < 0) return result;
    }
    return delete_file(path);
}

int make_parents(const char *path) {
    char part[PATH_MAX];
    for (int i = 1; path[i]; i++) {
        if (path[i] != '/') continue;
        memcpy(part, path, (size_t)i);
        part[i] = '\0';
        int result = is_directory(part) ? 0 : make_directory(part);
        if (result < 0) return result;
    }
    return 0;
}

static int copy_directory(const char *from, const char *to) {
    file_info_t *entries;
    int count = read_directory(from, &entries);
    if (count < 0) return count;
    int result = make_directory(to);
    if (result < 0) {
        free(entries);
        return result;
    }
    for (int i = 0; i < count && result == 0; i++) {
        char old_path[PATH_MAX], new_path[PATH_MAX];
        if (path_resolve(from, entries[i].name, old_path) < 0 ||
            path_resolve(to, entries[i].name, new_path) < 0) result = ERR_PATH_TOO_LONG;
        else if (entries[i].is_dir) result = copy_directory(old_path, new_path);
        else result = copy_one(old_path, new_path);
    }
    free(entries);
    if (result < 0) delete_all(to);                /* all of it or nothing */
    return result;
}

/* Is `text` somewhere in `name`? */
static int has_text(const char *name, const char *text) {
    for (; *name; name++) {
        if (starts_with(name, text)) return 1;
    }
    return 0;
}

typedef struct {
    const char  *text;
    file_info_t *results;
    int          count, max;
} search_t;

static int search(search_t *s, const char *directory) {
    file_info_t *entries;
    int count = read_directory(directory, &entries);
    if (count < 0) return count;
    int result = 0;
    for (int i = 0; i < count && s->count < s->max && result == 0; i++) {
        char path[PATH_MAX];
        if (path_resolve(directory, entries[i].name, path) < 0) continue;
        if (same_path(path, "/trash")) continue;
        if (has_text(entries[i].name, s->text)) {
            s->results[s->count] = entries[i];
            strcpy(s->results[s->count++].name, path);
        }
        if (entries[i].is_dir) result = search(s, path);
    }
    free(entries);
    return result;
}

int find_files(const char *directory, const char *text, int max, file_info_t **results) {
    search_t s = {text, malloc((size_t)max * sizeof(file_info_t)), 0, max};
    if (!s.results) return ERR_NO_MEMORY;
    int result = search(&s, directory);
    if (result < 0) {
        free(s.results);
        return result;
    }
    *results = s.results;
    return s.count;
}

int copy_file(const char *from, const char *to) {
    if (!is_directory(from)) return copy_one(from, to);
    return is_inside(to, from) ? ERR_INTO_ITSELF : copy_directory(from, to);
}
