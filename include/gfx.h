/* ============================================================================
 * include/gfx.h — Graphics Screen
 *
 * Purpose : GRUB switches the video card to a graphics mode (asked for in
 *           boot.asm) and tells us where the pixels are. If it could not, the
 *           screen is in text mode and gfx_width() is 0.
 * ============================================================================ */

#ifndef GFX_H
#define GFX_H

#include <stdint.h>
#include "draw.h"

/* Read what GRUB tells about the screen — before anything is printed */
void gfx_init(uint32_t magic, uint32_t mbi_addr);

/* Make the pixels reachable again — right after paging_init() */
void gfx_map(void);

int gfx_width(void);
int gfx_height(void);

/* Show `area` of a surface at the same position on the screen, or with the
 * surface's corner moved to (x, y) */
void gfx_show(const surface_t *from, rect_t area, int x, int y);

#endif /* GFX_H */
