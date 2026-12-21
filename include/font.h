/* ============================================================================
 * include/font.h — 8x16 Font
 * ============================================================================ */

#ifndef FONT_H
#define FONT_H

#include <stdint.h>

#define FONT_WIDTH   8
#define FONT_HEIGHT  16

/* The 16 pixel rows of a character, leftmost pixel in the highest bit.
 * Characters the font does not have look like a space. */
const uint8_t *font_glyph(char c);

#endif /* FONT_H */
