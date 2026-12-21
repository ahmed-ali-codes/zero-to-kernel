/* volume [0-100] — show or set the volume */

#include "lib.h"

int main(int argc, char **argv) {
    int percent = -1;
    if (argc > 1) {
        percent = to_number(argv[1]);
        if (argc > 2 || argv[1][0] < '0' || argv[1][0] > '9' || percent > 100) {
            print("Usage: volume [0-100]\n");
            return 1;
        }
    }
    int result = volume(percent);
    if (result < 0) {
        printf("volume: %s.\n", error_text(result));
        return 1;
    }
    printf("Volume: %d%%\n", result);
    return 0;
}
