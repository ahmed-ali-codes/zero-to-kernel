/* crash [null|kernel|code|port|divide|fpu|stack|call] — break a rule on purpose
 *
 * Each of these must end this program only, never the system. "call" passes
 * bad addresses to the kernel, which has to refuse them. */

#include "lib.h"

#define KERNEL_ADDRESS 0x100000

static int deeper(int levels) {
    volatile int here[256];
    here[0] = levels;
    return levels == 0 ? 0 : deeper(levels - 1) + here[0];
}

int main(int argc, char **argv) {
    const char *how = argc > 1 ? argv[1] : "null";
    volatile int zero = 0;

    if (strcmp(how, "null") == 0)   *(volatile int *)zero = 1;
    if (strcmp(how, "kernel") == 0) zero = *(volatile int *)KERNEL_ADDRESS;
    if (strcmp(how, "code") == 0)   *(volatile char *)main = 0;
    if (strcmp(how, "port") == 0)   __asm__ volatile ("cli");
    if (strcmp(how, "divide") == 0) zero = (argc + 100) / zero;
    if (strcmp(how, "fpu") == 0)    __asm__ volatile ("fld1");
    if (strcmp(how, "stack") == 0)  return deeper(1000000);
    if (strcmp(how, "call") == 0) {
        char *kernel = (char *)KERNEL_ADDRESS;
        int refused = write(kernel, 16) < 0 &&
                      write((char *)0xBFFFFFF0u, 0x100) < 0 &&
                      write("x", 0xFFFFFFFF) < 0 &&
                      read_file("/bin/crash", 0, kernel, 16) < 0 &&
                      read_file("/bin/crash", 0, (char *)main, 16) < 0 &&
                      file_size(kernel) < 0 &&
                      write_file("/x.txt", kernel, 16) < 0 &&
                      more_memory(0x7FFFFFFF) == NULL;
        print(refused ? "The kernel refused all bad calls.\n" : "BAD CALL ACCEPTED\n");
        return !refused;
    }
    print("Still running: nothing stopped me.\n");
    return 1;
}
