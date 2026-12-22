/* user/dropped.c — see dropped.h */

#include "dropped.h"
#include "history.h"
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

int transfer_start(transfer_t *t, char *paths, const char *directory, transfer_how_t how) {
    int most = 1;
    memset(t, 0, sizeof(*t));
    strcpy(t->directory, directory);
    for (const char *p = paths; *p; p++) most += *p == PATH_SEPARATOR;
    t->paths = t->rest = paths;
    t->how   = is_trash(directory) ? MOVE : how;
    t->names = malloc((size_t)most * PATH_MAX);
    if (t->names) {
        history_start();
        return 0;
    }
    transfer_end(t);
    return ERR_NO_MEMORY;
}

/* "a.txt: moved to /root" */
static void describe(const transfer_t *t, char *text) {
    if (t->done > 1) {
        itoa(t->done, text, 10);
        strcat(text, " items");
    } else {
        strcpy(text, t->done ? t->names : "Files");
    }
    if (is_trash(t->directory)) {
        strcat(text, ": moved to the trash");
        return;
    }
    strcat(text, t->how == MOVE ? ": moved to " : ": copied to ");
    strcat(text, t->directory);
}

static void finish_history(const transfer_t *t) {
    char label[sizeof(t->message)];
    describe(t, label);
    history_finish(label);
}

void transfer_end(transfer_t *t) {
    if (t->names) finish_history(t);               /* if it was not at the end yet */
    free(t->paths);
    free(t->names);
    t->paths = t->rest = t->names = NULL;
}

/* Put the current file at `to`, where nothing is */
static int put(const transfer_t *t, const char *to) {
    int result = t->how == MOVE ? move_file(t->path, to) : copy_file(t->path, to);
    if (result == 0 && t->how == MOVE) history_moved(t->path, to);
    else if (result == 0) history_made(to);
    return result;
}

/* The same if something is there. A copy is made first, under another name, so
 * that nothing is lost if there is no room for it. */
static int put_instead(const transfer_t *t, const char *name, const char *to) {
    char copy[PATH_MAX];
    int  result;
    if (t->how == MOVE) {
        result = trash_put(to);
        return result < 0 ? result : put(t, to);
    }
    result = free_name(t->directory, name, copy);
    if (result == 0) result = copy_file(t->path, copy);
    if (result < 0) return result;
    result = trash_put(to);
    if (result < 0) {
        delete_all(copy);
        return result;
    }
    result = move_file(copy, to);
    if (result == 0) history_made(to);
    return result;
}

#define ASK 2

/* Returns 1, 0 if there is nothing to do, ASK, or an error */
static int transfer_one(transfer_t *t, char *new_name) {
    char parent[PATH_MAX], to[PATH_MAX];
    file_info_t info;
    const char *name = path_split(t->path, parent), *directory = t->directory;
    int here = same_path(parent, directory), result = 0;

    strcpy(new_name, name);
    if (file_info(t->path, &info) < 0) return 0;   /* moved together with its directory */
    t->found++;
    if (same_path(t->path, directory)) return 0;
    if (t->how == MOVE && here) return 0;
    if (is_trash(directory)) {
        if (is_in_trash(t->path)) return 0;
        result = trash_put(t->path);
        return result < 0 ? result : 1;
    }
    if (is_inside(directory, t->path)) return ERR_INTO_ITSELF;

    if (t->how == COPY_NUMBERED || (t->how == COPY_ASK && here)) {
        result = free_name(directory, name, to);
        if (result == 0) result = put(t, to);
    } else if (path_resolve(directory, name, to) < 0) {
        result = ERR_PATH_TOO_LONG;
    } else if (file_info(to, &info) < 0) {
        result = put(t, to);
    } else if (is_system_directory(to) || is_inside(t->path, to)) {
        result = ERR_EXISTS;                       /* this one cannot be replaced */
    } else if (!t->replace && !t->replace_all) {
        return ASK;
    } else {
        result = put_instead(t, name, to);
        if (result == 0) t->replaced++;
    }
    if (result < 0) return result;
    strcpy(new_name, path_split(to, parent));
    return 1;
}

int transfer_percent(const transfer_t *t) {
    if (t->copied_kb >= t->total_kb) return 100;
    return t->total_kb < 1000000 ? (int)(t->copied_kb * 100 / t->total_kb)
                                 : (int)(t->copied_kb / (t->total_kb / 100));
}

static transfer_t *running;

static int copied_piece(uint32_t kb) {
    running->copied_kb += kb;
    return running->progress ? running->progress() : 0;
}

/* next_path() changes the list, so give it a copy */
static void count_total(transfer_t *t) {
    char path[PATH_MAX], *list = malloc(strlen(t->paths) + 1), *rest = list;
    if (!list) return;
    strcpy(list, t->paths);
    while (next_path(&rest, path)) t->total_kb += size_in_kb(path);
    free(list);
}

static int run(transfer_t *t) {
    char name[PATH_MAX] = "";
    while (t->again || next_path(&t->rest, t->path)) {
        t->again = 0;
        if (t->how == MOVE && is_system_directory(t->path)) {
            t->result = ERR_FAILED;
            strcpy(t->message, t->path);
            strcat(t->message, ": MiniOS needs this folder");
            break;
        }
        int result = transfer_one(t, name);
        if (result == ASK) return 1;
        t->replace = 0;
        if (result < 0) {
            t->result = result;
            if (result == ERR_STOPPED) break;
            strcpy(t->message, name);
            strcat(t->message, ": ");
            strcat(t->message, error_text(result));
            break;
        }
        if (result == 0) continue;
        t->done++;
        t->from_trash |= t->how == MOVE && is_in_trash(t->path);
        strcpy(t->names + t->names_size, name);
        t->names_size += PATH_MAX;
    }
    if (t->from_trash) trash_tidy();
    finish_history(t);
    if (t->result == ERR_STOPPED) strcpy(t->message, "Stopped. ");
    if (t->done && (t->result == 0 || t->result == ERR_STOPPED)) {
        describe(t, t->message + strlen(t->message));
        if (t->replaced) strcat(t->message, t->replaced == 1 ? ", old one in the trash" : ", old ones in the trash");
    }
    return 0;
}

int transfer_run(transfer_t *t) {
    if (t->how == MOVE) return run(t);
    if (!t->total_kb && t->rest == t->paths) count_total(t);
    running = t;
    watch_copying(copied_piece);
    set_unsaved(1);                                /* half a copy is of no use */
    int asking = run(t);
    set_unsaved(0);
    watch_copying(NULL);
    return asking;
}

void transfer_answer(transfer_t *t, int key) {
    if (key == 'y' || key == 'Y') t->replace = 1;
    else if (key == 'a' || key == 'A') t->replace_all = 1;
    else if (key != 'n' && key != 'N') t->rest = NULL;
    else if (t->how != MOVE) t->copied_kb += size_in_kb(t->path);
    t->again = t->replace || t->replace_all;
}

int transfer_has(const transfer_t *t, const char *name) {
    for (int i = 0; i < t->names_size; i += PATH_MAX) {
        if (strcmp(t->names + i, name) == 0) return 1;
    }
    return 0;
}
