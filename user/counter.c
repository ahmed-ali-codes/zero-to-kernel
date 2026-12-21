/* counter [n] — count to n, twice a second. Try: counter 5 & */

#include "lib.h"

int main(int argc, char **argv) {
    int last = argc > 1 ? to_number(argv[1]) : 10;
    for (int i = 1; i <= last; i++) {
        print("counter ");
        print_number(i);
        print("\n");
        sleep_ms(500);
    }
    return 0;
}
