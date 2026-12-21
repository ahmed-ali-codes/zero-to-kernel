/* ============================================================================
 * include/program.h — Program Loader Interface
 * ============================================================================ */

#ifndef PROGRAM_H
#define PROGRAM_H

/* Load the ELF program at `path` and start it. `line` is the command as
 * typed; it is split at spaces and passed to main() as argc and argv.
 * Returns the task id; prints an error and returns -1 if that fails. */
int program_start(const char *path, const char *line, const char *cwd);

/* Make the system calls available (kernel/syscall.c) */
void syscall_install(void);

#endif /* PROGRAM_H */
