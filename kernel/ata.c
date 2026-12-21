/* ============================================================================
 * kernel/ata.c — IDE/ATA Hard Disk Driver
 *
 * Purpose : Reads and writes sectors (28-bit addresses). The disk controller
 *           moves the data itself (DMA) and sends an interrupt when it is
 *           done; other tasks run in the meantime. If that is not possible,
 *           the CPU moves the data (PIO).
 *           Uses the first hard disk found; CD-ROM drives are skipped.
 * ============================================================================ */

#include "../include/ata.h"
#include "../include/idt.h"
#include "../include/paging.h"
#include "../include/pci.h"
#include "../include/pic.h"
#include "../include/pmm.h"
#include "../include/task.h"
#include "../include/timer.h"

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
#define CMD_READ_DMA  0xC8
#define CMD_WRITE_DMA 0xCA
#define CMD_FLUSH     0xE7
#define CMD_IDENTIFY  0xEC

#define CONTROL_NO_IRQ  0x02
#define CONTROL_RESET   0x04
#define MAX_PER_COMMAND 256        /* sectors */
#define POLL_LIMIT      20000000   /* give up instead of hanging */
#define WAIT_TICKS      (30 * TIMER_HZ)
#define CHECK_TICKS     (TIMER_HZ / 5)

/* The DMA controller: a class of PCI device, and its ports */
#define PCI_STORAGE     0x01
#define PCI_IDE         0x01
#define DMA_COMMAND     0
#define DMA_STATUS      2
#define DMA_TABLE       4
#define DMA_CHANNEL     8          /* ports of the second channel are after this */
#define DMA_START       0x01
#define DMA_TO_MEMORY   0x08
#define DMA_ERROR       0x02
#define DMA_FINISHED    0x04
#define MAX_DMA_ERRORS  3          /* then do without it */
#define DMA_SUPPORTED   0x0100     /* in word 49 of what the disk says about itself */

static uint16_t base    = 0;       /* 0 = no disk */
static uint16_t control = 0;
static uint8_t  slave   = 0;
static uint32_t sectors = 0;
static uint16_t dma     = 0;       /* first port of the DMA controller, 0 = none */
static int      disk_can_dma = 0;
static int      dma_errors   = 0;

/* The parts of memory to move. None may cross a 64 KiB border; ours are at
 * most one page. The list itself may not cross one either. */
typedef struct {
    uint32_t address;
    uint16_t bytes;
    uint16_t last;                 /* LAST_PART for the last one */
} part_t;
#define LAST_PART  0x8000
#define PARTS      (MAX_PER_COMMAND * SECTOR_SIZE / PAGE_SIZE + 1)
static part_t parts[PARTS] __attribute__((aligned(1024)));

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
    disk_can_dma = (info[49] & DMA_SUPPORTED) != 0;
    sectors = info[60] | ((uint32_t)info[61] << 16);  /* 28-bit capacity */
    return sectors ? 0 : -1;
}

/* The disk has finished something. Reading the status tells it that we know. */
static void disk_irq_handler(registers_t *regs) {
    (void)regs;
    inb(base + REG_STATUS);
    task_wake(&parts);
}

static void prepare_dma(int channel) {
    uint32_t controller = pci_find(PCI_STORAGE, PCI_IDE);
    dma = 0;
    if (!controller || !disk_can_dma) return;
    dma = pci_io_base(controller, 4);
    if (!dma) return;
    if (channel) dma += DMA_CHANNEL;
    pci_enable(controller, PCI_COMMAND_IO | PCI_COMMAND_MASTER);

    idt_set_handler((uint8_t)(PIC2_OFFSET + 6 + channel), disk_irq_handler);   /* IRQ 14, 15 */
    pic_unmask_irq((uint8_t)(14 + channel));
    pic_unmask_irq(2);                                /* leads to IRQ 8-15 */
    outb(control, 0);
}

int ata_init(void) {
    static const uint16_t bases[2]    = {0x1F0, 0x170};
    static const uint16_t controls[2] = {0x3F6, 0x376};

    for (int channel = 0; channel < 2; channel++) {
        for (slave = 0; slave < 2; slave++) {
            base    = bases[channel];
            control = controls[channel];
            if (identify() < 0) continue;
            prepare_dma(channel);
            return 0;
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
    outb(base + REG_COUNT, (uint8_t)count);           /* 0 means 256 */
    outb(base + REG_LBA_LOW, (uint8_t)lba);
    outb(base + REG_LBA_MID, (uint8_t)(lba >> 8));
    outb(base + REG_LBA_HIGH, (uint8_t)(lba >> 16));
    outb(base + REG_COMMAND, command);
    return 0;
}

/* --------------------------------------------------------------------------
 * DMA
 * -------------------------------------------------------------------------- */
static int finished(int moving_data) {
    if (moving_data && !(inb(dma + DMA_STATUS) & (DMA_FINISHED | DMA_ERROR))) return 0;
    return !(inb(control) & STATUS_BUSY);
}

/* Wait for the disk while other tasks run. During boot there are no
 * interrupts yet, so keep asking. Returns -1 if it takes too long. */
static int wait_finished(int moving_data) {
    settle();
    if (!interrupts_are_on()) {
        for (int i = 0; i < POLL_LIMIT; i++) {
            if (finished(moving_data)) return 0;
        }
        return -1;
    }
    uint32_t start_tick = timer_get_ticks();
    for (;;) {
        uint32_t flags = interrupts_off();       /* so the interrupt cannot come too early */
        int done = finished(moving_data);
        if (!done) task_wait_until(&parts, timer_get_ticks() + CHECK_TICKS);
        interrupts_restore(flags);
        if (done) return 0;
        if (timer_get_ticks() - start_tick > WAIT_TICKS) return -1;
    }
}

/* The controller works with physical addresses, and neighbouring pages of a
 * program can be anywhere in RAM */
static void list_parts(uint32_t address, uint32_t bytes) {
    part_t *p = parts;
    for (;; p++) {
        uint32_t n = PAGE_SIZE - address % PAGE_SIZE;
        if (n > bytes) n = bytes;
        p->address = paging_physical(task_space(), address);
        p->bytes   = (uint16_t)n;
        p->last    = n == bytes ? LAST_PART : 0;
        if (n == bytes) return;
        address += n;
        bytes   -= n;
    }
}

static int move_dma(uint32_t lba, uint32_t count, void *buf, int to_memory) {
    uint8_t direction = to_memory ? DMA_TO_MEMORY : 0;
    list_parts((uint32_t)buf, count * SECTOR_SIZE);
    outb(dma + DMA_COMMAND, direction);
    outl(dma + DMA_TABLE, (uint32_t)parts);
    outb(dma + DMA_STATUS, DMA_FINISHED | DMA_ERROR);           /* clears them */
    if (start(lba, count, to_memory ? CMD_READ_DMA : CMD_WRITE_DMA) < 0) return -1;
    outb(dma + DMA_COMMAND, direction | DMA_START);

    int result = wait_finished(1);
    outb(dma + DMA_COMMAND, 0);
    if (result < 0 || (inb(dma + DMA_STATUS) & DMA_ERROR)) return -1;
    return inb(base + REG_STATUS) & (STATUS_ERROR | STATUS_FAULT) ? -1 : 0;
}

/* --------------------------------------------------------------------------
 * PIO
 * -------------------------------------------------------------------------- */
static int move_pio(uint32_t lba, uint32_t count, uint8_t *p, int to_memory) {
    task_breathe();
    if (start(lba, count, to_memory ? CMD_READ : CMD_WRITE) < 0) return -1;
    for (uint32_t i = 0; i < count; i++, p += SECTOR_SIZE) {
        if (wait_ready(1) < 0) return -1;
        if (to_memory) insw(base + REG_DATA, p, SECTOR_SIZE / 2);
        else           outsw(base + REG_DATA, p, SECTOR_SIZE / 2);
    }
    return to_memory ? 0 : wait_ready(0);
}

/* Bring the disk back after a failed DMA command */
static void recover(void) {
    if (++dma_errors == MAX_DMA_ERRORS) dma = 0;
    uint8_t normal = dma ? 0 : CONTROL_NO_IRQ;
    outb(control, normal | CONTROL_RESET);
    settle();
    outb(control, normal);
    for (int i = 0; i < 1000; i++) settle();
    wait_ready(0);
}

/* --------------------------------------------------------------------------
 * Public API
 * -------------------------------------------------------------------------- */
static int move(uint32_t lba, uint32_t count, uint8_t *p, int to_memory) {
    if (!base || lba >= sectors || count > sectors - lba) return -1;
    while (count > 0) {
        uint32_t n = count < MAX_PER_COMMAND ? count : MAX_PER_COMMAND;
        int use_dma = dma && (uint32_t)p % 2 == 0;     /* it needs even addresses */
        if (use_dma && move_dma(lba, n, p, to_memory) < 0) {
            recover();
            use_dma = 0;
        }
        if (!use_dma && move_pio(lba, n, p, to_memory) < 0) return -1;
        lba   += n;
        p     += n * SECTOR_SIZE;
        count -= n;
    }
    return 0;
}

int ata_read(uint32_t lba, uint32_t count, void *buf) {
    return move(lba, count, buf, 1);
}

int ata_write(uint32_t lba, uint32_t count, const void *buf) {
    return move(lba, count, (uint8_t *)buf, 0);
}

int ata_flush(void) {
    if (!base) return -1;
    outb(base + REG_COMMAND, CMD_FLUSH);
    if (dma && wait_finished(0) < 0) return -1;
    return wait_ready(0);
}
