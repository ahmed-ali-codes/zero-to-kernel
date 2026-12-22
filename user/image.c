/* ============================================================================
 * user/image.c — Reading Picture Files
 *
 * Each reader calls image_start() with the size and then image_row() for every
 * row from top to bottom.
 * ============================================================================ */

#include "image.h"

void *malloc(size_t bytes);
void  free(void *memory);
void *memset(void *dest, int value, size_t n);
void *memcpy(void *dest, const void *src, size_t n);
int   memcmp(const void *a, const void *b, size_t n);

#define SIDE_MAX    30000                /* pixels */
#define PIXELS_MAX  (2 * 1024 * 1024)    /* to keep; more are averaged */

/* --------------------------------------------------------------------------
 * The result: blocks of `reduce` x `reduce` pixels become one
 * -------------------------------------------------------------------------- */
static image_t  *result;
static int       reduce;
static int       rows_added, next_row;
static uint32_t *sums;                   /* red, green, blue of each column */

static int image_start(int width, int height) {
    if (width < 1 || height < 1) return IMAGE_DAMAGED;
    if (width > SIDE_MAX || height > SIDE_MAX) return IMAGE_SPECIAL;
    for (reduce = 1; (width / reduce) * (height / reduce) > PIXELS_MAX; reduce++) { }

    result->full_width  = width;
    result->full_height = height;
    for (;; reduce++) {
        result->width  = width / reduce;
        result->height = height / reduce;
        if (!result->width || !result->height) return IMAGE_NO_MEMORY;
        size_t row = (size_t)result->width * sizeof(uint32_t);
        result->pixels = malloc(row * (size_t)result->height);
        sums = result->pixels ? malloc(3 * row) : NULL;
        if (sums) {
            memset(result->pixels, 0, row * (size_t)result->height);
            memset(sums, 0, 3 * row);
            break;
        }
        free(result->pixels);            /* try with a smaller picture */
        result->pixels = NULL;
    }
    rows_added = next_row = 0;
    return 0;
}

static void image_row(const uint32_t *row) {
    if (next_row >= result->height) return;
    uint32_t *out = result->pixels + next_row * result->width;
    if (reduce == 1) {
        memcpy(out, row, (size_t)result->width * sizeof(uint32_t));
        next_row++;
        return;
    }
    uint32_t *sum = sums;
    for (int x = 0; x < result->width; x++, sum += 3) {
        for (int i = 0; i < reduce; i++) {
            uint32_t pixel = *row++;
            sum[0] += pixel >> 16;
            sum[1] += pixel >> 8 & 0xFF;
            sum[2] += pixel & 0xFF;
        }
    }
    if (++rows_added < reduce) return;
    uint32_t count = (uint32_t)(reduce * reduce);
    sum = sums;
    for (int x = 0; x < result->width; x++, sum += 3) {
        out[x] = sum[0] / count << 16 | sum[1] / count << 8 | sum[2] / count;
        sum[0] = sum[1] = sum[2] = 0;
    }
    rows_added = 0;
    next_row++;
}

int image_rotate(image_t *image) {
    int       width = image->height, height = image->width;
    uint32_t *pixels = malloc((size_t)width * (size_t)height * sizeof(uint32_t));
    if (!pixels) return IMAGE_NO_MEMORY;
    const uint32_t *from = image->pixels;
    for (int y = 0; y < image->height; y++) {
        for (int x = 0; x < image->width; x++) pixels[x * width + width - 1 - y] = *from++;
    }
    free(image->pixels);
    int full = image->full_width;
    image->pixels      = pixels;
    image->width       = width;
    image->height      = height;
    image->full_width  = image->full_height;
    image->full_height = full;
    return 0;
}

static uint32_t rgb(int red, int green, int blue) {
    return (uint32_t)red << 16 | (uint32_t)green << 8 | (uint32_t)blue;
}

static uint32_t big16(const uint8_t *p)    { return (uint32_t)p[0] << 8 | p[1]; }
static uint32_t big32(const uint8_t *p)    { return big16(p) << 16 | big16(p + 2); }
static uint32_t little16(const uint8_t *p) { return (uint32_t)p[1] << 8 | p[0]; }
static uint32_t little32(const uint8_t *p) { return little16(p + 2) << 16 | little16(p); }

/* --------------------------------------------------------------------------
 * BMP
 * -------------------------------------------------------------------------- */
static int read_bmp(const uint8_t *data, size_t size) {
    static uint32_t row[SIDE_MAX];
    uint32_t palette[256] = {0};
    if (size < 54) return IMAGE_DAMAGED;
    uint32_t start = little32(data + 10), header = little32(data + 14);
    int width = (int)little32(data + 18), height = (int)little32(data + 22);
    uint32_t bits = little16(data + 28), packing = little32(data + 30);
    uint32_t colors = little32(data + 46);
    int top_down = height < 0;
    if (top_down) height = (int)(0 - (uint32_t)height);

    if (header < 40 || (packing != 0 && packing != 3)) return IMAGE_SPECIAL;
    if (packing == 3) {                  /* only the usual order of colours */
        if (bits != 32 || size < 66 || little32(data + 54) != 0xFF0000 ||
            little32(data + 58) != 0xFF00 || little32(data + 62) != 0xFF) return IMAGE_SPECIAL;
    }
    if (bits != 1 && bits != 4 && bits != 8 && bits != 24 && bits != 32) return IMAGE_SPECIAL;
    if (width < 1 || height < 1) return IMAGE_DAMAGED;
    if (width > SIDE_MAX || height > SIDE_MAX) return IMAGE_SPECIAL;

    uint32_t stride = ((uint32_t)width * bits + 31) / 32 * 4;
    if (start > size || (size - start) / stride < (uint32_t)height) return IMAGE_DAMAGED;
    if (bits <= 8) {
        if (colors == 0 || colors > 1u << bits) colors = 1u << bits;
        if (header > size || 14 + header + colors * 4 > size) return IMAGE_DAMAGED;
        for (uint32_t i = 0; i < colors; i++) {
            palette[i] = little32(data + 14 + header + i * 4) & 0xFFFFFF;
        }
    }

    int error = image_start(width, height);
    if (error < 0) return error;
    for (int y = 0; y < height; y++) {
        const uint8_t *line = data + start + (uint32_t)(top_down ? y : height - 1 - y) * stride;
        for (uint32_t x = 0; x < (uint32_t)width; x++) {
            if (bits >= 24) {
                const uint8_t *p = line + x * (bits / 8);
                row[x] = rgb(p[2], p[1], p[0]);
            } else {
                uint32_t at = x * bits;
                row[x] = palette[line[at / 8] >> (8 - bits - at % 8) & ((1u << bits) - 1)];
            }
        }
        image_row(row);
    }
    return 0;
}

/* --------------------------------------------------------------------------
 * PNG: unpacking ("deflate")
 *
 * The packed data is spread over several chunks. Unpacked bytes go to
 * png_byte() one by one; the last 32 KB are kept, because the data refers back
 * to them.
 * -------------------------------------------------------------------------- */
#define FAST_BITS  9
#define CODE_MAX   15

typedef struct {
    uint16_t fast[1 << FAST_BITS];       /* symbol * 16 + length, 0 = longer code */
    uint16_t count[CODE_MAX + 1];        /* codes of each length */
    uint16_t symbols[288];               /* in the order of their codes */
} codes_t;

static const uint8_t *in, *in_end;       /* the next packed byte; end of the file */
static uint32_t chunk_left;
static uint32_t bit_buffer;
static int      bit_count;
static int      ended;                   /* the packed data is over */
static uint8_t  window[32768];
static uint32_t window_at;

static int png_byte(uint8_t byte);       /* returns 0 to go on */

static uint32_t next_byte(void) {
    while (chunk_left == 0) {
        if (ended || in_end - in < 12 || memcmp(in + 8, "IDAT", 4) != 0 ||
            big32(in + 4) > (uint32_t)(in_end - in) - 12) {
            ended++;
            return 0;
        }
        chunk_left = big32(in + 4);
        in += 12;
    }
    chunk_left--;
    return *in++;
}

static uint32_t get_bits(int count) {
    while (bit_count < count) {
        bit_buffer |= next_byte() << bit_count;
        bit_count += 8;
    }
    uint32_t bits = bit_buffer & ((1u << count) - 1);
    bit_buffer >>= count;
    bit_count   -= count;
    return bits;
}

/* Returns -1 if there cannot be such a code */
static int make_codes(codes_t *c, const uint8_t *lengths, int count) {
    uint16_t offset[CODE_MAX + 2] = {0}, next[CODE_MAX + 2] = {0};
    memset(c, 0, sizeof(*c));
    for (int i = 0; i < count; i++) c->count[lengths[i]]++;
    c->count[0] = 0;
    uint32_t code = 0;
    for (int length = 1; length <= CODE_MAX; length++) {
        code = (code + c->count[length - 1]) << 1;
        next[length] = (uint16_t)code;
        if (code + c->count[length] > 1u << length) return -1;
        offset[length + 1] = (uint16_t)(offset[length] + c->count[length]);
    }
    for (int i = 0; i < count; i++) {
        int length = lengths[i];
        if (!length) continue;
        c->symbols[offset[length]++] = (uint16_t)i;
        uint32_t value = next[length]++, reversed = 0;
        if (length > FAST_BITS) continue;
        for (int bit = 0; bit < length; bit++) reversed |= (value >> bit & 1) << (length - 1 - bit);
        for (; reversed < 1 << FAST_BITS; reversed += 1u << length) {
            c->fast[reversed] = (uint16_t)(i * 16 + length);
        }
    }
    return 0;
}

static int get_symbol(const codes_t *c) {
    while (bit_count < CODE_MAX) {
        bit_buffer |= next_byte() << bit_count;
        bit_count += 8;
    }
    uint32_t entry = c->fast[bit_buffer & ((1 << FAST_BITS) - 1)];
    if (entry) {
        bit_buffer >>= entry % 16;
        bit_count   -= (int)(entry % 16);
        return (int)(entry / 16);
    }
    int code = 0, first = 0, index = 0;
    for (int length = 1; length <= CODE_MAX; length++) {
        code |= (int)(bit_buffer >> (length - 1) & 1);
        int count = c->count[length];
        if (code - first < count) {
            bit_buffer >>= length;
            bit_count   -= length;
            return c->symbols[index + code - first];
        }
        index += count;
        first  = (first + count) << 1;
        code <<= 1;
    }
    return -1;
}

static int unpacked(uint32_t byte) {
    window[window_at++ % sizeof(window)] = (uint8_t)byte;
    return png_byte((uint8_t)byte);
}

/* These return 0, 1 if the picture is complete, or an error */
static int copy_plain(void) {
    get_bits(bit_count % 8);
    uint32_t length = get_bits(16);
    if ((length ^ 0xFFFF) != get_bits(16)) return IMAGE_DAMAGED;
    while (length--) {
        if (unpacked(get_bits(8))) return 1;
        if (ended) return IMAGE_DAMAGED;
    }
    return 0;
}

static int unpack_block(const codes_t *text, const codes_t *distances) {
    static const uint16_t length_base[29] = {
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99,
        115, 131, 163, 195, 227, 258};
    static const uint8_t length_bits[29] = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const uint16_t distance_base[30] = {
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025,
        1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    for (;;) {
        /* The last code can be followed by nothing, so allow some bytes too many */
        if (ended > 4) return IMAGE_DAMAGED;
        int symbol = get_symbol(text);
        if (symbol < 0 || symbol > 285) return IMAGE_DAMAGED;
        if (symbol < 256) {
            if (unpacked((uint32_t)symbol)) return 1;
            continue;
        }
        if (symbol == 256) return 0;
        uint32_t length = length_base[symbol - 257] + get_bits(length_bits[symbol - 257]);
        symbol = get_symbol(distances);
        if (symbol < 0 || symbol > 29) return IMAGE_DAMAGED;
        uint32_t distance = distance_base[symbol] + get_bits(symbol < 4 ? 0 : symbol / 2 - 1);
        if (distance > window_at) return IMAGE_DAMAGED;
        while (length--) {
            if (unpacked(window[(window_at - distance) % sizeof(window)])) return 1;
        }
    }
}

static int read_codes(codes_t *text, codes_t *distances) {
    static const uint8_t order[19] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    uint8_t lengths[320] = {0};
    int texts = (int)get_bits(5) + 257, all = texts + (int)get_bits(5) + 1;
    int count = (int)get_bits(4) + 4;
    for (int i = 0; i < count; i++) lengths[order[i]] = (uint8_t)get_bits(3);
    if (texts > 286 || make_codes(text, lengths, 19) < 0) return -1;

    memset(lengths, 0, sizeof(lengths));
    for (int i = 0; i < all; ) {
        int symbol = get_symbol(text), repeat = 1;
        uint8_t length = 0;
        if (symbol < 0) return -1;
        if (symbol < 16) length = (uint8_t)symbol;
        if (symbol == 16) {
            if (i == 0) return -1;
            length = lengths[i - 1];
            repeat = 3 + (int)get_bits(2);
        }
        if (symbol == 17) repeat = 3 + (int)get_bits(3);
        if (symbol == 18) repeat = 11 + (int)get_bits(7);
        if (i + repeat > all) return -1;
        while (repeat--) lengths[i++] = length;
    }
    if (make_codes(text, lengths, texts) < 0) return -1;
    return make_codes(distances, lengths + texts, all - texts);
}

static int unpack(void) {
    static codes_t text, distances;
    bit_buffer = 0;
    bit_count = ended = 0;
    window_at = 0;
    if (get_bits(8) % 16 != 8) return IMAGE_DAMAGED;
    get_bits(8);
    for (;;) {
        int last = (int)get_bits(1), type = (int)get_bits(2), status;
        if (ended || type == 3) return IMAGE_DAMAGED;
        if (type == 0) {
            status = copy_plain();
        } else {
            if (type == 1) {
                uint8_t lengths[288];
                for (int i = 0; i < 288; i++) {
                    lengths[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
                }
                make_codes(&text, lengths, 288);
                memset(lengths, 5, 30);
                make_codes(&distances, lengths, 30);
            } else if (read_codes(&text, &distances) < 0) {
                return IMAGE_DAMAGED;
            }
            status = unpack_block(&text, &distances);
        }
        if (status) return status;
        if (last) return IMAGE_DAMAGED;             /* the picture is not complete */
    }
}

/* --------------------------------------------------------------------------
 * PNG: from bytes to pixels
 * -------------------------------------------------------------------------- */
static struct {
    int       width, height, bits, type;
    int       samples;                   /* per pixel */
    uint32_t  palette[256];              /* 0xAARRGGBB */
    int       has_clear;                 /* this colour is transparent: */
    uint32_t  clear[3];
    uint8_t  *line, *above;              /* this row and the one before it */
    uint32_t *row;
    uint32_t *whole;                     /* only for interlaced pictures */
    int       pass;                      /* of those: 0-6, otherwise 7 */
    int       y;                         /* row of this pass */
    uint32_t  filled, line_bytes;        /* bytes of this row, without its filter */
    int       filter;                    /* -1 = is the next byte */
} png;

/* Interlaced pictures have 7 passes; the 8th is for all others */
static const struct { uint8_t x, y, step_x, step_y; } passes[8] = {
    {0, 0, 8, 8}, {4, 0, 8, 8}, {0, 4, 4, 8}, {2, 0, 4, 4},
    {0, 2, 2, 4}, {1, 0, 2, 2}, {0, 1, 1, 2}, {0, 0, 1, 1},
};

static int pass_width(void) {
    return (png.width - passes[png.pass].x + passes[png.pass].step_x - 1) / passes[png.pass].step_x;
}

static int pass_height(void) {
    return (png.height - passes[png.pass].y + passes[png.pass].step_y - 1) / passes[png.pass].step_y;
}

static void start_pass(void) {
    png.y      = 0;
    png.filled = 0;
    png.filter = -1;
    png.line_bytes = ((uint32_t)pass_width() * (uint32_t)(png.bits * png.samples) + 7) / 8;
    memset(png.above, 0, png.line_bytes);
}

/* Transparent pictures are shown on a pattern of grey squares */
static uint32_t on_squares(int x, int y, uint32_t color, uint32_t alpha) {
    if (alpha == 255) return color & 0xFFFFFF;
    uint32_t back = (x / 8 + y / 8) % 2 ? 0xD0 : 0xF0, mixed = 0;
    for (int shift = 0; shift < 24; shift += 8) {
        mixed |= ((color >> shift & 0xFF) * alpha + back * (255 - alpha)) / 255 << shift;
    }
    return mixed;
}

static uint32_t sample(int index) {
    if (png.bits == 16) return big16(png.line + index * 2);
    if (png.bits == 8) return png.line[index];
    int at = index * png.bits;
    return png.line[at / 8] >> (8 - png.bits - at % 8) & ((1u << png.bits) - 1);
}

static uint32_t pixel(int index, int x, int y) {
    uint32_t s[4] = {0, 0, 0, 255}, alpha = 255;
    for (int i = 0; i < png.samples; i++) s[i] = sample(index * png.samples + i);
    if (png.type == 3) return on_squares(x, y, png.palette[s[0]], png.palette[s[0]] >> 24);
    if (png.type < 3 && png.has_clear) {
        alpha = 0;
        for (int i = 0; i < png.samples; i++) if (s[i] != png.clear[i]) alpha = 255;
    }
    uint32_t largest = (1u << png.bits) - 1;
    for (int i = 0; i < png.samples; i++) {
        s[i] = png.bits == 16 ? s[i] >> 8 : s[i] * 255 / largest;
    }
    if (png.type == 4) alpha = s[1];
    if (png.type == 6) alpha = s[3];
    if (png.samples < 3) return on_squares(x, y, s[0] << 16 | s[0] << 8 | s[0], alpha);
    return on_squares(x, y, s[0] << 16 | s[1] << 8 | s[2], alpha);
}

static uint8_t predict(int left, int up, int corner) {
    int guess = left + up - corner;
    int a = guess > left ? guess - left : left - guess;
    int b = guess > up ? guess - up : up - guess;
    int c = guess > corner ? guess - corner : corner - guess;
    return (uint8_t)(a <= b && a <= c ? left : b <= c ? up : corner);
}

static void undo_filter(void) {
    uint32_t back = (uint32_t)(png.bits * png.samples + 7) / 8;
    uint8_t *line = png.line, *above = png.above;
    for (uint32_t i = 0; i < png.line_bytes; i++) {
        int left = i >= back ? line[i - back] : 0, corner = i >= back ? above[i - back] : 0;
        switch (png.filter) {
            case 1: line[i] = (uint8_t)(line[i] + left);                              break;
            case 2: line[i] = (uint8_t)(line[i] + above[i]);                          break;
            case 3: line[i] = (uint8_t)(line[i] + (left + above[i]) / 2);             break;
            case 4: line[i] = (uint8_t)(line[i] + predict(left, above[i], corner));   break;
        }
    }
}

/* Returns 1 if that was the last row */
static int finish_line(void) {
    undo_filter();
    int width = pass_width(), y = passes[png.pass].y + png.y * passes[png.pass].step_y;
    for (int i = 0; i < width; i++) {
        int x = passes[png.pass].x + i * passes[png.pass].step_x;
        uint32_t color = pixel(i, x, y);
        if (png.whole) png.whole[y * png.width + x] = color;
        else png.row[x] = color;
    }
    if (!png.whole) image_row(png.row);

    uint8_t *line = png.line;
    png.line   = png.above;
    png.above  = line;
    png.filled = 0;
    png.filter = -1;
    if (++png.y < pass_height()) return 0;
    if (png.pass == 7) return 1;
    do {                                 /* small pictures leave some passes out */
        if (++png.pass == 7) return 1;
    } while (pass_width() < 1 || pass_height() < 1);
    start_pass();
    return 0;
}

static int png_byte(uint8_t byte) {
    if (png.filter < 0) {
        png.filter = byte;
        return 0;
    }
    png.line[png.filled++] = byte;
    return png.filled == png.line_bytes ? finish_line() : 0;
}

/* The chunks before the picture itself; `in` ends up in front of the first
 * one with pixels */
static int read_png_header(const uint8_t *data, size_t size) {
    const uint8_t *at = data + 8, *end = data + size;
    int interlaced = 0;
    memset(&png, 0, sizeof(png));
    for (int i = 0; i < 256; i++) png.palette[i] = 0xFF000000;
    for (;;) {
        if (end - at < 12) return IMAGE_DAMAGED;
        uint32_t length = big32(at);
        const uint8_t *type = at + 4, *body = at + 8;
        if (length > (uint32_t)(end - at) - 12) {
            if (memcmp(type, "IDAT", 4) != 0) return IMAGE_DAMAGED;
        }
        if (memcmp(type, "IDAT", 4) == 0) break;
        if (memcmp(type, "IHDR", 4) == 0) {
            if (length < 13) return IMAGE_DAMAGED;
            uint32_t width = big32(body), height = big32(body + 4);
            if (width > SIDE_MAX || height > SIDE_MAX) return IMAGE_SPECIAL;
            png.width  = (int)width;
            png.height = (int)height;
            png.bits   = body[8];
            png.type   = body[9];
            interlaced = body[12];
        } else if (memcmp(type, "PLTE", 4) == 0) {
            for (uint32_t i = 0; i < length / 3 && i < 256; i++) {
                png.palette[i] = 0xFF000000 | rgb(body[i * 3], body[i * 3 + 1], body[i * 3 + 2]);
            }
        } else if (memcmp(type, "tRNS", 4) == 0) {
            if (png.type == 3) {
                for (uint32_t i = 0; i < length && i < 256; i++) {
                    png.palette[i] = (png.palette[i] & 0xFFFFFF) | (uint32_t)body[i] << 24;
                }
            } else if (length >= (png.type == 2 ? 6 : 2)) {
                png.has_clear = 1;
                for (int i = 0; i < (png.type == 2 ? 3 : 1); i++) png.clear[i] = big16(body + i * 2);
            }
        }
        at += 12 + length;
    }
    if (!png.width || !png.height) return IMAGE_DAMAGED;
    int b = png.bits, small = b == 1 || b == 2 || b == 4;
    int allowed = b == 8 || (b == 16 && png.type != 3) || (small && (png.type == 0 || png.type == 3));
    if (!allowed || png.type == 1 || png.type == 5 || png.type > 6) return IMAGE_DAMAGED;
    png.samples = png.type == 2 ? 3 : png.type == 4 ? 2 : png.type == 6 ? 4 : 1;
    png.pass    = interlaced ? 0 : 7;
    in          = at - 4;                /* next_byte() skips a checksum first */
    in_end      = end;
    chunk_left  = 0;
    return 0;
}

static int read_png(const uint8_t *data, size_t size) {
    int error = read_png_header(data, size);
    if (error < 0) return error;
    uint32_t longest = ((uint32_t)png.width * (uint32_t)(png.bits * png.samples) + 7) / 8;
    png.line  = malloc(longest);
    png.above = malloc(longest);
    png.row   = malloc((size_t)png.width * sizeof(uint32_t));
    if (!png.line || !png.above || !png.row) return IMAGE_NO_MEMORY;
    if (png.pass == 0) {
        /* All of it is needed at once */
        size_t pixels = (size_t)png.width * (size_t)png.height;
        png.whole = malloc(pixels * sizeof(uint32_t));
        if (!png.whole) return IMAGE_NO_MEMORY;
        memset(png.whole, 0, pixels * sizeof(uint32_t));
    }
    error = image_start(png.width, png.height);
    if (error < 0) return error;
    start_pass();
    int status = unpack();
    if (status < 0) return status;
    for (int y = 0; png.whole && y < png.height; y++) image_row(png.whole + y * png.width);
    return 0;
}

static void free_png(void) {
    free(png.line);
    free(png.above);
    free(png.row);
    free(png.whole);
    memset(&png, 0, sizeof(png));
}

/* --------------------------------------------------------------------------
 * JPEG: the parts of the file
 *
 * A picture is made of blocks of 8 x 8 values for brightness and two colours.
 * Normal files are handled one row of blocks at a time. "Progressive" ones
 * repeat the whole picture with more and more detail, so all blocks have to be
 * kept until the end.
 * -------------------------------------------------------------------------- */
typedef struct {
    uint16_t fast[1 << FAST_BITS];       /* symbol * 16 + length, 0 = longer code */
    int32_t  last[18];                   /* largest code of each length, or -1 */
    int32_t  offset[17];                 /* from a code to its symbol */
    uint8_t  symbols[256];
} huffman_t;

typedef struct {
    int      id, h, v;                   /* blocks per unit, across and down */
    int      table;                      /* quantisation */
    int      dc_codes, ac_codes;
    int      dc;                         /* the last one */
    int      across, down;               /* blocks that belong to the picture */
    int      stride;                     /* blocks kept per row */
    int16_t *blocks;
    uint8_t *values;                     /* one row of units, as brightness or colour */
} component_t;

static struct {
    int         width, height;
    int         progressive;
    int         keep_all;
    int         count;                   /* of components */
    component_t part[3];
    int         h, v;                    /* the largest ones */
    int         units_x, units_y;
    uint16_t    quant[4][64];
    huffman_t   dc[4], ac[4];
    int         restart;                 /* units between two restart marks */
    int         is_rgb;
    int         turns;                   /* clockwise, to put it upright */
    uint32_t   *row;
    /* The current scan */
    int         first, last, high, low;  /* values of a block, and their bits */
    int         empty_blocks;            /* that follow */
    /* Its bits */
    const uint8_t *at, *end;
    uint32_t    bits;
    int         bit_count;
    int         failed;
} jpg;

static const uint8_t zigzag[64] = {
    0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48,
    41, 34, 27, 20, 13, 6,  7,  14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
    30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
};

static void fill_bits(void) {
    while (jpg.bit_count <= 24) {
        uint32_t byte = 0;
        /* A mark ends the data; zeros follow then */
        if (jpg.at < jpg.end && (jpg.at[0] != 0xFF || (jpg.end - jpg.at > 1 && jpg.at[1] == 0))) {
            byte = jpg.at[0];
            jpg.at += byte == 0xFF ? 2 : 1;
        }
        jpg.bits |= byte << (24 - jpg.bit_count);
        jpg.bit_count += 8;
    }
}

static int jpg_bits(int count) {
    if (!count) return 0;
    if (jpg.bit_count < count) fill_bits();
    int value = (int)(jpg.bits >> (32 - count));
    jpg.bits     <<= count;
    jpg.bit_count -= count;
    return value;
}

/* A number of this many bits, half of them negative */
static int jpg_number(int count) {
    int value = jpg_bits(count);
    return count && value < 1 << (count - 1) ? value - (1 << count) + 1 : value;
}

static int jpg_symbol(const huffman_t *h) {
    if (jpg.bit_count < 16) fill_bits();
    uint32_t entry = h->fast[jpg.bits >> (32 - FAST_BITS)];
    if (entry) {
        jpg.bits     <<= entry % 16;
        jpg.bit_count -= (int)(entry % 16);
        return (int)(entry / 16);
    }
    for (int length = FAST_BITS + 1; length <= 16; length++) {
        int32_t code = (int32_t)(jpg.bits >> (32 - length));
        if (code > h->last[length]) continue;
        jpg.bits     <<= length;
        jpg.bit_count -= length;
        return h->symbols[(code + h->offset[length]) & 0xFF];
    }
    jpg.failed = 1;
    return 0;
}

static int read_huffman(const uint8_t *p, const uint8_t *end) {
    while (end - p >= 17) {
        int which = p[0] & 15, total = 0, code = 0, index = 0;
        for (int i = 1; i <= 16; i++) total += p[i];
        if (which > 3 || p[0] >> 4 > 1 || total > 256 || end - p - 17 < total) return IMAGE_DAMAGED;
        huffman_t *h = p[0] >> 4 ? &jpg.ac[which] : &jpg.dc[which];
        memset(h, 0, sizeof(*h));
        memcpy(h->symbols, p + 17, (size_t)total);
        for (int length = 1; length <= 16; length++) {
            h->offset[length] = index - code;
            if (code + p[length] > 1 << length) return IMAGE_DAMAGED;
            for (int i = 0; i < p[length]; i++, code++, index++) {
                if (length > FAST_BITS) continue;
                int shift = FAST_BITS - length;
                for (int k = 0; k < 1 << shift; k++) {
                    h->fast[(code << shift) + k] = (uint16_t)(h->symbols[index] * 16 + length);
                }
            }
            h->last[length] = p[length] ? code - 1 : -1;
            code <<= 1;
        }
        p += 17 + total;
    }
    return 0;
}

static int read_quant(const uint8_t *p, const uint8_t *end) {
    while (p < end) {
        int wide = p[0] >> 4, which = p[0] & 15;
        p++;
        if (which > 3 || wide > 1 || end - p < 64 * (wide + 1)) return IMAGE_DAMAGED;
        for (int i = 0; i < 64; i++, p += wide + 1) {
            jpg.quant[which][zigzag[i]] = (uint16_t)(wide ? big16(p) : p[0]);
        }
    }
    return 0;
}

/* Cameras store which side is up instead of turning the picture */
static void read_exif(const uint8_t *p, const uint8_t *end) {
    if (end - p < 14 || memcmp(p, "Exif\0\0", 6) != 0) return;
    p += 6;
    int big = p[0] == 'M';
    uint32_t size = (uint32_t)(end - p), at = big ? big32(p + 4) : little32(p + 4);
    if (at > size || size - at < 2) return;
    uint32_t count = big ? big16(p + at) : little16(p + at);
    for (at += 2; count-- && size - at >= 12; at += 12) {
        const uint8_t *entry = p + at;
        if ((big ? big16(entry) : little16(entry)) != 0x0112) continue;
        uint32_t side = big ? big16(entry + 8) : little16(entry + 8);
        jpg.turns = side == 6 ? 1 : side == 3 ? 2 : side == 8 ? 3 : 0;
        return;
    }
}

static int read_frame(const uint8_t *p, const uint8_t *end) {
    if (jpg.count) return IMAGE_DAMAGED;             /* two pictures in one */
    if (end - p < 6) return IMAGE_DAMAGED;
    jpg.height = (int)big16(p + 1);
    jpg.width  = (int)big16(p + 3);
    int count  = p[5];
    if (p[0] != 8 || (count != 1 && count != 3)) return IMAGE_SPECIAL;
    if (!jpg.width || !jpg.height || end - p < 6 + 3 * count) return IMAGE_DAMAGED;
    if (jpg.width > SIDE_MAX || jpg.height > SIDE_MAX) return IMAGE_SPECIAL;

    jpg.h = jpg.v = 1;
    for (int i = 0; i < count; i++) {
        component_t *c = &jpg.part[i];
        c->id    = p[6 + i * 3];
        c->h     = p[7 + i * 3] >> 4;
        c->v     = p[7 + i * 3] & 15;
        c->table = p[8 + i * 3];
        if (c->h < 1 || c->h > 4 || c->v < 1 || c->v > 4 || c->table > 3) return IMAGE_DAMAGED;
        if (count == 1) c->h = c->v = 1;
        if (c->h > jpg.h) jpg.h = c->h;
        if (c->v > jpg.v) jpg.v = c->v;
    }
    jpg.count   = count;
    jpg.units_x = (jpg.width + 8 * jpg.h - 1) / (8 * jpg.h);
    jpg.units_y = (jpg.height + 8 * jpg.v - 1) / (8 * jpg.v);
    for (int i = 0; i < count; i++) {
        component_t *c = &jpg.part[i];
        c->across = ((jpg.width * c->h + jpg.h - 1) / jpg.h + 7) / 8;
        c->down   = ((jpg.height * c->v + jpg.v - 1) / jpg.v + 7) / 8;
        c->stride = jpg.units_x * c->h;
    }
    return 0;
}

/* --------------------------------------------------------------------------
 * JPEG: one block of 8 x 8 values
 * -------------------------------------------------------------------------- */
static void read_block(component_t *c, int16_t *block) {
    int bits = jpg_symbol(&jpg.dc[c->dc_codes]);
    if (bits > 15) bits = 15;
    c->dc   += jpg_number(bits);
    block[0] = (int16_t)c->dc;
    for (int i = 1; i < 64; i++) {
        int symbol = jpg_symbol(&jpg.ac[c->ac_codes]), size = symbol & 15;
        i += symbol >> 4;
        if (!size) {
            if (symbol >> 4 != 15) return;
            continue;
        }
        int value = jpg_number(size);
        if (i < 64) block[zigzag[i]] = (int16_t)value;
    }
}

static void read_first_dc(component_t *c, int16_t *block) {
    int bits = jpg_symbol(&jpg.dc[c->dc_codes]);
    if (bits > 15) bits = 15;
    c->dc   += jpg_number(bits);
    block[0] = (int16_t)(c->dc * (1 << jpg.low));
}

static void read_first_ac(component_t *c, int16_t *block) {
    if (jpg.empty_blocks) {
        jpg.empty_blocks--;
        return;
    }
    for (int i = jpg.first; i <= jpg.last; i++) {
        int symbol = jpg_symbol(&jpg.ac[c->ac_codes]), run = symbol >> 4, size = symbol & 15;
        if (!size && run < 15) {
            jpg.empty_blocks = (1 << run) - 1 + jpg_bits(run);
            return;
        }
        i += run;
        if (!size) continue;
        int value = jpg_number(size);
        if (i <= jpg.last) block[zigzag[i]] = (int16_t)(value * (1 << jpg.low));
    }
}

/* One more bit for a value that is not 0 */
static void refine(int16_t *value) {
    if (jpg_bits(1) && !(*value & 1 << jpg.low)) {
        *value = (int16_t)(*value + (*value > 0 ? 1 << jpg.low : -(1 << jpg.low)));
    }
}

static void read_more_ac(component_t *c, int16_t *block) {
    int i = jpg.first;
    if (!jpg.empty_blocks) {
        for (; i <= jpg.last; i++) {
            int symbol = jpg_symbol(&jpg.ac[c->ac_codes]), run = symbol >> 4, fresh = 0;
            if (jpg.failed) return;
            if (symbol & 15) {
                fresh = jpg_bits(1) ? 1 << jpg.low : -(1 << jpg.low);
            } else if (run < 15) {
                jpg.empty_blocks = (1 << run) + jpg_bits(run);
                break;
            }
            for (; i <= jpg.last; i++) {             /* skip `run` zeros */
                int16_t *value = &block[zigzag[i]];
                if (*value) refine(value);
                else if (run-- == 0) {
                    *value = (int16_t)fresh;
                    break;
                }
            }
        }
    }
    if (jpg.empty_blocks) {
        for (; i <= jpg.last; i++) {
            if (block[zigzag[i]]) refine(&block[zigzag[i]]);
        }
        jpg.empty_blocks--;
    }
}

static void read_any_block(component_t *c, int16_t *block) {
    if (!jpg.progressive) read_block(c, block);
    else if (jpg.first && jpg.high) read_more_ac(c, block);
    else if (jpg.first) read_first_ac(c, block);
    else if (!jpg.high) read_first_dc(c, block);
    else if (jpg_bits(1)) block[0] = (int16_t)(block[0] | 1 << jpg.low);
}

/* From frequencies to values, for 8 numbers that are `step` apart. The method
 * is by Loeffler, Ligtenberg and Moschytz; factors are times 4096. */
static void transform(const int *from, int *to, int step, int add, int shift) {
    int p2 = from[2 * step], p3 = from[6 * step];
    int p1 = (p2 + p3) * 2217;
    int t2 = p1 - p3 * 7567, t3 = p1 + p2 * 3135;
    int t0 = (from[0] + from[4 * step]) * 4096, t1 = (from[0] - from[4 * step]) * 4096;
    int x0 = t0 + t3 + add, x3 = t0 - t3 + add, x1 = t1 + t2 + add, x2 = t1 - t2 + add;

    t0 = from[7 * step];
    t1 = from[5 * step];
    t2 = from[3 * step];
    t3 = from[step];
    p3 = t0 + t2;
    int p4 = t1 + t3, p5 = (p3 + p4) * 4816;
    p1 = p5 - (t0 + t3) * 3685;
    p2 = p5 - (t1 + t2) * 10497;
    p3 *= -8034;
    p4 *= -1597;
    t3 = t3 * 6149 + p1 + p4;
    t2 = t2 * 12586 + p2 + p3;
    t1 = t1 * 8410 + p2 + p4;
    t0 = t0 * 1223 + p1 + p3;
    to[0]        = (x0 + t3) >> shift;
    to[7 * step] = (x0 - t3) >> shift;
    to[step]     = (x1 + t2) >> shift;
    to[6 * step] = (x1 - t2) >> shift;
    to[2 * step] = (x2 + t1) >> shift;
    to[5 * step] = (x2 - t1) >> shift;
    to[3 * step] = (x3 + t0) >> shift;
    to[4 * step] = (x3 - t0) >> shift;
}

static uint8_t to_byte(int value) {
    return (uint8_t)(value < 0 ? 0 : value > 255 ? 255 : value);
}

static void show_block(const int16_t *block, const uint16_t *quant, uint8_t *out, int stride) {
    int values[64], any = 0;
    for (int i = 0; i < 64; i++) {
        int value = block[i];
        if (value) {
            value *= quant[i];
            value = value > 8191 ? 8191 : value < -8192 ? -8192 : value;
            if (i) any = 1;
        }
        values[i] = value;
    }
    if (!any) {                          /* all the same */
        uint8_t value = to_byte(((values[0] + 4) >> 3) + 128);
        for (int y = 0; y < 8; y++) memset(out + y * stride, value, 8);
        return;
    }
    for (int x = 0; x < 8; x++) transform(values + x, values + x, 8, 512, 10);
    for (int y = 0; y < 8; y++) {
        int *row = values + y * 8;
        transform(row, row, 1, 65536 + (128 << 17), 17);
        for (int x = 0; x < 8; x++) out[y * stride + x] = to_byte(row[x]);
    }
}

/* --------------------------------------------------------------------------
 * JPEG: the picture
 * -------------------------------------------------------------------------- */

/* The first block of a row of units; without `keep_all` there is only one */
static int16_t *unit_row(const component_t *c, int unit_y) {
    size_t size = (size_t)c->stride * (size_t)c->v * 64;
    return c->blocks + (jpg.keep_all ? (size_t)unit_y * size : 0);
}

static void show_units(int unit_y) {
    for (int i = 0; i < jpg.count; i++) {
        component_t   *c = &jpg.part[i];
        const int16_t *block = unit_row(c, unit_y);
        for (int y = 0; y < c->v; y++) {
            for (int x = 0; x < c->stride; x++, block += 64) {
                show_block(block, jpg.quant[c->table], c->values + (y * c->stride * 8 + x) * 8,
                           c->stride * 8);
            }
        }
    }
    int top = unit_y * jpg.v * 8;
    for (int y = 0; y < jpg.v * 8 && top + y < jpg.height; y++) {
        const uint8_t *line[3] = {0};
        int step[3] = {0};
        for (int i = 0; i < jpg.count; i++) {
            const component_t *c = &jpg.part[i];
            line[i] = c->values + y * c->v / jpg.v * c->stride * 8;
            step[i] = c->h * 65536 / jpg.h;
        }
        for (int x = 0; x < jpg.width; x++) {
            int a = line[0][(uint32_t)(x * step[0]) >> 16];
            if (jpg.count == 1) {
                jpg.row[x] = rgb(a, a, a);
                continue;
            }
            int b = line[1][(uint32_t)(x * step[1]) >> 16], r = line[2][(uint32_t)(x * step[2]) >> 16];
            if (jpg.is_rgb) {
                jpg.row[x] = rgb(a, b, r);
                continue;
            }
            b -= 128;
            r -= 128;
            jpg.row[x] = rgb(to_byte(a + ((r * 91881 + 32768) >> 16)),
                             to_byte(a - ((b * 22554 + r * 46802 - 32768) >> 16)),
                             to_byte(a + ((b * 116130 + 32768) >> 16)));
        }
        image_row(jpg.row);
    }
}

/* Get memory once it is known whether all blocks have to be kept */
static int prepare_jpg(int in_this_scan) {
    if (jpg.row) return 0;
    jpg.keep_all = jpg.progressive || in_this_scan < jpg.count;
    jpg.row = malloc((size_t)jpg.width * sizeof(uint32_t));
    if (!jpg.row) return IMAGE_NO_MEMORY;
    for (int i = 0; i < jpg.count; i++) {
        component_t *c = &jpg.part[i];
        size_t blocks = (size_t)c->stride * (size_t)c->v, all = blocks * 64 * sizeof(int16_t);
        if (jpg.keep_all) all *= (size_t)jpg.units_y;
        c->values = malloc(blocks * 64);
        c->blocks = malloc(all);
        if (!c->values || !c->blocks) return IMAGE_NO_MEMORY;
        memset(c->blocks, 0, all);
    }
    return image_start(jpg.width, jpg.height);
}

/* At a restart mark, everything starts from zero */
static void restart(void) {
    jpg.bits = 0;
    jpg.bit_count = jpg.empty_blocks = 0;
    for (int i = 0; i < jpg.count; i++) jpg.part[i].dc = 0;
    while (jpg.end - jpg.at >= 2 && !(jpg.at[0] == 0xFF && jpg.at[1] != 0 && jpg.at[1] != 0xFF)) {
        jpg.at++;
    }
    if (jpg.end - jpg.at >= 2 && jpg.at[1] >= 0xD0 && jpg.at[1] <= 0xD7) jpg.at += 2;
}

/* The scan starts at `p`. Returns 0, 1 if the picture is complete, or an error. */
static int read_scan(const uint8_t *p, const uint8_t *body_end) {
    component_t *scan[3];
    int count = body_end - p > 0 ? p[0] : 0;
    if (!jpg.count || count < 1 || count > jpg.count || body_end - p < 4 + 2 * count) {
        return IMAGE_DAMAGED;
    }
    for (int i = 0; i < count; i++) {
        scan[i] = NULL;
        for (int k = 0; k < jpg.count; k++) {
            if (jpg.part[k].id == p[1 + i * 2]) scan[i] = &jpg.part[k];
        }
        if (!scan[i] || p[2 + i * 2] >> 4 > 3 || (p[2 + i * 2] & 15) > 3) return IMAGE_DAMAGED;
        scan[i]->dc_codes = p[2 + i * 2] >> 4;
        scan[i]->ac_codes = p[2 + i * 2] & 15;
        scan[i]->dc = 0;
    }
    p += 1 + 2 * count;
    jpg.first = p[0];
    jpg.last  = p[1];
    jpg.high  = p[2] >> 4;
    jpg.low   = p[2] & 15;
    if (jpg.progressive && (jpg.last > 63 || jpg.first > jpg.last || jpg.low > 13 ||
                            (jpg.first && count > 1))) return IMAGE_DAMAGED;
    int error = prepare_jpg(count);
    if (error < 0) return error;

    jpg.at        = body_end;
    jpg.bits      = 0;
    jpg.bit_count = jpg.empty_blocks = 0;
    int alone = count == 1 && jpg.keep_all;          /* then there are no units */
    int across = alone ? scan[0]->across : jpg.units_x;
    int down   = alone ? scan[0]->down : jpg.units_y;
    int until_restart = jpg.restart;
    for (int y = 0; y < down; y++) {
        for (int x = 0; x < across; x++) {
            if (jpg.restart && until_restart-- == 0) {
                restart();
                until_restart = jpg.restart - 1;
            }
            if (alone) {
                read_any_block(scan[0], scan[0]->blocks + (y * scan[0]->stride + x) * 64);
            }
            for (int i = 0; i < count && !alone; i++) {
                component_t *c = scan[i];
                int16_t *blocks = unit_row(c, y);
                for (int k = 0; k < c->h * c->v; k++) {
                    read_any_block(c, blocks + (k / c->h * c->stride + x * c->h + k % c->h) * 64);
                }
            }
            if (jpg.failed) return IMAGE_DAMAGED;
        }
        if (jpg.keep_all) continue;
        show_units(y);
        for (int i = 0; i < jpg.count; i++) {
            component_t *c = &jpg.part[i];
            memset(c->blocks, 0, (size_t)c->stride * (size_t)c->v * 64 * sizeof(int16_t));
        }
    }
    return !jpg.keep_all;
}

static int read_jpg(const uint8_t *data, size_t size) {
    const uint8_t *at = data + 2;
    int scans = 0;
    memset(&jpg, 0, sizeof(jpg));
    jpg.end = data + size;
    for (;;) {
        while (jpg.end - at >= 2 && !(at[0] == 0xFF && at[1] != 0 && at[1] != 0xFF)) at++;
        if (jpg.end - at < 2 || at[1] == 0xD9) break;
        int mark = at[1];
        at += 2;
        if (mark == 0x01 || (mark >= 0xD0 && mark <= 0xD8)) continue;       /* nothing in it */
        if (jpg.end - at < 2 || big16(at) < 2 || big16(at) > (uint32_t)(jpg.end - at)) break;
        const uint8_t *body = at + 2, *body_end = at + big16(at);
        int status = 0;
        if (mark == 0xC4) status = read_huffman(body, body_end);
        else if (mark == 0xDB) status = read_quant(body, body_end);
        else if (mark == 0xDD && body_end - body >= 2) jpg.restart = (int)big16(body);
        else if (mark == 0xE1) read_exif(body, body_end);
        else if (mark == 0xEE && body_end - body >= 12 && memcmp(body, "Adobe", 5) == 0) {
            jpg.is_rgb = body[11] == 0;
        } else if (mark >= 0xC0 && mark <= 0xC2) {
            jpg.progressive = mark == 0xC2;
            status = read_frame(body, body_end);
        } else if (mark >= 0xC3 && mark <= 0xCF && mark != 0xC8 && mark != 0xCC) {
            status = IMAGE_SPECIAL;
        } else if (mark == 0xDA) {
            status = read_scan(body, body_end);
            if (status > 0) return 0;
            scans++;
            body_end = jpg.at;
        }
        if (status < 0) return status;
        at = body_end;
    }
    if (!scans) return IMAGE_DAMAGED;
    for (int y = 0; y < jpg.units_y; y++) show_units(y);
    return 0;
}

static int free_jpg(void) {
    int turns = jpg.turns;
    free(jpg.row);
    for (int i = 0; i < 3; i++) {
        free(jpg.part[i].blocks);
        free(jpg.part[i].values);
    }
    memset(&jpg, 0, sizeof(jpg));
    return turns;
}

/* --------------------------------------------------------------------------
 * All kinds
 * -------------------------------------------------------------------------- */
int image_read(const uint8_t *data, size_t size, image_t *image) {
    int error = IMAGE_UNKNOWN, turns = 0;
    memset(image, 0, sizeof(*image));
    result = image;
    sums   = NULL;
    if (size >= 8 && memcmp(data, "\x89PNG\r\n\x1A\n", 8) == 0) {
        error = read_png(data, size);
        free_png();
    } else if (size >= 3 && memcmp(data, "\xFF\xD8\xFF", 3) == 0) {
        error = read_jpg(data, size);
        turns = free_jpg();
    } else if (size >= 2 && memcmp(data, "BM", 2) == 0) {
        error = read_bmp(data, size);
    }
    free(sums);
    for (int i = 0; i < turns && error == 0; i++) error = image_rotate(image);
    if (error < 0) {
        free(image->pixels);
        image->pixels = NULL;
    }
    return error;
}

/* --------------------------------------------------------------------------
 * Using them
 * -------------------------------------------------------------------------- */
uint32_t image_average(const image_t *image, int x1, int x2, int y1, int y2) {
    uint32_t red = 0, green = 0, blue = 0, pixels = (uint32_t)((x2 - x1) * (y2 - y1));
    for (int y = y1; y < y2; y++) {
        const uint32_t *p = image->pixels + y * image->width;
        for (int x = x1; x < x2; x++) {
            red   += p[x] >> 16;
            green += p[x] >> 8 & 0xFF;
            blue  += p[x] & 0xFF;
        }
    }
    return red / pixels << 16 | green / pixels << 8 | blue / pixels;
}

/* `part` of 256 parts of `b`, the rest of `a` */
static uint32_t mix(uint32_t a, uint32_t b, uint32_t part) {
    uint32_t red_blue = ((a & 0xFF00FF) * (256 - part) + (b & 0xFF00FF) * part) >> 8 & 0xFF00FF;
    uint32_t green    = ((a & 0x00FF00) * (256 - part) + (b & 0x00FF00) * part) >> 8 & 0x00FF00;
    return red_blue | green;
}

/* Between the pixels around (x, y), which are times 256 */
static uint32_t between(const image_t *image, uint32_t x, uint32_t y) {
    const uint32_t *p = image->pixels + (int)(y / 256) * image->width + x / 256;
    int right = (int)(x / 256) + 1 < image->width ? 1 : 0;
    int below = (int)(y / 256) + 1 < image->height ? image->width : 0;
    return mix(mix(p[0], p[right], x % 256), mix(p[below], p[below + right], x % 256), y % 256);
}

uint32_t *image_cover(const image_t *image, int width, int height) {
    uint32_t *pixels = malloc((size_t)width * (size_t)height * sizeof(uint32_t));
    if (!pixels) return NULL;

    /* The largest part of the picture with the wanted proportions */
    uint32_t w = (uint32_t)image->width, h = (uint32_t)image->height;
    uint32_t to_w = (uint32_t)width, to_h = (uint32_t)height;
    if (w * to_h > h * to_w) w = h * to_w / to_h;
    else h = w * to_h / to_w;
    if (!w) w = 1;
    if (!h) h = 1;
    uint32_t left = ((uint32_t)image->width - w) / 2, top = ((uint32_t)image->height - h) / 2;

    uint32_t *to = pixels;
    for (uint32_t y = 0; y < to_h; y++) {
        uint32_t y1 = y * h / to_h, y2 = (y + 1) * h / to_h;
        for (uint32_t x = 0; x < to_w; x++) {
            if (w < to_w) {
                *to++ = between(image, left * 256 + x * w * 256 / to_w, top * 256 + y * h * 256 / to_h);
                continue;
            }
            uint32_t x1 = x * w / to_w, x2 = (x + 1) * w / to_w;
            *to++ = image_average(image, (int)(left + x1), (int)(left + x2), (int)(top + y1),
                                  (int)(top + (y2 > y1 ? y2 : y1 + 1)));
        }
    }
    return pixels;
}

#define BMP_HEADER 54

static void put_little32(uint8_t *p, uint32_t value) {
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(value >> (8 * i));
}

uint8_t *image_to_bmp(const uint32_t *pixels, int width, int height, size_t *size) {
    size_t   row  = ((size_t)width * 3 + 3) / 4 * 4;
    uint8_t *data = malloc(BMP_HEADER + row * (size_t)height);
    if (!data) return NULL;
    *size = BMP_HEADER + row * (size_t)height;
    memset(data, 0, BMP_HEADER);
    data[0] = 'B';
    data[1] = 'M';
    put_little32(data + 2, *size);
    put_little32(data + 10, BMP_HEADER);
    put_little32(data + 14, 40);                 /* size of the second header */
    put_little32(data + 18, (uint32_t)width);
    put_little32(data + 22, (uint32_t)height);
    data[26] = 1;
    data[28] = 24;                               /* bits per pixel */
    put_little32(data + 34, row * (size_t)height);

    for (int y = 0; y < height; y++) {           /* the last row comes first */
        const uint32_t *from = pixels + (height - 1 - y) * width;
        uint8_t *to = data + BMP_HEADER + (size_t)y * row;
        for (int x = 0; x < width; x++) {
            *to++ = (uint8_t)from[x];
            *to++ = (uint8_t)(from[x] >> 8);
            *to++ = (uint8_t)(from[x] >> 16);
        }
        for (size_t i = (size_t)width * 3; i < row; i++) *to++ = 0;
    }
    return data;
}
