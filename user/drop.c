/* drop [directory] — move the files that were dragged with the mouse. The desktop
 * starts this when they are dropped there or on an icon. */

#include "dropped.h"

int main(int argc, char **argv) {
    char directory[PATH_MAX], message[2 * PATH_MAX + 80];
    join_arguments(argc, argv, 1, directory);
    if (directory[0] != '/') {
        print("Usage: drop [directory]\nMoves the files that were dragged last.\n");
        return 1;
    }
    int result = move_dropped(directory, message);
    if (result < 0) notice(message);
    return result < 0;
}
