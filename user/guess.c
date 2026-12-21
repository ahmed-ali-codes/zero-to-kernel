/* guess — guess a number from 1 to 100 */

#include "lib.h"

static int read_number(void) {
    int number = 0, digits = 0;
    for (;;) {
        int key = read_key();
        if (key < 0) return -1;                /* no keyboard in the background */
        if (key >= '0' && key <= '9' && digits < 3) {
            char c = (char)key;
            write(&c, 1);
            number = number * 10 + (key - '0');
            digits++;
        } else if (key == '\b' && digits > 0) {
            print("\b");
            number /= 10;
            digits--;
        } else if ((key == '\r' || key == '\n') && digits > 0) {
            print("\n");
            return number;
        }
    }
}

int main(void) {
    int secret = (int)(uptime_ms() / 10 % 100) + 1;
    print("I picked a number from 1 to 100.\n");
    for (int tries = 1; ; tries++) {
        print("Your guess: ");
        int guess = read_number();
        if (guess < 0) return 1;
        if (guess == secret) {
            print("Right! Tries: ");
            print_number(tries);
            print("\n");
            return 0;
        }
        print(guess < secret ? "Higher.\n" : "Lower.\n");
    }
}
