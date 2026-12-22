/* ============================================================================
 * include/rtc.h — CMOS Real-Time Clock Interface
 *
 * Purpose : Reads the current date and time from the battery-backed clock.
 *           QEMU keeps this clock in UTC by default.
 *           The result is in the time zone the user has chosen.
 * ============================================================================ */

#ifndef RTC_H
#define RTC_H

#include "syscall.h"     /* rtc_time_t */

/* Read the clock. Returns 0 on success, -1 if no stable reading was possible. */
int rtc_read(rtc_time_t *out);

/* Now, in the form of PACK_TIME; 0 if the clock cannot be read */
uint32_t rtc_packed(void);

#endif /* RTC_H */
