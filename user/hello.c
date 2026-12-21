/* hello [name...] — the smallest useful example of a program */

#include "lib.h"

int main(int argc, char **argv) {
    print("Hello");
    for (int i = 1; i < argc; i++) {
        print(" ");
        print(argv[i]);
    }
    print(" from program ");
    print_number(my_id());
    print("!\n");
    return 0;
}
