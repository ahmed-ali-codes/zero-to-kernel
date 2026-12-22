/* ============================================================================
 * include/program.h — Program Loader Interface
 * ============================================================================ */

#ifndef PROGRAM_H
#define PROGRAM_H

#include "terminal.h"

/* Load the ELF program at `path` and start it. `line` is the command as
 * typed; it is split at spaces and passed to main() as argc and argv.
 * Programs missing from /bin are taken from the copies built into the
 * kernel. Returns the task id or an error (see syscall.h). */
int program_start(const char *path, const char *line, const char *cwd, terminal_t *terminal);

/* Start the shell on a terminal, as a child of task 0. It first runs
 * `command`, unless that is "". Always uses the built-in copy, which fits
 * this kernel. Returns its task id or an error. */
int program_start_shell(terminal_t *terminal, const char *command);

/* Start the built-in copy of a program without a terminal. `line` is its name
 * and maybe arguments. */
int program_start_builtin(const char *line);

/* Put the built-in programs in /bin, for when files are kept in RAM */
void program_copy_builtins(void);

/* Make the system calls available (kernel/syscall.c) */
void syscall_install(void);

#endif /* PROGRAM_H */
