/* user/history.c — see history.h */

#include "history.h"
#include "trash.h"

static int    recording = 0;
static char  *steps = NULL;
static size_t used = 0, room = 0;

void history_start(void) {
    recording = 1;
    used = 0;
}

static void add_step(char kind, const char *path, const char *other) {
    if (!recording) return;
    size_t needed = used + strlen(path) + strlen(other) + 4;
    if (needed > room) {
        char *bigger = malloc(needed * 2);
        if (!bigger) {
            recording = 0;                       /* half a change is worse than none */
            return;
        }
        if (used) memcpy(bigger, steps, used);
        free(steps);
        steps = bigger;
        room  = needed * 2;
    }
    steps[used++] = kind;
    used += strlen(strcpy(steps + used, path));
    if (other[0]) {
        steps[used++] = '\t';
        used += strlen(strcpy(steps + used, other));
    }
    steps[used++] = '\n';
}

void history_moved(const char *from, const char *to) { add_step('M', from, to); }
void history_made(const char *path)                  { add_step('C', path, ""); }

void history_finish(const char *label) {
    size_t length = strlen(label) + 1;
    char  *text = recording && used ? malloc(length + used) : NULL;
    if (text) {
        memcpy(text, label, length - 1);
        text[length - 1] = '\n';
        memcpy(text + length, steps, used);
        remember_change(text, length + used);
        free(text);
    }
    recording = 0;
    used = 0;
}

/* Returns 1, 0 if it is not there any more, or an error */
static int undo_step(char *step) {
    file_info_t info;
    char *other = strchr(step, '\t');
    int result;
    if (step[0] == 'C' || !other) {
        if (file_info(step + 1, &info) < 0) return 0;
        result = trash_put(step + 1);
        return result < 0 ? result : 1;
    }
    *other++ = '\0';
    if (file_info(other, &info) < 0) return 0;
    if (is_in_trash(step + 1)) {
        result = trash_put(other);               /* it has to get into the list there */
    } else {
        result = make_parents(step + 1);
        if (result == 0) result = move_file(other, step + 1);
    }
    return result < 0 ? result : 1;
}

int history_undo(char *message) {
    char *text, name[PATH_MAX] = "", parent[PATH_MAX];
    int length = last_change(&text), done = 0, error = 0;
    if (length < 0) {
        strcpy(message, length == ERR_NOT_FOUND ? "Nothing to undo" : "Undo is not possible");
        return length;
    }
    recording = 0;
    /* From the end, because later steps can depend on earlier ones */
    while (length > 0 && text[length - 1] == '\n') {
        text[--length] = '\0';
        char *step = strrchr(text, '\n');
        if (!step) break;                        /* this is the label */
        int result = undo_step(step + 1);
        if (result > 0) done++;
        if (result < 0 && !error) {
            error = result;
            strcpy(name, path_split(step + 2, parent));
        }
        length = (int)(step + 1 - text);
        *(step + 1) = '\0';
    }
    trash_tidy();
    if (error) {
        strcpy(message, "Not undone: ");
        strcat(message, name);
        strcat(message, ": ");
        strcat(message, error_text(error));
    } else if (!done) {
        strcpy(message, "Cannot undo: the files are gone");
        error = ERR_NOT_FOUND;
    } else {
        strcpy(message, "Undone: ");
        strncpy(message + 8, text, HISTORY_MESSAGE - 9);
        message[HISTORY_MESSAGE - 1] = '\0';
        char *end = strchr(message, '\n');
        if (end) *end = '\0';
    }
    free(text);
    return error;
}
