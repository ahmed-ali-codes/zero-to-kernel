/* screenshot — save a picture of the screen on the desktop
 *
 * The desktop starts this for the Print Screen key. */

#include "picture.h"

#define DIRECTORY "/desktop"

static int take(char *path) {
    screen_info_t screen;
    int result = get_screen(&screen);
    if (result < 0) return result;
    uint32_t *pixels = malloc((size_t)(screen.width * screen.height) * sizeof(uint32_t));
    if (!pixels) return ERR_NO_MEMORY;
    result = copy_screen(pixels, screen.width, screen.height);
    if (result < 0) return result;

    /* Another one could take the same name at this moment */
    do {
        result = free_name(DIRECTORY, "screenshot.bmp", path);
        if (result == 0) result = create_file(path);
        else break;
    } while (result == ERR_EXISTS);
    if (result < 0) return result;
    result = picture_save(path, pixels, screen.width, screen.height);
    if (result < 0) delete_file(path);
    return result;
}

int main(void) {
    char path[PATH_MAX], text[PATH_MAX + 16] = "";
    int  result = take(path);
    if (result < 0) {
        printf("screenshot: %s.\n", error_text(result));
        strcat(text, "No picture: ");
        strcat(text, error_text(result));
        notice(text);
        return 1;
    }
    strcat(text, "Saved as ");
    strcat(text, path);
    notice(text);
    return 0;
}
