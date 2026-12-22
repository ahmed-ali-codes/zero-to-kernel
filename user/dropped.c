/* user/dropped.c — see dropped.h */

#include "dropped.h"
#include "trash.h"

int next_path(char **list, char *path) {
    while (*list && **list) {
        char  *start = *list, *end = strchr(start, PATH_SEPARATOR);
        *list = end ? end + 1 : NULL;
        if (end) *end = '\0';
        if (start[0] == '/' && start[1] && path_resolve("/", start, path) == 0) return 1;
    }
    return 0;
}

/* Returns 1, 0 if there is nothing to do, or an error */
static int move_one(const char *from, const char *directory) {
    char parent[PATH_MAX], to[PATH_MAX];
    const char *name = path_split(from, parent);
    if (same_path(from, directory) || same_path(parent, directory)) return 0;
    int result = is_trash(directory) ? is_in_trash(from) ? 0 : trash_put(from)
               : path_resolve(directory, name, to) < 0   ? ERR_PATH_TOO_LONG
                                                         : move_file(from, to);
    return result < 0 ? result : 1;
}

int move_dropped(const char *directory, char *message) {
    char *paths, *rest, path[PATH_MAX], parent[PATH_MAX], last[PATH_MAX] = "";
    int   moved = 0, result = 0, from_trash = 0;
    message[0] = '\0';
    int length = dropped_paths(&paths);
    if (length < 0) {
        strcpy(message, error_text(length));
        return length;
    }
    for (rest = paths; result >= 0 && next_path(&rest, path); ) {
        if (is_system_directory(path)) {
            result = ERR_FAILED;
            strcpy(message, path);
            strcat(message, ": MiniOS needs this folder");
            break;
        }
        result = move_one(path, directory);
        /* In results of a search, it can have moved together with its directory */
        if (result == ERR_NOT_FOUND) result = 0;
        if (result < 0) {
            strcpy(message, path_split(path, parent));
            strcat(message, ": ");
            strcat(message, error_text(result));
        }
        if (result <= 0) continue;
        moved++;
        from_trash |= is_in_trash(path);
        strcpy(last, path_split(path, parent));
    }
    free(paths);
    if (from_trash) trash_tidy();
    if (result < 0) return result;
    if (moved == 0) return 0;
    if (moved > 1) {
        itoa(moved, last, 10);
        strcat(last, " items");
    }
    strcpy(message, last);
    strcat(message, is_trash(directory) ? ": moved to the trash" : ": moved to ");
    if (!is_trash(directory)) strcat(message, directory);
    return moved;
}
