/* undo [-desktop] — take back the last change that was made in Files or on the
 * desktop. The desktop starts this for Ctrl+Z. */

#include "history.h"

int main(int argc, char **argv) { return history_program(argc, argv, 0); }
