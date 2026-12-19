/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Effect engine of led.c: what each pixel shows, from the effect's own state
 * (struct fx) and its clock. No kernel or driver calls, so the unit tests
 * run it on native_sim for any strip length.
 */
#ifndef LED_FX_H_
#define LED_FX_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <zephyr/drivers/led_strip.h>

#include "app.h"

enum {
	FX_NONE,
	FX_RAINBOW,
	FX_BREATHE,
	FX_CHASE,
	FX_FIRE,
	FX_CANDLE,
	FX_STROBE,
	FX_TWINKLE,
	/* v0.13.0: appended, so stored indices keep their meaning */
	FX_COMET,
	FX_THEATER,
	FX_SCANNER,
	FX_WIPE,
	FX_METEOR,
	FX_CYCLE,
	FX_AURORA,
	FX_GRADIENT,
	FX_LAVA,
	FX_SUNRISE,
	FX_SUNSET,
	FX_POLICE,
	FX_SPARKLE,
	FX_HEARTBEAT,
	/* v0.16.0 */
	FX_PROGRESS,
	FX_COUNT,
};

#define FX_METEORS 4

/* What is shown: color and brightness, brightness 0 when off. */
struct shown {
	uint8_t r, g, b, bri;
};

/* One effect run. led.c sets n and effect before each frame. */
struct fx {
	uint32_t n;    /* LEDs in use, 1..LED_COUNT_MAX */
	uint8_t effect;
	uint32_t t;    /* effect time in ms, speed applied */
	uint32_t step; /* time steps done (FX_TICK_MS each) */
	uint16_t head; /* Comet, Scanner: last head position */
	int16_t meteor[FX_METEORS]; /* head positions, -1 = none */
	uint16_t prog; /* Progress: where the bar stands now, tenths of % */
	uint32_t rng;  /* xorshift32 state, never 0 */
	uint8_t heat[LED_COUNT_MAX]; /* per-pixel effect state */
};

#define FX_TICK_MS 30
/* Sunrise and Sunset last this long at speed 100 %. */
#define FX_DAWN_MS 600000U

/* Start the effect over (keeps n, effect, prog and rng). */
void fx_reset(struct fx *f);
/* Once per frame, before the pixels: time steps and moving heads. */
void fx_frame(struct fx *f);
/* Pixel p (0..n-1 along the strip) at effect time t: its color and level 0-255. */
void fx_pixel(const struct fx *f, size_t p, uint32_t t, const struct shown *base,
	      struct led_rgb *c, uint8_t *level);
/* Color × level × brightness, gamma, then the output cap (percent): LED duty. */
uint8_t fx_out(uint8_t c, uint8_t level, uint8_t bri, uint8_t max_pct);

/* Color between a and b at p/1024, the short way round the hue wheel. */
struct led_rgb fx_blend(const struct shown *a, const struct shown *b, uint32_t p);
uint8_t fx_lerp8(uint8_t a, uint8_t b, uint32_t p1024);

/* Flash (HA's "flash", Identify): lit and dark for FX_FLASH_HALF_MS each. */
#define FX_FLASH_HALF_MS  500
#define FX_FLASH_SHORT_MS 2000  /* HA's flash_time_short default */
#define FX_FLASH_LONG_MS  10000 /* HA's flash_time_long default */
/* "short" or "long" → ms, else -EINVAL. */
int fx_flash_parse(const char *s);
/* `elapsed` ms into a flash of `ms`: 1 lit, 0 dark, -1 over. */
int fx_flash_lit(uint32_t elapsed, uint32_t ms);

/*
 * LEDs the frame code drives for a configured count: app/led_count clamped to
 * 1..LED_COUNT_MAX, so a torn or out-of-range value never indexes past the strip.
 */
uint16_t led_count_used(uint16_t cfg);

#endif
