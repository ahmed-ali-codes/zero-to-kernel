/* ============================================================================
 * include/rtc.h — CMOS Real-Time Clock Interface
 *
 * Purpose : Reads the current date and time from the battery-backed clock.
 *           QEMU keeps this clock in UTC by default.
 * ============================================================================ */

#ifndef RTC_H
#define RTC_H

#include <stdint.h>

typedef struct {
    uint16_t year;      /* full year, e.g. 2026 */
    uint8_t  month;     /* 1-12 */
    uint8_t  day;       /* 1-31 */
    uint8_t  hour;      /* 0-23 */
    uint8_t  minute;    /* 0-59 */
    uint8_t  second;    /* 0-59 */
} rtc_time_t;

/* Read the clock. Returns 0 on success, -1 if no stable reading was possible. */
int rtc_read(rtc_time_t *out);

#endif /* RTC_H */
