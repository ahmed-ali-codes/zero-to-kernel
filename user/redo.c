/* redo [-desktop] — do again what was undone last. The desktop starts this for
 * Ctrl+Y. */

#include "history.h"

int main(int argc, char **argv) { return history_program(argc, argv, 1); }
