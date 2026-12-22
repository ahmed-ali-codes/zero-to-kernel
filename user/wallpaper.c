/* wallpaper [file]  — show a picture behind the windows
 * wallpaper off     — go back to the desktop colours
 *
 * Without anything, it shows the picture that was used last. The desktop
 * starts it like that. */

#include "picture.h"

int main(int argc, char **argv) {
    /* File names may contain spaces: put the arguments together again */
    char path[PATH_MAX] = "";
    for (int i = 1; i < argc; i++) {
        if (strlen(path) + strlen(argv[i]) + 2 > sizeof(path)) break;
        if (i > 1) strcat(path, " ");
        strcat(path, argv[i]);
    }

    int result;
    if (strcmp(path, "off") == 0) {
        result = wallpaper_remove();
    } else {
        image_t image;
        const char *problem = picture_load(path[0] ? path : WALLPAPER_FILE, &image);
        if (problem) {
            printf("wallpaper: %s\n", problem);
            return 1;
        }
        result = wallpaper_use(&image, path[0] != '\0');
    }
    if (result < 0) {
        printf("wallpaper: %s.\n", error_text(result));
        return 1;
    }
    return 0;
}
