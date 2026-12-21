/* ============================================================================
 * include/syscall.h — System Calls
 *
 * Purpose : What programs can ask the kernel to do. Shared by the kernel and
 *           the programs in user/.
 *
 * A program puts the call number in EAX and up to four arguments in EBX, ECX,
 * EDX and ESI, then runs "int 0x80". The result comes back in EAX; negative
 * means the call failed. Paths are relative to the directory the program was
 * started in.
 * ============================================================================ */

#ifndef SYSCALL_H
#define SYSCALL_H

#define SYS_EXIT        0   /* (code)                       does not return    */
#define SYS_WRITE       1   /* (text, length)               print on screen    */
#define SYS_READ_KEY    2   /* ()                           wait for a key; -1
                                                            in the background  */
#define SYS_SLEEP       3   /* (milliseconds)                                  */
#define SYS_UPTIME      4   /* ()                           milliseconds       */
#define SYS_ID          5   /* ()                           own task id        */
#define SYS_FILE_SIZE   6   /* (path)                       bytes              */
#define SYS_READ_FILE   7   /* (path, offset, buffer, size) bytes read         */
#define SYS_WRITE_FILE  8   /* (path, data, size)           replaces the file  */
#define SYS_GROW        9   /* (bytes)                      more memory: start
                                                            address, or 0      */

#define SYSCALL_VECTOR  0x80

#endif /* SYSCALL_H */
