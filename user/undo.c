/* undo [-desktop] — take back the last change that was made in Files or on the
 * desktop. The desktop starts this for Ctrl+Z. */

#include "history.h"

int main(int argc, char **argv) {
    char message[HISTORY_MESSAGE];
    int  result = history_undo(message);
    if (argc > 1 && strcmp(argv[1], "-desktop") == 0) notice(message);
    else printf("%s\n", message);
    return result < 0;
}
