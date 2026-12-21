/* play [file.wav] — play a sound file, or a short tune without one
 *
 * Reads uncompressed WAV files with 8 or 16 bits, mono or stereo, at any rate.
 * Ctrl+C stops it. */

#include "lib.h"

#define IN_FRAMES   4096                 /* read from the file at a time */
#define OUT_FRAMES  1024
#define ONE         65536u               /* positions between two frames */

typedef struct {
    uint32_t channels, rate, bits;       /* from the "fmt " part */
    uint32_t start, size;                /* where the samples are in the file */
} wav_t;

static uint32_t number(const uint8_t *bytes, int count) {
    uint32_t value = 0;
    while (count--) value = value << 8 | bytes[count];
    return value;
}

/* Returns 0 or an error. The parts of a WAV file each have a name and size. */
static int read_header(const char *path, wav_t *wav) {
    uint8_t part[16];
    int size = file_size(path);
    if (size < 0) return size;
    memset(wav, 0, sizeof(*wav));
    if (read_file(path, 0, part, 12) != 12 || memcmp(part, "RIFF", 4) != 0 ||
        memcmp(part + 8, "WAVE", 4) != 0) return ERR_DAMAGED;

    for (uint32_t at = 12; at + 8 <= (uint32_t)size; ) {
        if (read_file(path, at, part, 8) != 8) return ERR_DAMAGED;
        uint32_t length = number(part + 4, 4), left = (uint32_t)size - at - 8;
        if (memcmp(part, "data", 4) == 0) {
            wav->start = at + 8;
            wav->size  = length < left ? length : left;
            break;
        }
        if (memcmp(part, "fmt ", 4) == 0) {
            if (read_file(path, at + 8, part, 16) != 16) return ERR_DAMAGED;
            wav->channels = number(part + 2, 2);
            wav->rate     = number(part + 4, 4);
            wav->bits     = number(part + 14, 2);
        }
        if (length > left) return ERR_DAMAGED;
        at += 8 + length + length % 2;
    }
    if (!wav->start || wav->channels < 1 || wav->channels > 2 || wav->rate < 1000 ||
        wav->rate > 200000 || (wav->bits != 8 && wav->bits != 16)) return ERR_DAMAGED;
    return 0;
}

static int sample(const uint8_t *at, uint32_t bits) {
    return bits == 8 ? (at[0] - 128) * 256 : (int16_t)number(at, 2);
}

static int play_file(const char *path) {
    static uint8_t in[IN_FRAMES * 4];
    static int16_t out[OUT_FRAMES * 2];
    wav_t wav;
    int result = read_header(path, &wav);
    if (result < 0) return result;

    uint32_t frame   = wav.channels * wav.bits / 8;
    uint32_t total   = wav.size / frame, first = 0, count = 0;   /* frames in `in` */
    uint32_t seconds = total / wav.rate;
    uint32_t step    = wav.rate * ONE / SOUND_RATE;
    if (wav.rate >= ONE) step = wav.rate / 1000 * ONE / (SOUND_RATE / 1000);
    uint32_t at = 0, part = 0;           /* position: frame, and 1/65536 of one */
    int      n  = 0;
    printf("Playing %s (%u:%u%u). Ctrl+C stops.\n", path, seconds / 60, seconds % 60 / 10,
           seconds % 10);

    while (at + 1 < total) {
        if (at + 1 >= first + count) {
            first = at;
            count = total - at < IN_FRAMES ? total - at : IN_FRAMES;
            result = read_file(path, wav.start + first * frame, in, count * frame);
            if (result < 0) return result;
            if ((uint32_t)result < count * frame) return ERR_DAMAGED;
        }
        const uint8_t *now = in + (at - first) * frame, *next = now + frame;
        for (uint32_t side = 0; side < 2; side++) {
            uint32_t skip = side < wav.channels ? side * wav.bits / 8 : 0;
            int from = sample(now + skip, wav.bits), to = sample(next + skip, wav.bits);
            out[n++] = (int16_t)(from + (to - from) * (int)(part / 4) / (int)(ONE / 4));
        }
        part += step;
        at   += part / ONE;
        part %= ONE;
        if (n == OUT_FRAMES * 2 || at + 1 >= total) {
            result = play(out, n / 2);
            if (result < 0) return result;
            n = 0;
        }
    }
    return 0;
}

static int play_tune(void) {
    static const struct { short frequency, ms; } notes[] = {
        {523, 150}, {659, 150}, {784, 150}, {1047, 300}, {784, 150}, {1047, 450},
    };
    for (size_t i = 0; i < sizeof(notes) / sizeof(notes[0]); i++) {
        int result = beep(notes[i].frequency, notes[i].ms);
        if (result < 0) return result;
    }
    return 0;
}

int main(int argc, char **argv) {
    /* File names may contain spaces: put the arguments together again */
    char path[256] = "";
    for (int i = 1; i < argc; i++) {
        if (strlen(path) + strlen(argv[i]) + 2 > sizeof(path)) break;
        if (i > 1) strcat(path, " ");
        strcat(path, argv[i]);
    }
    int result = path[0] ? play_file(path) : play_tune();
    if (result == ERR_DAMAGED) print("play: not a WAV file that this program can play.\n");
    else if (result < 0) printf("play: %s.\n", error_text(result));
    return result < 0;
}
