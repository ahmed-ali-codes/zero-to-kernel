/* open [path] — open a file, program or directory like a double click in Files.
 * The desktop starts this for its icons; the path has to start with '/'. */

#include "open_path.h"

int main(int argc, char **argv) {
    char name[PATH_MAX], path[PATH_MAX];
    join_arguments(argc, argv, 1, name);
    if (!name[0]) {
        print("Usage: open [path]\n");
        return 1;
    }
    int result = path_resolve("/", name, path) < 0 ? ERR_PATH_TOO_LONG : open_path(path);
    if (result < 0) {
        printf("open: %s: %s.\n", name, error_text(result));
        notice(error_text(result));
        return 1;
    }
    return 0;
}
