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

static void finish(const char *label, int kind) {
    size_t length = strlen(label) + 1;
    char  *text = recording && used ? malloc(length + used) : NULL;
    if (text) {
        memcpy(text, label, length - 1);
        text[length - 1] = '\n';
        memcpy(text + length, steps, used);
        remember_change(text, length + used, kind);
        free(text);
    }
    recording = 0;
    used = 0;
}

void history_finish(const char *label) { finish(label, CHANGE_NEW); }

/* Returns 1, 0 if it is not there any more, or an error. What this does is recorded
 * as well: that is the way back. */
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
        if (result == 0) history_moved(other, step + 1);
    }
    return result < 0 ? result : 1;
}

static int go_back(char *message, int redo) {
    char *text, name[PATH_MAX] = "", parent[PATH_MAX];
    int length = last_change(&text, redo), done = 0, error = 0;
    if (length < 0) {
        strcpy(message, length != ERR_NOT_FOUND ? "Not possible"
                                                : redo ? "Nothing to redo" : "Nothing to undo");
        return length;
    }
    history_start();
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
    char *end = strchr(text, '\n');              /* only the label is left */
    if (end) *end = '\0';
    finish(text, redo ? CHANGE_REDONE : CHANGE_UNDONE);
    if (error) {
        strcpy(message, redo ? "Not redone: " : "Not undone: ");
        strcat(message, name);
        strcat(message, ": ");
        strcat(message, error_text(error));
    } else if (!done) {
        strcpy(message, "Not possible: the files are gone");
        error = ERR_NOT_FOUND;
    } else {
        strcpy(message, redo ? "Redone: " : "Undone: ");
        strncat(message, text, HISTORY_MESSAGE - 9);
    }
    free(text);
    return error;
}

int history_undo(char *message) { return go_back(message, 0); }
int history_redo(char *message) { return go_back(message, 1); }

int history_program(int argc, char **argv, int redo) {
    char message[HISTORY_MESSAGE];
    int  result = go_back(message, redo);
    if (argc > 1 && strcmp(argv[1], "-desktop") == 0) notice(message);
    else printf("%s\n", message);
    return result < 0;
}
