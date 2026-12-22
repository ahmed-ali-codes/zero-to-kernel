/* ============================================================================
 * user/picture.h — Picture Files
 *
 * What the programs that show, draw or use pictures have in common.
 * ============================================================================ */

#ifndef PICTURE_H
#define PICTURE_H

#include "lib.h"
#include "image.h"

/* Where the picture behind the windows is kept, already in the right size */
#define WALLPAPER_FILE "/wallpaper.bmp"

/* Read a picture file. Returns NULL, or what went wrong as a sentence. */
const char *picture_load(const char *path, image_t *image);

/* Write a BMP file. Returns 0 or an error. */
int picture_save(const char *path, const uint32_t *pixels, int width, int height);

/* Show the picture behind the windows, as large as the screen, and keep it
 * for the next start if `save`. Returns 0 or an error. */
int wallpaper_use(const image_t *image, int save);

/* Go back to the desktop colours. Returns 0 or an error. */
int wallpaper_remove(void);

#endif /* PICTURE_H */
