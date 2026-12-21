/* ============================================================================
 * user/image.h — Reading Picture Files
 *
 * Purpose : Turns PNG, JPEG and BMP files into pixels. Large pictures are made
 *           smaller while they are read, so they need little memory.
 *
 * Uses nothing of MiniOS but malloc() and free().
 * ============================================================================ */

#ifndef IMAGE_H
#define IMAGE_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t *pixels;            /* 0xRRGGBB, row by row; free() them */
    int       width, height;     /* of `pixels` */
    int       full_width, full_height;     /* of the picture in the file */
} image_t;

#define IMAGE_DAMAGED    (-1)
#define IMAGE_UNKNOWN    (-2)    /* another kind of file */
#define IMAGE_SPECIAL    (-3)    /* a rare variant that is not supported */
#define IMAGE_NO_MEMORY  (-4)

/* Read the picture in `data`. Returns 0 or an error. */
int image_read(const uint8_t *data, size_t size, image_t *image);

/* Turn it clockwise by 90 degrees. Returns 0 or an error. */
int image_rotate(image_t *image);

#endif /* IMAGE_H */
