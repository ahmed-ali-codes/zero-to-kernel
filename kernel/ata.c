/* ============================================================================
 * kernel/ata.c — IDE/ATA Hard Disk Driver
 *
 * Purpose : Reads and writes sectors by polling (PIO mode, 28-bit addresses).
 *           Other tasks can run between two commands.
 *           Uses the first hard disk found; CD-ROM drives are skipped.
 * ============================================================================ */

#include "../include/ata.h"
#include "../include/pic.h"
#include "../include/task.h"

/* Registers, as offsets from the channel's base port */
#define REG_DATA      0
#define REG_COUNT     2
#define REG_LBA_LOW   3
#define REG_LBA_MID   4
#define REG_LBA_HIGH  5
#define REG_DRIVE     6
#define REG_STATUS    7   /* read  */
#define REG_COMMAND   7   /* write */

#define STATUS_ERROR  0x01
#define STATUS_DRQ    0x08   /* ready to move data */
#define STATUS_FAULT  0x20
#define STATUS_BUSY   0x80

#define CMD_READ      0x20
#define CMD_WRITE     0x30
#define CMD_FLUSH     0xE7
#define CMD_IDENTIFY  0xEC

#define CONTROL_NO_IRQ  0x02
#define MAX_PER_COMMAND 128
#define POLL_LIMIT      20000000   /* give up instead of hanging */

static uint16_t base    = 0;       /* 0 = no disk */
static uint16_t control = 0;
static uint8_t  slave   = 0;
static uint32_t sectors = 0;

static inline void insw(uint16_t port, void *buf, uint32_t words) {
    __asm__ volatile ("cld; rep insw" : "+D"(buf), "+c"(words) : "d"(port) : "memory");
}

static inline void outsw(uint16_t port, const void *buf, uint32_t words) {
    __asm__ volatile ("cld; rep outsw" : "+S"(buf), "+c"(words) : "d"(port) : "memory");
}

/* The status is only valid about 400 ns after a command */
static void settle(void) {
    for (int i = 0; i < 4; i++) inb(control);
}

/* Wait until the drive is idle and, if `want_data`, ready to move data */
static int wait_ready(int want_data) {
    settle();
    for (int i = 0; i < POLL_LIMIT; i++) {
        uint8_t s = inb(base + REG_STATUS);
        if (s & STATUS_BUSY) continue;
        if (s & (STATUS_ERROR | STATUS_FAULT)) return -1;
        if (!want_data || (s & STATUS_DRQ)) return 0;
    }
    return -1;
}

static int identify(void) {
    uint16_t info[SECTOR_SIZE / 2];

    outb(base + REG_DRIVE, (uint8_t)(0xA0 | (slave << 4)));
    settle();
    uint8_t status = inb(base + REG_STATUS);
    if (status == 0 || status == 0xFF) return -1;     /* nothing attached */

    outb(control, CONTROL_NO_IRQ);
    outb(base + REG_COUNT, 0);
    outb(base + REG_LBA_LOW, 0);
    outb(base + REG_LBA_MID, 0);
    outb(base + REG_LBA_HIGH, 0);
    outb(base + REG_COMMAND, CMD_IDENTIFY);
    settle();
    if (inb(base + REG_STATUS) == 0) return -1;
    if (wait_ready(1) < 0) return -1;                 /* CD-ROMs fail here */

    insw(base + REG_DATA, info, SECTOR_SIZE / 2);
    sectors = info[60] | ((uint32_t)info[61] << 16);  /* 28-bit capacity */
    return sectors ? 0 : -1;
}

int ata_init(void) {
    static const uint16_t bases[2]    = {0x1F0, 0x170};
    static const uint16_t controls[2] = {0x3F6, 0x376};

    for (int channel = 0; channel < 2; channel++) {
        for (slave = 0; slave < 2; slave++) {
            base    = bases[channel];
            control = controls[channel];
            if (identify() == 0) return 0;
        }
    }
    base    = 0;
    sectors = 0;
    return -1;
}

uint32_t ata_sectors(void) { return sectors; }

static int start(uint32_t lba, uint32_t count, uint8_t command) {
    outb(base + REG_DRIVE, (uint8_t)(0xE0 | (slave << 4) | (lba >> 24)));
    if (wait_ready(0) < 0) return -1;
    outb(base + REG_COUNT, (uint8_t)count);
    outb(base + REG_LBA_LOW, (uint8_t)lba);
    outb(base + REG_LBA_MID, (uint8_t)(lba >> 8));
    outb(base + REG_LBA_HIGH, (uint8_t)(lba >> 16));
    outb(base + REG_COMMAND, command);
    return 0;
}

static int in_range(uint32_t lba, uint32_t count) {
    return base && lba < sectors && count <= sectors - lba;
}

int ata_read(uint32_t lba, uint32_t count, void *buf) {
    uint8_t *p = buf;
    if (!in_range(lba, count)) return -1;
    while (count > 0) {
        task_breathe();
        uint32_t n = count < MAX_PER_COMMAND ? count : MAX_PER_COMMAND;
        if (start(lba, n, CMD_READ) < 0) return -1;
        for (uint32_t i = 0; i < n; i++, p += SECTOR_SIZE) {
            if (wait_ready(1) < 0) return -1;
            insw(base + REG_DATA, p, SECTOR_SIZE / 2);
        }
        lba   += n;
        count -= n;
    }
    return 0;
}

int ata_write(uint32_t lba, uint32_t count, const void *buf) {
    const uint8_t *p = buf;
    if (!in_range(lba, count)) return -1;
    while (count > 0) {
        task_breathe();
        uint32_t n = count < MAX_PER_COMMAND ? count : MAX_PER_COMMAND;
        if (start(lba, n, CMD_WRITE) < 0) return -1;
        for (uint32_t i = 0; i < n; i++, p += SECTOR_SIZE) {
            if (wait_ready(1) < 0) return -1;
            outsw(base + REG_DATA, p, SECTOR_SIZE / 2);
        }
        if (wait_ready(0) < 0) return -1;
        lba   += n;
        count -= n;
    }
    return 0;
}

int ata_flush(void) {
    if (!base) return -1;
    outb(base + REG_COMMAND, CMD_FLUSH);
    return wait_ready(0);
}
