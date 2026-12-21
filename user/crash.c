/* crash [null|kernel|code|port|divide|fpu|stack|call|window] — break a rule on purpose
 *
 * Each of these must end this program only, never the system. "call" passes
 * bad addresses to the kernel, which has to refuse them. "window" does the
 * same with a window, and crashes while it is open. */

#include "window.h"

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
    if (strcmp(how, "window") == 0) {
        window_t w, more;
        event_t *kernel = (event_t *)KERNEL_ADDRESS;
        int result = window_open(&w, "Crash", 300, 200);
        if (result < 0) {
            printf("crash: %s.\n", error_text(result));
            return 1;
        }
        draw_centered(&w.surface, w.surface.clip, "About to crash", 0xFF8080);
        window_show(&w);

        int refused = window_open(&more, "Huge", 100000, 100000) < 0 &&
                      window_open(&more, "Negative", -5, 100) < 0 &&
                      window_open(&more, (char *)kernel, 100, 100) < 0 &&
                      next_event(kernel, 0) < 0;
        window_show_part(&w, rect(-10, -10, 0x7FFFFFFF, 0x7FFFFFFF));
        window_t bad = w;
        bad.surface.pixels = (uint32_t *)KERNEL_ADDRESS;
        window_show(&bad);
        bad = w;
        for (bad.id = -3; bad.id < 40; bad.id++) {
            if (bad.id != w.id) window_close(&bad);      /* not ours */
        }
        while (window_open(&more, "More", 50, 50) == 0) { }
        print(refused ? "The kernel refused all bad windows.\n" : "BAD CALL ACCEPTED\n");
        sleep_ms(300);
        *(volatile int *)zero = 1;
    }
    print("Still running: nothing stopped me.\n");
    return 1;
}
