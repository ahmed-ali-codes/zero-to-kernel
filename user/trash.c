/* user/trash.c — see trash.h
 *
 * Each line of .places is the name in the trash, followed directly by the old
 * path. A name has no '/', so the path starts at the first one. */

#include "trash.h"

#define PLACES  TRASH "/" TRASH_PLACES

int is_in_trash(const char *path) { return is_inside(path, TRASH); }
int is_trash(const char *path)    { return same_path(path, TRASH); }

/* The line that starts at `line`: returns the next one, or NULL at the end.
 * `name` and `path` hold PATH_MAX bytes and are empty if it makes no sense. */
static const char *read_line_at(const char *line, char *name, char *path) {
    const char *end = strchr(line, '\n'), *slash = strchr(line, '/');
    name[0] = path[0] = '\0';
    if (!end) return NULL;
    if (slash && slash < end && slash - line < PATH_MAX && end - slash < PATH_MAX) {
        memcpy(name, line, (size_t)(slash - line));
        name[slash - line] = '\0';
        memcpy(path, slash, (size_t)(end - slash));
        path[end - slash] = '\0';
    }
    return end + 1;
}

/* Is there an entry with this name? */
static int has_entry(const file_info_t *entries, int count, const char *name) {
    for (int i = 0; i < count; i++) {
        if (strcmp(entries[i].name, name) == 0) return 1;
    }
    return 0;
}

/* Write .places again. If `new_name` is given, add it, in place of an older line
 * for the same name. Otherwise, leave out the lines for things that are gone. */
static int save_places(const char *new_name, const char *new_path) {
    char *old = NULL, *text = NULL, name[PATH_MAX], path[PATH_MAX];
    file_info_t *entries = NULL;
    int size = load_file(PLACES, &old), count = 0, result = 0;
    if (size < 0 && size != ERR_NOT_FOUND) return size;
    if (size < 0) size = 0;
    if (!new_name) count = read_directory(TRASH, &entries);
    if (count < 0) result = count;
    if (result == 0 && !(text = malloc((size_t)size + 2 * PATH_MAX))) result = ERR_NO_MEMORY;

    if (result == 0) {
        char *end = text;
        for (const char *line = old; line; ) {
            line = read_line_at(line, name, path);
            if (!name[0]) continue;
            if (new_name ? strcmp(name, new_name) == 0 : !has_entry(entries, count, name)) continue;
            end += strlen(strcpy(end, name));
            end += strlen(strcpy(end, path));
            *end++ = '\n';
        }
        if (new_name) {
            end += strlen(strcpy(end, new_name));
            end += strlen(strcpy(end, new_path));
            *end++ = '\n';
        }
        result = write_file(PLACES, text, (size_t)(end - text));
    }
    if (count > 0) free(entries);
    free(text);
    free(old);
    return result < 0 ? result : 0;
}

int trash_tidy(void) { return is_directory(TRASH) ? save_places(NULL, NULL) : 0; }

int trash_put(const char *path) {
    char parent[PATH_MAX], to[PATH_MAX];
    int result = is_directory(TRASH) ? 0 : make_directory(TRASH);
    /* The list has to be there first, or something else could get its name */
    if (result == 0 && file_size(PLACES) == ERR_NOT_FOUND) result = create_file(PLACES);
    if (result == 0) result = free_name(TRASH, path_split(path, parent), to);
    /* First the note, so that nothing is ever in the trash without one */
    if (result == 0) result = save_places(to + strlen(TRASH) + 1, path);
    return result == 0 ? move_file(path, to) : result;
}

int trash_origin(const char *name, char *path) {
    char *text, other[PATH_MAX];
    int result = load_file(PLACES, &text), found = 0;
    if (result < 0) return result;
    for (const char *line = text; line && !found; ) {
        line  = read_line_at(line, other, path);
        found = other[0] && strcmp(other, name) == 0;
    }
    free(text);
    return found ? 0 : ERR_NOT_FOUND;
}

static int make_parents(const char *path) {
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

int trash_restore(const char *name, char *path) {
    char from[PATH_MAX], origin[PATH_MAX], parent[PATH_MAX];
    if (path_resolve(TRASH, name, from) < 0) return ERR_PATH_TOO_LONG;
    if (trash_origin(name, origin) < 0 && path_resolve("/root", name, origin) < 0) {
        return ERR_PATH_TOO_LONG;
    }
    int result = make_parents(origin);
    if (result < 0) return result;
    const char *old_name = path_split(origin, parent);
    result = free_name(parent, old_name, path);
    return result == 0 ? move_file(from, path) : result;
}

int trash_empty(void) {
    return is_directory(TRASH) ? delete_all(TRASH) : 0;
}
