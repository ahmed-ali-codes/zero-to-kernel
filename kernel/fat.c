/* ============================================================================
 * kernel/fat.c — FAT16 Filesystem Backend
 *
 * Purpose : Stores files on the hard disk in the FAT16 format, with long file
 *           names, so other systems can read and write the same disk.
 *
 * Disk layout: boot sector | FAT copies | root directory | data clusters
 *
 * The FAT has one 16-bit value per cluster: the number of the next cluster
 * of the same file, or an end marker. A directory is a list of 32-byte
 * entries; a long name is spread over extra entries placed before the main
 * one.
 *
 * Order of writes: new data and its FAT chain go to disk before the directory
 * entry that points at them, and an old chain is freed last. Losing power in
 * between can waste space but never damages the previous version of a file.
 * ============================================================================ */

#include "../include/ata.h"
#include "../include/filesystem.h"
#include "../include/memory.h"
#include "../include/rtc.h"

#define ENTRY_SIZE           32
#define ENTRIES_PER_SECTOR   (SECTOR_SIZE / ENTRY_SIZE)

/* Offsets inside a directory entry */
#define ENT_ATTR      11
#define ENT_CASE      12
#define ENT_TIME      22
#define ENT_DATE      24
#define ENT_CLUSTER   26
#define ENT_SIZE      28

#define ATTR_VOLUME   0x08
#define ATTR_DIR      0x10
#define ATTR_FILE     0x20
#define ATTR_LFN      0x0F
#define CASE_LOWER_BASE  0x08
#define CASE_LOWER_EXT   0x10

#define NAME_FREE     0xE5      /* deleted entry */
#define NAME_END      0x00      /* no entries after this one */

#define LFN_LAST      0x40
#define LFN_CHARS     13
#define LFN_MAX_PARTS 20

#define CLUSTER_FREE  0x0000
#define CLUSTER_END   0xFFFF
#define CLUSTER_FIRST 2

#define ROOT_DIR      0         /* "cluster" number we use for the root */

static uint32_t sectors_per_cluster, cluster_bytes;
static uint32_t fat_start, fat_sectors, fat_copies;
static uint32_t root_start, root_sectors;
static uint32_t data_start;
static uint32_t cluster_limit;          /* one past the last cluster number */
static uint32_t free_clusters;
static uint32_t next_free;              /* where to start looking */

/* --------------------------------------------------------------------------
 * Little-endian fields
 * -------------------------------------------------------------------------- */
static uint32_t get16(const uint8_t *p) { return p[0] | ((uint32_t)p[1] << 8); }
static uint32_t get32(const uint8_t *p) { return get16(p) | (get16(p + 2) << 16); }
static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, v); put16(p + 2, v >> 16); }

static char upper(char c) { return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c; }
static char lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }

static int same_name(const char *a, const char *b) {
    while (*a && upper(*a) == upper(*b)) { a++; b++; }
    return upper(*a) == upper(*b);
}

/* --------------------------------------------------------------------------
 * The FAT. All of it is kept in memory (at most 128 KB); fat_sync() writes the
 * sectors that have changed.
 * -------------------------------------------------------------------------- */
#define PER_SECTOR   (SECTOR_SIZE / 2)
#define FAT_SECTORS  256                /* the most a FAT16 disk can use */

static uint16_t *fat = 0;
static uint8_t   fat_changed[FAT_SECTORS];

static int fat_sync(void) {
    for (uint32_t i = 0; i < FAT_SECTORS; i++) {
        if (!fat_changed[i]) continue;
        uint32_t end = i;
        while (end < FAT_SECTORS && fat_changed[end]) end++;
        for (uint32_t copy = 0; copy < fat_copies; copy++) {
            if (ata_write(fat_start + copy * fat_sectors + i, end - i,
                          fat + i * PER_SECTOR) < 0) return -1;
        }
        memset(fat_changed + i, 0, end - i);
        i = end;
    }
    return 0;
}

static int valid_cluster(uint32_t c) {
    return c >= CLUSTER_FIRST && c < cluster_limit;
}

static void fat_set(uint32_t cluster, uint32_t value) {
    fat[cluster] = (uint16_t)value;
    fat_changed[cluster / PER_SECTOR] = 1;
}

static int free_chain(uint32_t cluster) {
    while (valid_cluster(cluster)) {
        uint32_t next = fat[cluster];
        if (next == CLUSTER_FREE) break;      /* damaged chain, stop here */
        fat_set(cluster, CLUSTER_FREE);
        free_clusters++;
        if (cluster < next_free) next_free = cluster;
        cluster = next;
    }
    return fat_sync() < 0 ? ERR_IO : FS_OK;
}

/* Allocate `count` linked clusters. Nothing stays allocated on failure. */
static int alloc_chain(uint32_t count, uint32_t *first) {
    uint32_t last = 0;
    *first = 0;
    if (count > free_clusters) return ERR_NO_SPACE;

    for (uint32_t c = next_free; count > 0; c++) {
        if (c >= cluster_limit) {
            free_chain(*first);
            return ERR_NO_SPACE;
        }
        if (fat[c] != CLUSTER_FREE) continue;
        fat_set(c, CLUSTER_END);
        if (last) fat_set(last, c);
        else *first = c;
        last = c;
        next_free = c + 1;
        free_clusters--;
        count--;
    }
    return FS_OK;
}

/* How many clusters, at most `max`, follow each other on the disk from here
 * on? Those can be read or written at once. *cluster becomes the one after. */
static uint32_t take_run(uint32_t *cluster, uint32_t max) {
    uint32_t count = 0, c = *cluster;
    do {
        count++;
        c = fat[c];
    } while (count < max && c == *cluster + count && valid_cluster(c));
    *cluster = c;
    return count;
}

static uint32_t cluster_lba(uint32_t cluster) {
    return data_start + (cluster - CLUSTER_FIRST) * sectors_per_cluster;
}

/* --------------------------------------------------------------------------
 * Directory entries, addressed as (directory, index)
 * -------------------------------------------------------------------------- */
#define CACHE_SECTORS  64
#define NOT_USED       0                /* that is the boot sector */
static uint8_t  cache[CACHE_SECTORS][SECTOR_SIZE] __attribute__((aligned(4)));
static uint32_t cached[CACHE_SECTORS];  /* disk sector in each place */

/* The contents of a directory's sector, or NULL on a disk error. Valid until
 * the next call. */
static uint8_t *dir_sector(uint32_t lba) {
    uint32_t place = lba % CACHE_SECTORS;
    if (cached[place] != lba) {
        cached[place] = NOT_USED;
        if (ata_read(lba, 1, cache[place]) < 0) return 0;
        cached[place] = lba;
    }
    return cache[place];
}

/* These sectors now hold something else */
static void forget_sectors(uint32_t lba, uint32_t count) {
    for (uint32_t i = 0; i < CACHE_SECTORS; i++) {
        if (cached[i] >= lba && cached[i] - lba < count) cached[i] = NOT_USED;
    }
}

/* Find the sector that holds an entry. Returns 0, or 1 past the end. */
static int entry_sector(uint32_t dir, uint32_t index, uint32_t *lba) {
    uint32_t sector = index / ENTRIES_PER_SECTOR;
    if (dir == ROOT_DIR) {
        *lba = root_start + sector;
        return sector < root_sectors ? 0 : 1;
    }
    for (uint32_t n = sector / sectors_per_cluster; n > 0; n--) {
        dir = fat[dir];
        if (!valid_cluster(dir)) return 1;
    }
    *lba = cluster_lba(dir) + sector % sectors_per_cluster;
    return 0;
}

static int read_entry(uint32_t dir, uint32_t index, uint8_t *raw) {
    uint32_t lba;
    int result = entry_sector(dir, index, &lba);
    if (result != 0) return result;
    const uint8_t *sector = dir_sector(lba);
    if (!sector) return -1;
    memcpy(raw, sector + index % ENTRIES_PER_SECTOR * ENTRY_SIZE, ENTRY_SIZE);
    return 0;
}

static int write_entry(uint32_t dir, uint32_t index, const uint8_t *raw) {
    uint32_t lba;
    if (entry_sector(dir, index, &lba) != 0) return -1;
    uint8_t *sector = dir_sector(lba);
    if (!sector) return -1;
    memcpy(sector + index % ENTRIES_PER_SECTOR * ENTRY_SIZE, raw, ENTRY_SIZE);
    if (ata_write(lba, 1, sector) < 0) {
        forget_sectors(lba, 1);
        return -1;
    }
    return 0;
}

/* A file or directory found on disk */
typedef struct {
    char     name[LFN_MAX_PARTS * LFN_CHARS + 1];
    uint8_t  raw[ENTRY_SIZE];
    uint32_t dir;       /* directory it is in */
    uint32_t first;     /* index of its first entry (long name included) */
    uint32_t index;     /* index of its main entry */
} found_t;

static uint32_t start_cluster(const found_t *f) { return get16(f->raw + ENT_CLUSTER); }
static int is_dir(const found_t *f) { return (f->raw[ENT_ATTR] & ATTR_DIR) != 0; }

/* Positions of the 13 characters inside a long-name entry */
static const uint8_t lfn_offsets[LFN_CHARS] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};

static uint8_t short_name_checksum(const uint8_t *name) {
    uint8_t sum = 0;
    for (int i = 0; i < 11; i++) sum = (uint8_t)(((sum & 1) << 7) + (sum >> 1) + name[i]);
    return sum;
}

static void short_name_to_text(const uint8_t *raw, char *out) {
    int n = 0;
    for (int i = 0; i < 8 && raw[i] != ' '; i++) {
        out[n++] = (raw[ENT_CASE] & CASE_LOWER_BASE) ? lower((char)raw[i]) : (char)raw[i];
    }
    if (raw[8] != ' ') out[n++] = '.';
    for (int i = 8; i < 11 && raw[i] != ' '; i++) {
        out[n++] = (raw[ENT_CASE] & CASE_LOWER_EXT) ? lower((char)raw[i]) : (char)raw[i];
    }
    out[n] = '\0';
}

/* Read the next file or directory at or after *index.
 * Returns 0 if one was found, 1 at the end, -1 on a disk error. */
static int next_file(uint32_t dir, uint32_t *index, found_t *f) {
    int     parts_left = -1;          /* -1 = no valid long name collected */
    uint8_t checksum = 0;

    for (;; (*index)++) {
        int result = read_entry(dir, *index, f->raw);
        if (result != 0) return result;
        const uint8_t *raw = f->raw;
        if (raw[0] == NAME_END) return 1;
        if (raw[0] == NAME_FREE) {
            parts_left = -1;
            continue;
        }
        if ((raw[ENT_ATTR] & ATTR_LFN) == ATTR_LFN) {
            int part = raw[0] & 0x3F;
            if (raw[0] & LFN_LAST) {
                memset(f->name, 0, sizeof(f->name));
                f->first   = *index;
                parts_left = part;
                checksum   = raw[13];
            }
            if (part < 1 || part > LFN_MAX_PARTS || part != parts_left || raw[13] != checksum) {
                parts_left = -1;
                continue;
            }
            for (int i = 0; i < LFN_CHARS; i++) {
                uint32_t c = get16(raw + lfn_offsets[i]);
                if (c == 0) break;
                f->name[(part - 1) * LFN_CHARS + i] = c < 128 ? (char)c : '?';
            }
            parts_left--;
            continue;
        }
        if (raw[ENT_ATTR] & ATTR_VOLUME) {
            parts_left = -1;
            continue;
        }
        if (parts_left != 0 || short_name_checksum(raw) != checksum) {
            f->first = *index;
            short_name_to_text(raw, f->name);
        }
        f->dir   = dir;
        f->index = (*index)++;
        return 0;
    }
}

static int find_in_dir(uint32_t dir, const char *name, found_t *f) {
    uint32_t index = 0;
    int result;
    while ((result = next_file(dir, &index, f)) == 0) {
        if (same_name(f->name, name)) return FS_OK;
    }
    return result < 0 ? ERR_IO : ERR_NOT_FOUND;
}

/* Find the directory cluster for a path */
static int find(const char *path, found_t *f);

static int find_dir(const char *path, uint32_t *dir) {
    found_t f;
    *dir = ROOT_DIR;
    if (strcmp(path, "/") == 0) return FS_OK;
    int result = find(path, &f);
    if (result != FS_OK) return result;
    if (!is_dir(&f)) return ERR_NOT_FOUND;
    *dir = start_cluster(&f);
    return valid_cluster(*dir) ? FS_OK : ERR_IO;
}

static int find(const char *path, found_t *f) {
    uint32_t dir = ROOT_DIR;
    char part[PATH_MAX];
    for (;;) {
        path++;                                   /* skip the '/' */
        size_t n = 0;
        while (path[n] && path[n] != '/') n++;
        memcpy(part, path, n);
        part[n] = '\0';
        path += n;

        int result = find_in_dir(dir, part, f);
        if (result != FS_OK || !*path) return result;
        if (!is_dir(f)) return ERR_NOT_FOUND;
        dir = start_cluster(f);
        if (!valid_cluster(dir)) return ERR_IO;
    }
}

/* --------------------------------------------------------------------------
 * Creating entries
 * -------------------------------------------------------------------------- */
static void set_time(uint8_t *raw) {
    rtc_time_t t;
    if (rtc_read(&t) < 0) return;
    put16(raw + ENT_TIME, ((uint32_t)t.hour << 11) | ((uint32_t)t.minute << 5) | (t.second / 2));
    put16(raw + ENT_DATE, ((uint32_t)(t.year - 1980) << 9) | ((uint32_t)t.month << 5) | t.day);
}

static int allowed_name(const char *name) {
    size_t len = strlen(name);
    if (len == 0 || name[len - 1] == '.' || name[len - 1] == ' ') return 0;
    for (; *name; name++) {
        if (*name < 32 || *name == 127 || strchr("\\:*?\"<>|", *name)) return 0;
    }
    return 1;
}

/* Is this 8.3 name in use? Returns 1, 0 or -1 on a disk error. */
static int short_name_used(uint32_t dir, const uint8_t *short_name) {
    uint8_t raw[ENTRY_SIZE];
    for (uint32_t i = 0; ; i++) {
        int result = read_entry(dir, i, raw);
        if (result < 0) return -1;
        if (result > 0 || raw[0] == NAME_END) return 0;
        if (raw[0] != NAME_FREE && !(raw[ENT_ATTR] & ATTR_VOLUME) &&
            memcmp(raw, short_name, 11) == 0) return 1;
    }
}

static char short_char(char c) {
    c = upper(c);
    if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-') return c;
    return '_';
}

/* Every file also needs an old-style name such as "MYNOTE~1.TXT" */
static int make_short_name(uint32_t dir, const char *name, uint8_t *out) {
    char base[8];
    int  base_len = 0;
    const char *dot = strrchr(name, '.');
    if (dot == name) dot = 0;

    memset(out, ' ', 11);
    for (const char *p = name; *p && p != dot && base_len < 8; p++) {
        if (*p != ' ' && *p != '.') base[base_len++] = short_char(*p);
    }
    if (base_len == 0) base[base_len++] = '_';
    for (int i = 0; dot && i < 3 && dot[1 + i]; i++) out[8 + i] = (uint8_t)short_char(dot[1 + i]);

    for (int n = 1; n <= 99999; n++) {
        char tail[8] = "~";
        itoa(n, tail + 1, 10);
        int tail_len = (int)strlen(tail);
        int keep = base_len < 8 - tail_len ? base_len : 8 - tail_len;
        memset(out, ' ', 8);
        memcpy(out, base, (size_t)keep);
        memcpy(out + keep, tail, (size_t)tail_len);
        int used = short_name_used(dir, out);
        if (used <= 0) return used < 0 ? ERR_IO : FS_OK;
    }
    return ERR_NO_SPACE;
}

static uint32_t long_name_parts(const char *name) {
    return (strlen(name) + LFN_CHARS - 1) / LFN_CHARS;
}

static int clear_cluster(uint32_t cluster) {
    uint8_t zero[SECTOR_SIZE];
    memset(zero, 0, sizeof(zero));
    for (uint32_t s = 0; s < sectors_per_cluster; s++) {
        uint32_t lba = cluster_lba(cluster) + s;
        forget_sectors(lba, 1);
        if (ata_write(lba, 1, zero) < 0) return -1;
    }
    return 0;
}

/* Add an empty cluster to the end of a directory */
static int grow_dir(uint32_t dir) {
    uint32_t added;
    if (dir == ROOT_DIR) return ERR_NO_SPACE;      /* the root has a fixed size */
    int result = alloc_chain(1, &added);
    if (result != FS_OK) return result;
    if (clear_cluster(added) < 0) {
        free_chain(added);
        return ERR_IO;
    }
    while (valid_cluster(fat[dir])) dir = fat[dir];
    fat_set(dir, added);
    return fat_sync() < 0 ? ERR_IO : FS_OK;
}

/* Find `count` free entries in a row, growing the directory if needed */
static int find_free_entries(uint32_t dir, uint32_t count, uint32_t *first) {
    uint8_t raw[ENTRY_SIZE];
    uint32_t run = 0;
    for (uint32_t i = 0; run < count; ) {
        int result = read_entry(dir, i, raw);
        if (result < 0) return ERR_IO;
        if (result > 0) {
            result = grow_dir(dir);
            if (result != FS_OK) return result;
            continue;                             /* read the same index again */
        }
        run = (raw[0] == NAME_FREE || raw[0] == NAME_END) ? run + 1 : 0;
        i++;
        *first = i - run;
    }
    return FS_OK;
}

/* A new entry needs its short name and a place in the directory. Fills in the
 * first 11 bytes of `raw`. */
static int prepare_entry(uint32_t dir, const char *name, uint8_t *raw, uint32_t *first) {
    if (!allowed_name(name)) return ERR_BAD_NAME;
    int result = make_short_name(dir, name, raw);
    if (result != FS_OK) return result;
    return find_free_entries(dir, long_name_parts(name) + 1, first);
}

/* Write the long name, last part first, then the main entry */
static int write_new_entry(uint32_t dir, const char *name, const uint8_t *main_entry,
                           uint32_t first) {
    uint8_t  checksum = short_name_checksum(main_entry);
    uint32_t len = strlen(name), parts = long_name_parts(name);
    for (uint32_t i = 0; i < parts; i++) {
        uint8_t  raw[ENTRY_SIZE];
        uint32_t part = parts - i;
        memset(raw, 0, sizeof(raw));
        raw[0]        = (uint8_t)(part | (i == 0 ? LFN_LAST : 0));
        raw[ENT_ATTR] = ATTR_LFN;
        raw[13]       = checksum;
        for (uint32_t k = 0; k < LFN_CHARS; k++) {
            uint32_t at = (part - 1) * LFN_CHARS + k;
            put16(raw + lfn_offsets[k], at < len ? (uint8_t)name[at] : at == len ? 0 : 0xFFFF);
        }
        if (write_entry(dir, first + i, raw) < 0) return ERR_IO;
    }
    return write_entry(dir, first + parts, main_entry) < 0 ? ERR_IO : FS_OK;
}

static int fat_create(const char *path, int directory) {
    char     parent[PATH_MAX];
    uint8_t  main_entry[ENTRY_SIZE];
    uint32_t dir, first, cluster = 0;

    const char *name = path_split(path, parent);
    int result = find_dir(parent, &dir);
    if (result != FS_OK) return result;

    memset(main_entry, 0, sizeof(main_entry));
    main_entry[ENT_ATTR] = directory ? ATTR_DIR : ATTR_FILE;
    set_time(main_entry);
    result = prepare_entry(dir, name, main_entry, &first);
    if (result != FS_OK) return result;

    if (directory) {
        /* A new directory starts with "." (itself) and ".." (its parent) */
        uint8_t dot[ENTRY_SIZE];
        result = alloc_chain(1, &cluster);
        if (result != FS_OK) return result;
        put16(main_entry + ENT_CLUSTER, cluster);
        memcpy(dot, main_entry, ENTRY_SIZE);
        memcpy(dot, ".          ", 11);
        int failed = clear_cluster(cluster) < 0 || write_entry(cluster, 0, dot) < 0;
        memcpy(dot, "..         ", 11);
        put16(dot + ENT_CLUSTER, dir);            /* 0 means the root */
        if (failed || write_entry(cluster, 1, dot) < 0 || fat_sync() < 0) {
            free_chain(cluster);
            return ERR_IO;
        }
    }

    result = write_new_entry(dir, name, main_entry, first);
    if (result != FS_OK) return result;
    return ata_flush() < 0 ? ERR_IO : FS_OK;
}

/* --------------------------------------------------------------------------
 * The other backend operations
 * -------------------------------------------------------------------------- */
static void fill_info(const found_t *f, file_info_t *info) {
    strncpy(info->name, f->name, sizeof(info->name) - 1);
    info->name[sizeof(info->name) - 1] = '\0';
    info->is_dir = is_dir(f);
    info->size   = info->is_dir ? 0 : (int)get32(f->raw + ENT_SIZE);
}

static int fat_stat(const char *path, file_info_t *info) {
    found_t f;
    int result = find(path, &f);
    if (result == FS_OK) fill_info(&f, info);
    return result;
}

static int fat_read(const char *path, uint32_t offset, void *buf, uint32_t len) {
    found_t f;
    uint8_t *out = buf;
    int result = find(path, &f);
    if (result != FS_OK) return result;

    uint32_t size = get32(f.raw + ENT_SIZE);
    if (offset >= size) return 0;
    if (len > size - offset) len = size - offset;

    uint32_t cluster = start_cluster(&f);
    for (; offset >= cluster_bytes; offset -= cluster_bytes) {
        if (!valid_cluster(cluster)) return ERR_IO;
        cluster = fat[cluster];
    }
    for (uint32_t left = len; left > 0; ) {
        if (!valid_cluster(cluster)) return ERR_IO;
        uint32_t lba  = cluster_lba(cluster) + offset / SECTOR_SIZE;
        uint32_t room = take_run(&cluster, (offset + left + cluster_bytes - 1) / cluster_bytes) *
                        cluster_bytes - offset;
        uint32_t within = offset % SECTOR_SIZE;
        offset = 0;
        if (room > left) room = left;
        left -= room;

        /* Whole sectors go straight to the caller, the parts before and after
         * them through a temporary buffer */
        while (room > 0) {
            uint32_t n = room / SECTOR_SIZE * SECTOR_SIZE;
            if (within == 0 && n > 0) {
                if (ata_read(lba, n / SECTOR_SIZE, out) < 0) return ERR_IO;
            } else {
                uint8_t sector[SECTOR_SIZE];
                if (ata_read(lba, 1, sector) < 0) return ERR_IO;
                n = SECTOR_SIZE - within < room ? SECTOR_SIZE - within : room;
                memcpy(out, sector + within, n);
            }
            lba   += (within + n) / SECTOR_SIZE;
            within = 0;
            out   += n;
            room  -= n;
        }
    }
    return (int)len;
}

static int write_chain(uint32_t cluster, const uint8_t *data, uint32_t len) {
    while (len > 0) {
        uint32_t lba   = cluster_lba(cluster);
        uint32_t count = take_run(&cluster, (len + cluster_bytes - 1) / cluster_bytes);
        uint32_t n     = len < count * cluster_bytes ? len : count * cluster_bytes;
        uint32_t whole = n / SECTOR_SIZE;
        forget_sectors(lba, count * sectors_per_cluster);
        if (whole && ata_write(lba, whole, data) < 0) return -1;
        if (n % SECTOR_SIZE) {
            uint8_t sector[SECTOR_SIZE];
            memset(sector, 0, sizeof(sector));
            memcpy(sector, data + whole * SECTOR_SIZE, n % SECTOR_SIZE);
            if (ata_write(lba + whole, 1, sector) < 0) return -1;
        }
        data += n;
        len  -= n;
    }
    return 0;
}

static uint32_t clusters_for(uint32_t bytes) {
    return bytes / cluster_bytes + (bytes % cluster_bytes != 0);
}

static int fat_write(const char *path, const void *data, uint32_t len) {
    found_t  f;
    uint32_t chain = 0;
    int result = find(path, &f);
    if (result != FS_OK) return result;

    if (len > 0) {
        result = alloc_chain(clusters_for(len), &chain);
        if (result != FS_OK) return result;
        if (write_chain(chain, data, len) < 0 || fat_sync() < 0) {
            free_chain(chain);
            return ERR_IO;
        }
    }
    uint32_t old = start_cluster(&f);
    put16(f.raw + ENT_CLUSTER, chain);
    put32(f.raw + ENT_SIZE, len);
    set_time(f.raw);
    if (write_entry(f.dir, f.index, f.raw) < 0) return ERR_IO;
    result = free_chain(old);
    if (ata_flush() < 0) return ERR_IO;
    return result;
}

/* Fill the rest of the last cluster, where `used` bytes are. Returns 0 or -1. */
static int fill_cluster(uint32_t cluster, uint32_t used, const void *data, uint32_t len) {
    uint8_t *all = kmalloc(cluster_bytes);
    if (!all) return -1;
    memset(all, 0, cluster_bytes);
    int result = ata_read(cluster_lba(cluster), (used + SECTOR_SIZE - 1) / SECTOR_SIZE, all);
    memcpy(all + used, data, len);
    if (result == 0) result = write_chain(cluster, all, used + len);
    kfree(all);
    return result;
}

static int fat_append(const char *path, const void *data, uint32_t len, uint32_t expected) {
    found_t  f;
    uint32_t chain = 0;
    int result = find(path, &f);
    if (result != FS_OK) return result;

    uint32_t size = get32(f.raw + ENT_SIZE), last = start_cluster(&f);
    uint32_t used = size % cluster_bytes, first = used ? cluster_bytes - used : 0;
    if (first > len) first = len;
    if (clusters_for(expected) - clusters_for(size) > free_clusters) return ERR_NO_SPACE;
    for (uint32_t i = 1; i < clusters_for(size); i++) {
        if (!valid_cluster(last)) return ERR_IO;
        last = fat[last];
    }
    if (size > 0 && !valid_cluster(last)) return ERR_IO;

    /* Until the size in the directory changes, nobody sees any of this */
    if (first > 0 && fill_cluster(last, used, data, first) < 0) return ERR_IO;
    if (len > first) {
        result = alloc_chain(clusters_for(len - first), &chain);
        if (result != FS_OK) return result;
        if (write_chain(chain, (const uint8_t *)data + first, len - first) < 0) {
            free_chain(chain);
            return ERR_IO;
        }
        if (size > 0) fat_set(last, chain);
        else put16(f.raw + ENT_CLUSTER, chain);
        if (fat_sync() < 0) return ERR_IO;
    }
    put32(f.raw + ENT_SIZE, size + len);
    set_time(f.raw);
    if (write_entry(f.dir, f.index, f.raw) < 0) return ERR_IO;
    if (size + len >= expected && ata_flush() < 0) return ERR_IO;
    return FS_OK;
}

static int is_dot_entry(const found_t *f) {
    return strcmp(f->name, ".") == 0 || strcmp(f->name, "..") == 0;
}

static int free_entries(uint32_t dir, uint32_t first, uint32_t last) {
    for (uint32_t i = first; i <= last; i++) {
        uint8_t raw[ENTRY_SIZE];
        if (read_entry(dir, i, raw) != 0) return ERR_IO;
        raw[0] = NAME_FREE;
        if (write_entry(dir, i, raw) < 0) return ERR_IO;
    }
    return FS_OK;
}

static int fat_remove(const char *path) {
    found_t f, child;
    int result = find(path, &f);
    if (result != FS_OK) return result;

    if (is_dir(&f)) {
        uint32_t index = 0;
        if (!valid_cluster(start_cluster(&f))) return ERR_IO;
        while ((result = next_file(start_cluster(&f), &index, &child)) == 0) {
            if (!is_dot_entry(&child)) return ERR_NOT_EMPTY;
        }
        if (result < 0) return ERR_IO;
    }
    if (free_entries(f.dir, f.first, f.index) != FS_OK) return ERR_IO;
    result = free_chain(start_cluster(&f));
    if (ata_flush() < 0) return ERR_IO;
    return result;
}

/* Would everything in this directory still have a path that is short enough,
 * if its own path had this length? */
static int check_paths(uint32_t dir, size_t length) {
    struct { uint32_t dir, index; size_t length; } levels[PATH_MAX / 2];
    int depth = 0;
    levels[0].dir    = dir;
    levels[0].index  = 0;
    levels[0].length = length;
    while (depth >= 0) {
        found_t f;
        int result = next_file(levels[depth].dir, &levels[depth].index, &f);
        if (result < 0) return ERR_IO;
        if (result > 0) {
            depth--;
            continue;
        }
        if (is_dot_entry(&f)) continue;
        length = levels[depth].length + 1 + strlen(f.name);
        if (length >= PATH_MAX) return ERR_PATH_TOO_LONG;
        if (!is_dir(&f)) continue;
        if (!valid_cluster(start_cluster(&f))) return ERR_IO;
        if (++depth == PATH_MAX / 2) return ERR_PATH_TOO_LONG;
        levels[depth].dir    = start_cluster(&f);
        levels[depth].index  = 0;
        levels[depth].length = length;
    }
    return FS_OK;
}

/* The ".." entry of a directory leads to its parent */
static int set_parent(uint32_t dir, uint32_t parent) {
    uint8_t raw[ENTRY_SIZE];
    if (read_entry(dir, 1, raw) != 0 || memcmp(raw, "..         ", 11) != 0) return ERR_IO;
    put16(raw + ENT_CLUSTER, parent);             /* 0 means the root */
    return write_entry(dir, 1, raw) < 0 ? ERR_IO : FS_OK;
}

/* The contents stay where they are; only the entry moves. The new one is
 * written first, so that losing power never loses the file. */
static int fat_move(const char *from, const char *to) {
    char     parent[PATH_MAX];
    uint8_t  entry[ENTRY_SIZE];
    uint32_t dir, first;
    found_t  f;

    const char *name = path_split(to, parent);
    int result = find(from, &f);
    if (result == FS_OK) result = find_dir(parent, &dir);
    if (result == FS_OK && is_dir(&f)) {
        if (!valid_cluster(start_cluster(&f))) return ERR_IO;
        if (strlen(to) > strlen(from)) result = check_paths(start_cluster(&f), strlen(to));
    }
    if (result != FS_OK) return result;

    memcpy(entry, f.raw, ENTRY_SIZE);
    entry[ENT_CASE] = 0;
    result = prepare_entry(dir, name, entry, &first);
    if (result != FS_OK) return result;
    result = write_new_entry(dir, name, entry, first);
    if (result == FS_OK && is_dir(&f) && dir != f.dir) result = set_parent(start_cluster(&f), dir);
    if (result != FS_OK) {
        free_entries(dir, first, first + long_name_parts(name));
        return result;
    }
    result = free_entries(f.dir, f.first, f.index);
    return ata_flush() < 0 ? ERR_IO : result;
}

static int fat_list(const char *path, fs_visit_t visit, void *ctx) {
    found_t  f;
    uint32_t dir, index = 0;
    int result = find_dir(path, &dir);
    if (result != FS_OK) return result;
    while ((result = next_file(dir, &index, &f)) == 0) {
        if (is_dot_entry(&f)) continue;
        file_info_t info;
        fill_info(&f, &info);
        visit(&info, ctx);
    }
    return result < 0 ? ERR_IO : FS_OK;
}

static void fat_space(uint32_t *total_kb, uint32_t *free_kb) {
    *total_kb = (cluster_limit - CLUSTER_FIRST) * sectors_per_cluster / 2;
    *free_kb  = free_clusters * sectors_per_cluster / 2;
}

const fs_backend_t fat_backend = {
    "Disk (FAT16)",
    fat_stat, fat_create, fat_read, fat_write, fat_append, fat_remove, fat_move,
    fat_list, fat_space
};

/* --------------------------------------------------------------------------
 * Mounting
 * -------------------------------------------------------------------------- */
int fat_mount(void) {
    uint8_t boot[SECTOR_SIZE];
    if (ata_read(0, 1, boot) < 0) return -1;
    if (boot[510] != 0x55 || boot[511] != 0xAA) return -1;

    uint32_t reserved     = get16(boot + 14);
    uint32_t root_entries = get16(boot + 17);
    uint32_t total        = get16(boot + 19);
    if (total == 0) total = get32(boot + 32);
    sectors_per_cluster = boot[13];
    fat_copies          = boot[16];
    fat_sectors         = get16(boot + 22);

    if (get16(boot + 11) != SECTOR_SIZE || reserved == 0 || root_entries == 0 ||
        sectors_per_cluster == 0 || (sectors_per_cluster & (sectors_per_cluster - 1)) ||
        fat_copies == 0 || fat_sectors == 0 || total > ata_sectors()) return -1;

    cluster_bytes = sectors_per_cluster * SECTOR_SIZE;
    fat_start     = reserved;
    root_start    = fat_start + fat_copies * fat_sectors;
    root_sectors  = (root_entries + ENTRIES_PER_SECTOR - 1) / ENTRIES_PER_SECTOR;
    data_start    = root_start + root_sectors;
    if (data_start >= total) return -1;

    /* The number of clusters is what decides between FAT12, FAT16 and FAT32 */
    uint32_t clusters = (total - data_start) / sectors_per_cluster;
    if (clusters < 4085 || clusters >= 65525) return -1;
    cluster_limit = clusters + CLUSTER_FIRST;
    if (cluster_limit > fat_sectors * (SECTOR_SIZE / 2)) return -1;

    uint32_t used = (cluster_limit + PER_SECTOR - 1) / PER_SECTOR;
    fat = kmalloc(used * SECTOR_SIZE);
    if (!fat) return -1;
    if (ata_read(fat_start, used, fat) < 0) {
        kfree(fat);
        return -1;
    }

    free_clusters = 0;
    next_free     = cluster_limit;
    for (uint32_t c = CLUSTER_FIRST; c < cluster_limit; c++) {
        if (fat[c] != CLUSTER_FREE) continue;
        if (free_clusters++ == 0) next_free = c;
    }
    return 0;
}
