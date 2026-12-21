/* spin — never ends and never gives up the CPU. The rest of the system has to
 * keep working anyway. Stop it with Ctrl+C or kill. */

#include "lib.h"

int main(void) {
    print("Spinning. Ctrl+C or kill stops me.\n");
    for (;;) { }
}
