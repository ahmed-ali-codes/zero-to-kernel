/* user/open_path.c — Open any file with the right program */

#include "open_path.h"
#include "window.h"

/* These open their own window; the others need a terminal */
static int has_window(const char *name) {
    static const char *const names[] = {"files", "notepad", "clock", "snake",
                                        "settings", "pictures", "paint",
                                        "calculator"};
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (strcmp(name, names[i]) == 0) return 1;
    }
    return 0;
}

int open_path(const char *path) {
    char parent[PATH_MAX], start[4], command[PATH_MAX + 12];
    const char *name = path_split(path, parent), *program = "notepad";
    file_info_t info;
    int result = strcmp(path, "/") == 0 ? 0 : file_info(path, &info);
    if (result < 0) return result;

    if (is_directory(path)) {
        program = "files";
    } else if (read_file(path, 0, start, 4) == 4 && memcmp(start, "\x7F" "ELF", 4) == 0) {
        return has_window(name) ? start_program(path, name) : open_terminal(path);
    } else if (has_ending(name, ".wav")) {
        strcpy(command, "play ");
        strcat(command, path);
        return open_terminal(command);
    } else if (is_picture(name)) {
        program = "pictures";
    }
    char program_path[PATH_MAX] = "/bin/";
    strcat(program_path, program);
    strcpy(command, program);
    strcat(command, " ");
    strcat(command, path);
    return start_program(program_path, command);
}
