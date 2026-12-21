/* ============================================================================
 * lib/path.c — File Paths
 * ============================================================================ */

#include "../include/path.h"
#include "../include/string.h"

int path_resolve(const char *cwd, const char *arg, char *out) {
    size_t len = 0;                 /* `out` holds "" or "/a/b" while building */
    const char *parts[2] = {arg[0] == '/' ? "" : cwd, arg};

    for (int i = 0; i < 2; i++) {
        const char *p = parts[i];
        while (*p) {
            while (*p == '/') p++;
            size_t n = 0;
            while (p[n] && p[n] != '/') n++;
            if (n == 2 && p[0] == '.' && p[1] == '.') {
                while (len > 0 && out[--len] != '/') { }
            } else if (n > 0 && !(n == 1 && p[0] == '.')) {
                if (len + 1 + n >= PATH_MAX) return -1;
                out[len++] = '/';
                memcpy(out + len, p, n);
                len += n;
            }
            p += n;
        }
    }
    if (len == 0) out[len++] = '/';
    out[len] = '\0';
    return 0;
}

const char *path_split(const char *path, char *parent) {
    const char *name = strrchr(path, '/') + 1;
    size_t len = (size_t)(name - path) - 1;
    if (len == 0) len = 1;          /* directly under "/" */
    memcpy(parent, path, len);
    parent[len] = '\0';
    return name;
}
