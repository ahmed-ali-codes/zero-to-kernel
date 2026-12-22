/* user/picture.c — Picture Files */

#include "picture.h"

const char *picture_load(const char *path, image_t *image) {
    char *data;
    int   size = load_file(path, &data);
    image->pixels = NULL;
    if (size < 0) return error_text(size);
    int result = image_read((const uint8_t *)data, (size_t)size, image);
    free(data);
    switch (result) {
        case 0:               return NULL;
        case IMAGE_NO_MEMORY: return "Not enough memory for this picture. It needs a machine with more RAM.";
        case IMAGE_SPECIAL:   return "This variant of the format is not supported.";
        case IMAGE_DAMAGED:   return "This picture is damaged.";
        default:              return "This is not a PNG, JPEG or BMP picture.";
    }
}

int picture_save(const char *path, const uint32_t *pixels, int width, int height) {
    size_t   size;
    uint8_t *data = image_to_bmp(pixels, width, height, &size);
    if (!data) return ERR_NO_MEMORY;
    int result = write_file(path, data, size);
    free(data);
    return result < 0 ? result : 0;
}

int wallpaper_use(const image_t *image, int save) {
    screen_info_t screen;
    int result = get_screen(&screen);
    if (result < 0) return result;
    uint32_t *pixels = image_cover(image, screen.width, screen.height);
    if (!pixels) return ERR_NO_MEMORY;
    result = show_wallpaper(pixels, screen.width, screen.height);
    if (result == 0 && save) result = picture_save(WALLPAPER_FILE, pixels, screen.width, screen.height);
    free(pixels);
    return result;
}

int wallpaper_remove(void) {
    int result = delete_file(WALLPAPER_FILE);
    show_wallpaper(NULL, 0, 0);
    return result == ERR_NOT_FOUND ? 0 : result;
}
