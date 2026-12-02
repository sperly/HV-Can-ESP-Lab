#pragma once

#include <stdbool.h>
#include <stdint.h>

/* The time you enter is the time that is shown. There is no timezone. */

#define CLOCK_YEAR_MIN 2020
#define CLOCK_YEAR_MAX 2099

typedef struct {
    int year;
    int month; /* 1-12 */
    int day;   /* 1-31 */
    int hour;  /* 0-23 */
    int min;
    int sec;
} clock_parts_t;

/* True once the clock has been set to year CLOCK_YEAR_MIN or later. */
bool clock_is_set(void);

/* Bumps each time clock_set() succeeds, so the log can redraw. */
uint32_t clock_generation(void);

int clock_days_in_month(int year, int month);

void clock_now(clock_parts_t *out);
bool clock_set(const clock_parts_t *parts);

/* Screen token: "HH:MM:SS" once set, otherwise minutes since boot "MM:SS.t". */
void clock_format_short(uint64_t timestamp_us, char *buf, size_t len);

/* Serial token: "YYYY-MM-DD HH:MM:SS.uuuuuu" once set, otherwise "sec.usec" since boot. */
void clock_format_full(uint64_t timestamp_us, char *buf, size_t len);
