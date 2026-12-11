/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Progress bar math, pure C (no Zephyr headers) so it builds on the host for
 * tests. Progress is in tenths of a percent, 0-1000.
 */
#ifndef PROGRESS_H_
#define PROGRESS_H_

#include <stddef.h>
#include <stdint.h>

#define PROGRESS_MAX 1000

/*
 * Level (0-255) of LED p of n at `tenths` progress: the bar covers
 * tenths × n / 1000 LEDs, so the LED at its edge glows by the fraction it
 * covers (30 % of 8 LEDs: two full, the third at 0.4).
 */
uint8_t progress_level(uint32_t p, uint32_t n, uint32_t tenths);

/* The LED at the bar's end (it pulses while the work runs), or -1 when the bar
 * is empty or full: so 99.9 % and 100 % look different. */
int progress_head(uint32_t n, uint32_t tenths);

/* "42", "42.5" (more decimals ignored) → tenths; -EINVAL outside 0-100 or not a number. */
int progress_parse(const char *s, size_t len, uint16_t *out);

/* 425 → "42.5", 1000 → "100". */
int progress_format(char *buf, size_t size, uint16_t tenths);

#endif
