/* ============================================================================
 * kernel/rtc.c — CMOS Real-Time Clock Driver
 *
 * Purpose : Reads the date and time from the CMOS clock through ports 0x70
 *           (register select) and 0x71 (data). The clock is expected to be in
 *           UTC, as in QEMU; the time zone comes from the settings.
 * ============================================================================ */

#include "../include/rtc.h"
#include "../include/memory.h"  /* memcmp */
#include "../include/pic.h"     /* inb / outb */
#include "../include/settings.h"

#define CMOS_ADDRESS  0x70
#define CMOS_DATA     0x71

/* CMOS register numbers */
#define RTC_SECOND    0x00
#define RTC_MINUTE    0x02
#define RTC_HOUR      0x04
#define RTC_DAY       0x07
#define RTC_MONTH     0x08
#define RTC_YEAR      0x09
#define RTC_STATUS_A  0x0A
#define RTC_STATUS_B  0x0B

#define STATUS_A_UPDATING  0x80   /* clock is mid-update, values unreliable */
#define STATUS_B_24_HOUR   0x02
#define STATUS_B_BINARY    0x04   /* clear = values are BCD */
#define HOUR_PM            0x80   /* PM flag in 12-hour mode */

#define RTC_MAX_TRIES  1000000    /* give up rather than hang on bad hardware */

static uint8_t cmos_read(uint8_t reg) {
    outb(CMOS_ADDRESS, reg);
    return inb(CMOS_DATA);
}

static uint8_t bcd_to_binary(uint8_t v) {
    return (uint8_t)((v >> 4) * 10 + (v & 0x0F));
}

/* Take one raw snapshot. Returns -1 if the clock never leaves its update. */
static int read_raw(uint8_t raw[6]) {
    int tries = RTC_MAX_TRIES;
    while (cmos_read(RTC_STATUS_A) & STATUS_A_UPDATING) {
        if (--tries == 0) return -1;
    }
    raw[0] = cmos_read(RTC_SECOND);
    raw[1] = cmos_read(RTC_MINUTE);
    raw[2] = cmos_read(RTC_HOUR);
    raw[3] = cmos_read(RTC_DAY);
    raw[4] = cmos_read(RTC_MONTH);
    raw[5] = cmos_read(RTC_YEAR);
    return 0;
}

static int days_in_month(int year, int month) {
    if (month == 2) return year % 4 == 0 && (year % 100 || year % 400 == 0) ? 29 : 28;
    return month == 4 || month == 6 || month == 9 || month == 11 ? 30 : 31;
}

/* Less than a day, forwards or backwards */
static void add_minutes(rtc_time_t *t, int minutes) {
    int day = t->day, month = t->month, year = t->year;
    minutes += t->hour * 60 + t->minute;
    if (minutes < 0) {
        minutes += 24 * 60;
        if (--day == 0) {
            if (--month == 0) {
                month = 12;
                year--;
            }
            day = days_in_month(year, month);
        }
    } else if (minutes >= 24 * 60) {
        minutes -= 24 * 60;
        if (++day > days_in_month(year, month)) {
            day = 1;
            if (++month > 12) {
                month = 1;
                year++;
            }
        }
    }
    t->hour   = (uint8_t)(minutes / 60);
    t->minute = (uint8_t)(minutes % 60);
    t->day    = (uint8_t)day;
    t->month  = (uint8_t)month;
    t->year   = (uint16_t)year;
}

int rtc_read(rtc_time_t *out) {
    uint8_t raw[6], check[6];

    /* An update can start between two register reads, so only trust a
     * snapshot that comes out the same twice in a row. */
    int stable = 0;
    for (int i = 0; i < 5 && !stable; i++) {
        if (read_raw(raw) < 0 || read_raw(check) < 0) return -1;
        stable = (memcmp(raw, check, sizeof(raw)) == 0);
    }
    if (!stable) return -1;

    uint8_t status_b = cmos_read(RTC_STATUS_B);
    int pm = !(status_b & STATUS_B_24_HOUR) && (raw[2] & HOUR_PM);
    if (!(status_b & STATUS_B_24_HOUR)) raw[2] &= (uint8_t)~HOUR_PM;

    if (!(status_b & STATUS_B_BINARY)) {
        for (int i = 0; i < 6; i++) raw[i] = bcd_to_binary(raw[i]);
    }
    if (!(status_b & STATUS_B_24_HOUR)) {
        raw[2] = (uint8_t)(raw[2] % 12 + (pm ? 12 : 0));
    }

    out->second = raw[0];
    out->minute = raw[1];
    out->hour   = raw[2];
    out->day    = raw[3];
    out->month  = raw[4];
    out->year   = (uint16_t)(2000 + raw[5]);   /* the clock stores two digits */
    add_minutes(out, settings.time_zone);
    return 0;
}

uint32_t rtc_packed(void) {
    rtc_time_t t;
    if (rtc_read(&t) < 0) return 0;
    return PACK_TIME(t.year, t.month, t.day, t.hour, t.minute, t.second);
}
