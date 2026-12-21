/* ============================================================================
 * kernel/sound.c — AC'97 Sound Card
 *
 * Purpose : The card reads its samples from a ring of small buffers in RAM. The
 *           timer looks how far it has got and fills the next buffers with the
 *           sum of all sounds that are being played. This needs no interrupts
 *           of the card itself.
 * ============================================================================ */

#include "../include/sound.h"
#include "../include/idt.h"
#include "../include/memory.h"
#include "../include/pci.h"
#include "../include/pic.h"
#include "../include/syscall.h"
#include "../include/task.h"

#define PCI_MULTIMEDIA    0x04
#define PCI_AUDIO         0x01

/* The mixer, first range of ports */
#define MIXER_RESET       0x00
#define MIXER_MASTER      0x02
#define MIXER_PCM         0x18
#define MASTER_FULL       0x0000
#define PCM_FULL          0x0808       /* neither louder nor softer */

/* The part that reads the samples, second range of ports */
#define OUT_LIST          0x10         /* address of the list of buffers */
#define OUT_CURRENT       0x14         /* index of the buffer being played */
#define OUT_LAST          0x15         /* stop after this one */
#define OUT_CONTROL       0x1B
#define GLOBAL_CONTROL    0x2C
#define GLOBAL_STATUS     0x30
#define CONTROL_RUN       0x01
#define CONTROL_RESET     0x02
#define GLOBAL_ON         0x02
#define STATUS_READY      0x100
#define POLL_LIMIT        1000000

#define LIST_SIZE         32           /* fixed by the hardware */
#define FRAMES            1024         /* per buffer: 21 ms */
#define AHEAD             3            /* buffers filled in advance */
#define SILENT_TICKS      50           /* then stop the card */

typedef struct {
    uint32_t address;
    uint16_t samples;
    uint16_t flags;
} entry_t;

static entry_t  list[LIST_SIZE] __attribute__((aligned(8)));
static int16_t  buffers[LIST_SIZE][FRAMES * 2] __attribute__((aligned(4)));
static uint16_t mixer = 0, card = 0;   /* first ports; 0 = no card */
static int      running = 0;
static uint32_t next_buffer;           /* the next one to fill */
static int      silent_ticks;
static int      volume = 70;

/* One for each task that plays something */
#define CHANNELS   4
#define QUEUE      8192                /* frames, a power of 2: 170 ms */
typedef struct {
    int      used;
    int      task;                     /* 0 = has ended, plays the rest */
    int16_t *queue;
    volatile uint32_t head, tail;      /* frames written and played so far */
} channel_t;
static channel_t channels[CHANNELS];

int sound_init(void) {
    uint32_t device = pci_find(PCI_MULTIMEDIA, PCI_AUDIO);
    if (!device) return -1;
    mixer = pci_io_base(device, 0);
    uint16_t ports = pci_io_base(device, 1);
    if (!mixer || !ports) return -1;
    pci_enable(device, PCI_COMMAND_IO | PCI_COMMAND_MASTER);

    outl(ports + GLOBAL_CONTROL, GLOBAL_ON);
    int tries = 0;
    while (!(inl(ports + GLOBAL_STATUS) & STATUS_READY)) {
        if (++tries == POLL_LIMIT) return -1;
    }
    outw(mixer + MIXER_RESET, 0);
    outw(mixer + MIXER_MASTER, MASTER_FULL);
    outw(mixer + MIXER_PCM, PCM_FULL);

    for (int i = 0; i < LIST_SIZE; i++) {
        list[i].address = (uint32_t)buffers[i];
        list[i].samples = FRAMES * 2;
    }
    card = ports;
    return 0;
}

/* --------------------------------------------------------------------------
 * Playing (called from the timer interrupt)
 * -------------------------------------------------------------------------- */
static int limit(int sample) {
    if (sample > 32767) return 32767;
    return sample < -32768 ? -32768 : sample;
}

/* Returns 1 if there was anything to play */
static int fill(int16_t *out) {
    static int sum[FRAMES * 2];
    int any = 0;
    memset(sum, 0, sizeof(sum));
    for (channel_t *c = channels; c < channels + CHANNELS; c++) {
        if (!c->used) continue;
        uint32_t count = c->head - c->tail;
        if (count > FRAMES) count = FRAMES;
        for (uint32_t i = 0; i < count; i++) {
            const int16_t *frame = c->queue + (c->tail + i) % QUEUE * 2;
            sum[i * 2]     += frame[0];
            sum[i * 2 + 1] += frame[1];
        }
        c->tail += count;
        if (count) any = 1;
        if (count) task_wake(c);
    }
    for (int i = 0; i < FRAMES * 2; i++) out[i] = (int16_t)limit(sum[i] * volume / 100);
    return any;
}

static void stop(void) {
    outb(card + OUT_CONTROL, 0);
    outb(card + OUT_CONTROL, CONTROL_RESET);
    for (int i = 0; i < POLL_LIMIT && (inb(card + OUT_CONTROL) & CONTROL_RESET); i++) { }
    running = 0;
}

static void start(void) {
    stop();
    for (next_buffer = 0; next_buffer < AHEAD; next_buffer++) fill(buffers[next_buffer]);
    outl(card + OUT_LIST, (uint32_t)list);
    outb(card + OUT_LAST, AHEAD - 1);
    outb(card + OUT_CONTROL, CONTROL_RUN);
    running      = 1;
    silent_ticks = 0;
}

static int waiting_sound(void) {
    for (int i = 0; i < CHANNELS; i++) {
        if (channels[i].used && channels[i].head != channels[i].tail) return 1;
    }
    return 0;
}

void sound_tick(void) {
    if (!card) return;
    if (!running) {
        if (waiting_sound()) start();
        return;
    }
    if (waiting_sound()) silent_ticks = 0;
    else if (++silent_ticks == SILENT_TICKS) {
        stop();
        return;
    }
    uint32_t current = inb(card + OUT_CURRENT) % LIST_SIZE;
    while ((next_buffer - current) % LIST_SIZE < AHEAD) {
        fill(buffers[next_buffer]);
        outb(card + OUT_LAST, (uint8_t)next_buffer);
        next_buffer = (next_buffer + 1) % LIST_SIZE;
    }
}

/* --------------------------------------------------------------------------
 * For programs
 * -------------------------------------------------------------------------- */
static channel_t *own_channel(void) {
    channel_t *unused = 0;
    for (channel_t *c = channels; c < channels + CHANNELS; c++) {
        if (c->used && c->task == task_id()) return c;
        if (!c->used || (!c->task && c->head == c->tail)) unused = c;
    }
    if (!unused) return 0;
    if (!unused->queue) unused->queue = kmalloc(QUEUE * 2 * sizeof(int16_t));
    if (!unused->queue) return 0;
    unused->task = task_id();
    unused->used = 1;
    return unused;
}

int sound_play(const int16_t *frames, uint32_t count) {
    if (!card) return ERR_NO_SOUND;
    channel_t *c = own_channel();
    if (!c) return ERR_TOO_MANY;
    while (count > 0 && !task_is_killed()) {
        uint32_t room = QUEUE - (c->head - c->tail), at = c->head % QUEUE;
        if (!room) {
            uint32_t flags = interrupts_off();
            if (c->head - c->tail == QUEUE) task_wait(c);
            interrupts_restore(flags);
            continue;
        }
        uint32_t n = count < room ? count : room;
        if (n > QUEUE - at) n = QUEUE - at;
        memcpy(c->queue + at * 2, frames, n * 2 * sizeof(int16_t));
        c->head += n;
        frames  += n * 2;
        count   -= n;
    }
    return 0;
}

int sound_volume(int percent) {
    if (!card) return ERR_NO_SOUND;
    if (percent >= 0) volume = percent > 100 ? 100 : percent;
    return volume;
}

void sound_task_ended(int task, int now) {
    for (channel_t *c = channels; c < channels + CHANNELS; c++) {
        if (!c->used || c->task != task) continue;
        c->task = 0;
        if (now) c->head = c->tail;
    }
}
