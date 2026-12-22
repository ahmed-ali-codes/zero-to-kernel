/* user/complete.c — see complete.h */

#include "complete.h"

enum { COMMANDS = 1, PROGRAMS = 2, FILES = 4, DIRECTORIES = 8 };

static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

/* How many characters are the same at the start; upper and lower case do not matter */
static int same_start(const char *a, const char *b, int most) {
    int n = 0;
    while (n < most && a[n] && lower(a[n]) == lower(b[n])) n++;
    return n;
}

/* Keep the name if it fits and is new. There is room for it. */
static void consider(completion_t *c, const char *name, int is_dir, const char *typed, int length,
                     int exact) {
    if (exact ? strncmp(typed, name, (size_t)length) != 0
              : same_start(typed, name, length) < length) return;
    int at = c->count;
    for (int i = 0; i < c->count; i++) {
        if (strcmp(c->names[i].name, name) == 0) return;
    }
    for (; at > 0 && strcmp(c->names[at - 1].name, name) > 0; at--) c->names[at] = c->names[at - 1];
    strcpy(c->names[at].name, name);
    c->names[at].is_dir = is_dir;
    c->count++;
}

/* Everything of these `kinds` that starts with the `length` characters at `typed` */
static int find(const char *typed, int length, int kinds, const char *directory,
                const char *commands, completion_t *c) {
    char path[PATH_MAX], part[PATH_MAX] = "";
    file_info_t *entries = NULL;
    int count = 0, room = 0, shown = 0;          /* `shown`: the directory that was typed */

    c->count = 0;
    c->names = NULL;
    if (kinds & (FILES | DIRECTORIES)) {
        for (int i = 0; i < length; i++) {
            if (typed[i] == '/') shown = i + 1;
        }
        if (shown >= PATH_MAX) return 0;
        memcpy(part, typed, (size_t)shown);
        part[shown] = '\0';
        if (path_resolve(directory, part, path) < 0) return 0;
    } else {
        strcpy(path, "/bin");
    }
    if (kinds != COMMANDS) count = read_directory(path, &entries);
    if (count < 0) return count == ERR_NO_MEMORY ? count : 0;      /* no such directory */
    if (kinds & COMMANDS) {
        for (const char *p = commands; *p; p++) room += *p == ' ';
    }
    c->names = malloc((size_t)(count + room + 1) * sizeof(file_info_t));
    if (!c->names) {
        free(entries);
        return ERR_NO_MEMORY;
    }
    /* Upper and lower case only matter if that leaves something */
    for (int exact = 1; exact >= 0 && c->count == 0; exact--) {
        for (const char *p = commands; (kinds & COMMANDS) && *p; ) {
            char name[PATH_MAX];
            int  n = 0;
            for (; *p != ' '; p++) name[n++] = *p;
            name[n] = '\0';
            p++;
            consider(c, name, 0, typed, length, exact);
        }
        for (int i = 0; i < count; i++) {
            if ((kinds & DIRECTORIES) && !entries[i].is_dir) continue;
            /* As with other systems, names with a dot in front have to be asked for */
            if (entries[i].name[0] == '.' && length == shown) continue;
            consider(c, entries[i].name, entries[i].is_dir, typed + shown, length - shown,
                         exact);
        }
    }
    free(entries);

    /* What all of them have in common */
    if (c->count == 0) {
        free(c->names);
        c->names = NULL;
        return 0;
    }
    const char *first = c->names[0].name;
    int common = strlen(first);
    for (int i = 1; i < c->count; i++) common = same_start(first, c->names[i].name, common);
    strcpy(c->text, part);
    strncat(c->text, first, (size_t)common);
    if (c->count == 1) strcat(c->text, c->names[0].is_dir ? "/" : " ");
    return 0;
}

int complete(const char *line, int cursor, const char *directory, const char *commands,
             completion_t *c) {
    int start = 0, end, kinds = FILES;
    while (start < cursor && line[start] == ' ') start++;
    for (end = start; end < cursor && line[end] != ' '; ) end++;
    c->start = start;
    if (end == cursor) {
        int is_path = 0;
        for (int i = start; i < cursor; i++) is_path |= line[i] == '/';
        return find(line + start, cursor - start, is_path ? FILES : COMMANDS | PROGRAMS,
                    directory, commands, c);
    }

    int length = end - start;
    const char *command = line + start;
    if (length == 3 && strncmp(command, "run", 3) == 0) kinds = PROGRAMS;
    if (length == 3 && strncmp(command, "ref", 3) == 0) kinds = COMMANDS;
    if (length == 4 && strncmp(command, "goto", 4) == 0) kinds = DIRECTORIES;
    if (length == 4 && strncmp(command, "deld", 4) == 0) kinds = DIRECTORIES;

    /* Names can have spaces. So try everything after the command first, then
     * without the first word of that, and so on. */
    for (;;) {
        while (end < cursor && line[end] == ' ') end++;
        c->start = end;
        int result = find(line + end, cursor - end, kinds, directory, commands, c);
        if (result < 0 || c->count || end == cursor) return result;
        while (end < cursor && line[end] != ' ') end++;
        if (kinds == PROGRAMS) kinds = FILES;    /* what comes after the program */
        if (end == cursor) {
            c->start = cursor;
            return 0;
        }
    }
}
