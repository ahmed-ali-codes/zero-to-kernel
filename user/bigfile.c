/* bigfile [file] [KB] — write a file of that size, read it back, compare */

#include "lib.h"

int main(int argc, char **argv) {
    if (argc < 3) {
        print("Usage: bigfile [file] [KB]\n");
        return 1;
    }
    uint32_t  size  = (uint32_t)to_number(argv[2]) * 1024;
    uint32_t *data  = more_memory(size);
    uint32_t *check = more_memory(size);
    if (!data || !check) {
        print("Not enough memory.\n");
        return 1;
    }
    for (uint32_t i = 0; i < size / 4; i++) data[i] = i * 2654435761u;

    uint32_t start = uptime_ms();
    if (write_file(argv[1], data, size) != (int)size) return 1;
    uint32_t written = uptime_ms();
    if (read_file(argv[1], 0, check, size) != (int)size) return 1;
    uint32_t end = uptime_ms();
    for (uint32_t i = 0; i < size / 4; i++) {
        if (check[i] != data[i]) {
            print("The file came back different!\n");
            return 1;
        }
    }
    printf("Wrote and checked %u KB. Writing took %u ms, reading %u ms.\n", size / 1024,
           written - start, end - written);
    return 0;
}
