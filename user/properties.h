/* ============================================================================
 * user/properties.h — Properties of Files and Directories
 *
 * Purpose : Counts what is in them and shows that in a box.
 * ============================================================================ */

#ifndef PROPERTIES_H
#define PROPERTIES_H

#include "window.h"

#define PROPERTIES_WIDTH 590

typedef struct {
    int      items;                     /* how many are looked at */
    char     path[PATH_MAX];            /* of the last one */
    int      is_dir;                    /* is one of them a directory? */
    uint32_t modified;                  /* when the last one was changed */
    uint32_t bytes;                     /* of all files, also further down */
    int      files, directories;        /* without a single directory itself */
    int      counting;                  /* not finished yet */
    int      result;                    /* an error, or 0 */
} properties_t;

void properties_start(properties_t *p, int items);

/* Once for each of the items. `step` is called again and again; if it does not
 * return 0, counting stops with ERR_STOPPED. */
void properties_add(properties_t *p, const char *path, int (*step)(void));

/* A box in the middle of the window */
void properties_draw(const surface_t *s, const properties_t *p);

/* Only the text in it. It is as wide as the box and this high: */
int  properties_height(const properties_t *p);
void properties_text(const surface_t *s, int x, int y, const properties_t *p);

/* Add e.g. "2026-12-22 14:48" */
void add_date(char *text, uint32_t packed_time);

#endif /* PROPERTIES_H */
