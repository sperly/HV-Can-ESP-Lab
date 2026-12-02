#include "clock.h"

#include <stdio.h>
#include <sys/time.h>
#include <time.h>

#include "esp_timer.h"

/* 2020-01-01 00:00:00 UTC. Earlier values are the unset epoch. */
#define CLOCK_SET_SEC 1577836800LL

static uint32_t s_generation;

bool clock_is_set(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return tv.tv_sec >= CLOCK_SET_SEC;
}

uint32_t clock_generation(void)
{
    return s_generation;
}

int clock_days_in_month(int year, int month)
{
    static const uint8_t days[] = {0, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month < 1 || month > 12) {
        return 30;
    }
    if (month == 2 && ((year % 4 == 0 && year % 100 != 0) || (year % 400 == 0))) {
        return 29;
    }
    return days[month];
}

void clock_now(clock_parts_t *out)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    struct tm t;
    gmtime_r(&tv.tv_sec, &t);
    out->year = t.tm_year + 1900;
    out->month = t.tm_mon + 1;
    out->day = t.tm_mday;
    out->hour = t.tm_hour;
    out->min = t.tm_min;
    out->sec = t.tm_sec;
}

/* Howard Hinnant's civil-from-days, inverted. days=0 is 1970-01-01. */
static int64_t parts_to_unix(const clock_parts_t *p)
{
    int y = p->year;
    int m = p->month;
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153u * (unsigned)(m + (m > 2 ? -3 : 9)) + 2u) / 5u + (unsigned)p->day - 1u;
    const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    const int64_t days = (int64_t)era * 146097 + (int64_t)doe - 719468;
    return days * 86400 + (int64_t)p->hour * 3600 + (int64_t)p->min * 60 + p->sec;
}

bool clock_set(const clock_parts_t *parts)
{
    if (parts->year < CLOCK_YEAR_MIN || parts->year > CLOCK_YEAR_MAX) {
        return false;
    }
    if (parts->month < 1 || parts->month > 12) {
        return false;
    }
    if (parts->day < 1 || parts->day > clock_days_in_month(parts->year, parts->month)) {
        return false;
    }
    if (parts->hour < 0 || parts->hour > 23 || parts->min < 0 || parts->min > 59 ||
        parts->sec < 0 || parts->sec > 59) {
        return false;
    }

    struct timeval tv = {
        .tv_sec = (time_t)parts_to_unix(parts),
        .tv_usec = 0,
    };
    if (settimeofday(&tv, NULL) != 0) {
        return false;
    }
    s_generation++;
    return true;
}

/* Map a capture timestamp (esp_timer domain) onto the wall clock. */
static void frame_wall(uint64_t timestamp_us, time_t *sec, int *usec)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    int64_t now_us = (int64_t)tv.tv_sec * 1000000LL + (int64_t)tv.tv_usec;
    int64_t at_us = now_us - esp_timer_get_time() + (int64_t)timestamp_us;
    if (at_us < 0) {
        at_us = 0;
    }
    *sec = (time_t)(at_us / 1000000LL);
    *usec = (int)(at_us % 1000000LL);
}

void clock_format_short(uint64_t timestamp_us, char *buf, size_t len)
{
    if (!clock_is_set()) {
        uint32_t sec = (uint32_t)(timestamp_us / 1000000ULL);
        snprintf(buf, len, "%02lu:%02lu.%01lu",
                 (unsigned long)((sec / 60) % 60),
                 (unsigned long)(sec % 60),
                 (unsigned long)((timestamp_us / 100000ULL) % 10));
        return;
    }
    time_t sec = 0;
    int usec = 0;
    frame_wall(timestamp_us, &sec, &usec);
    struct tm t;
    gmtime_r(&sec, &t);
    snprintf(buf, len, "%02d:%02d:%02d", t.tm_hour, t.tm_min, t.tm_sec);
}

void clock_format_full(uint64_t timestamp_us, char *buf, size_t len)
{
    if (!clock_is_set()) {
        snprintf(buf, len, "%llu.%06llu",
                 (unsigned long long)(timestamp_us / 1000000ULL),
                 (unsigned long long)(timestamp_us % 1000000ULL));
        return;
    }
    time_t sec = 0;
    int usec = 0;
    frame_wall(timestamp_us, &sec, &usec);
    struct tm t;
    gmtime_r(&sec, &t);
    snprintf(buf, len, "%04d-%02d-%02d %02d:%02d:%02d.%06d",
             t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
             t.tm_hour, t.tm_min, t.tm_sec, usec);
}
