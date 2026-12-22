/* ============================================================================
 * kernel/program.c — Program Loader
 *
 * Purpose : Reads an ELF executable from disk, copies its parts to the
 *           addresses it asks for in a new address space, and starts it.
 *           The file is not trusted: every field is checked before use.
 * ============================================================================ */

#include "../include/program.h"
#include "../include/filesystem.h"
#include "../include/memory.h"
#include "../include/paging.h"
#include "../include/pmm.h"
#include "../include/terminal.h"
#include "../include/task.h"

typedef struct __attribute__((packed)) {
    uint8_t  magic[4];        /* 0x7F "ELF" */
    uint8_t  bits;            /* 1 = 32-bit */
    uint8_t  byte_order;      /* 1 = little-endian */
    uint8_t  ident[10];
    uint16_t type;            /* 2 = executable */
    uint16_t machine;         /* 3 = x86 */
    uint32_t version;
    uint32_t entry;
    uint32_t segments_offset;
    uint32_t sections_offset;
    uint32_t flags;
    uint16_t header_size;
    uint16_t segment_entry_size;
    uint16_t segment_count;
} elf_header_t;

typedef struct __attribute__((packed)) {
    uint32_t type;            /* 1 = load this segment */
    uint32_t offset;          /* in the file */
    uint32_t address;         /* in memory */
    uint32_t physical;
    uint32_t file_size;
    uint32_t memory_size;     /* the part beyond file_size is zero */
    uint32_t flags;
    uint32_t align;
} elf_segment_t;

#define SEGMENT_LOAD       1
#define SEGMENT_WRITABLE   2

#define USER_STACK_SIZE    (64 * 1024)
#define PROGRAM_LIMIT      (USER_END - 0x1000000u)  /* leave room for heap, stack */
#define ARGS_MAX           16
#define LINE_MAX           256

/* Load all segments. Returns 0 or an error. */
static int load_segments(uint32_t *space, const uint8_t *file, uint32_t size,
                         uint32_t *entry, uint32_t *end) {
    const elf_header_t *h = (const elf_header_t *)file;
    if (size < sizeof(*h) || memcmp(h->magic, "\x7F" "ELF", 4) != 0) return ERR_NOT_PROGRAM;
    if (h->bits != 1 || h->byte_order != 1 || h->type != 2 || h->machine != 3 ||
        h->segment_entry_size != sizeof(elf_segment_t)) return ERR_OTHER_SYSTEM;
    if (h->segments_offset > size ||
        h->segment_count > (size - h->segments_offset) / sizeof(elf_segment_t)) return ERR_DAMAGED;

    const elf_segment_t *s = (const elf_segment_t *)(file + h->segments_offset);
    *entry = h->entry;
    *end   = USER_START;
    for (int i = 0; i < h->segment_count; i++, s++) {
        if (s->type != SEGMENT_LOAD || s->memory_size == 0) continue;
        if (s->file_size > s->memory_size || s->offset > size ||
            s->file_size > size - s->offset) return ERR_DAMAGED;
        if (s->address < USER_START || s->address >= PROGRAM_LIMIT ||
            s->memory_size > PROGRAM_LIMIT - s->address) return ERR_OTHER_SYSTEM;

        uint32_t segment_end = s->address + s->memory_size;
        for (uint32_t page = s->address & ~(PAGE_SIZE - 1); page < segment_end; page += PAGE_SIZE) {
            if (paging_map(space, page, s->flags & SEGMENT_WRITABLE) < 0) return ERR_NO_MEMORY;
        }
        paging_copy_to(space, s->address, file + s->offset, s->file_size);
        if (segment_end > *end) *end = segment_end;
    }
    *end = (*end + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    return 0;
}

/* Create the stack, with the arguments at the top:
 *   argc | pointer to argv | ... | argv[0], argv[1], ..., NULL | strings
 * Returns 0 on success, -1 if there is no memory left. */
static int build_stack(uint32_t *space, const char *line, uint32_t *stack) {
    char     text[LINE_MAX];
    uint32_t argv[ARGS_MAX + 1];
    uint32_t argc = 0;

    for (uint32_t page = USER_END - USER_STACK_SIZE; page < USER_END; page += PAGE_SIZE) {
        if (paging_map(space, page, 1) < 0) return -1;
    }

    strncpy(text, line, LINE_MAX - 1);
    text[LINE_MAX - 1] = '\0';
    uint32_t strings = USER_END - LINE_MAX;
    for (char *p = text; *p && argc < ARGS_MAX; ) {
        while (*p == ' ') *p++ = '\0';
        if (!*p) break;
        argv[argc++] = strings + (uint32_t)(p - text);
        while (*p && *p != ' ') p++;
    }
    for (int i = 0; i < LINE_MAX; i++) {
        if (text[i] == ' ') text[i] = '\0';
    }
    argv[argc] = 0;
    paging_copy_to(space, strings, text, LINE_MAX);

    uint32_t argv_at = strings - sizeof(argv);
    paging_copy_to(space, argv_at, argv, sizeof(argv));

    uint32_t start[2] = {argc, argv_at};
    *stack = (argv_at - sizeof(start)) & ~15u;     /* the compiler expects this */
    paging_copy_to(space, *stack, start, sizeof(start));
    return 0;
}

static int start(const char *name, const void *file, uint32_t size, const char *line,
                 const char *cwd, terminal_t *terminal) {
    uint32_t entry, end, stack;
    uint32_t *space = paging_create();
    if (!space) return ERR_NO_MEMORY;

    int result = load_segments(space, file, size, &entry, &end);
    if (result == 0 && build_stack(space, line, &stack) < 0) result = ERR_NO_MEMORY;
    if (result == 0) {
        result = task_create(name, cwd, terminal, space, entry, stack, end);
        if (result < 0) result = ERR_TOO_MANY;
    }
    if (result < 0) paging_destroy(space);
    return result;
}

/* --------------------------------------------------------------------------
 * Built-in programs: copies of all programs that are part of the kernel file,
 * so MiniOS also works without a disk. The table is made by the Makefile.
 * -------------------------------------------------------------------------- */
typedef struct {
    const char *name;               /* NULL ends the table */
    const void *data;
    uint32_t    size;
} builtin_t;

extern const builtin_t builtin_programs[];

static const builtin_t *find_builtin(const char *name) {
    for (const builtin_t *b = builtin_programs; b->name; b++) {
        if (strcmp(b->name, name) == 0) return b;
    }
    return 0;
}

int program_start(const char *path, const char *line, const char *cwd, terminal_t *terminal) {
    char  parent[PATH_MAX];
    void *file;
    const char *name = path_split(path, parent);
    int size = fs_load(path, &file);
    if (size >= 0) {
        int id = start(name, file, (uint32_t)size, line, cwd, terminal);
        kfree(file);
        return id;
    }
    const builtin_t *b = strcmp(parent, "/bin") == 0 ? find_builtin(name) : 0;
    return b ? start(name, b->data, b->size, line, cwd, terminal) : size;
}

int program_start_shell(terminal_t *terminal, const char *command) {
    char line[LINE_MAX] = "shell ";
    strncat(line, command, sizeof(line) - strlen(line) - 1);

    const builtin_t *b = find_builtin("shell");
    int id = start("shell", b->data, b->size, line, "/root", terminal);
    if (id > 0) {
        terminal->shell = terminal->foreground = id;
        task_give_to_kernel(id);
    }
    return id;
}

int program_start_builtin(const char *line) {
    char name[TASK_NAME_MAX] = "";
    const char *space = strchr(line, ' ');
    strncpy(name, line, space && space - line < TASK_NAME_MAX ? (size_t)(space - line)
                                                              : TASK_NAME_MAX - 1);
    const builtin_t *b = find_builtin(name);
    return b ? start(name, b->data, b->size, line, "/root", 0) : ERR_NOT_FOUND;
}

void program_copy_builtins(void) {
    char path[PATH_MAX];
    fs_create("/bin", 1);
    for (const builtin_t *b = builtin_programs; b->name; b++) {
        path_resolve("/bin", b->name, path);
        if (fs_create(path, 0) == 0) fs_write(path, b->data, b->size);
    }
}
