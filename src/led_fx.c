/* SPDX-License-Identifier: Apache-2.0 */
/* Effect engine of led.c (see led_fx.h). */
#include <errno.h>
#include <string.h>
#include <zephyr/sys/util.h>

#include "led_fx.h"
#include "progress.h"

/* Gamma 2.2: perceived level (0-255) → LED duty. Non-zero stays non-zero. */
static const uint8_t gamma8[256] = {
	0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
	1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 2, 2,
	3, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 6, 6, 6,
	6, 7, 7, 7, 8, 8, 8, 9, 9, 9, 10, 10, 11, 11, 11, 12,
	12, 13, 13, 13, 14, 14, 15, 15, 16, 16, 17, 17, 18, 18, 19, 19,
	20, 20, 21, 22, 22, 23, 23, 24, 25, 25, 26, 26, 27, 28, 28, 29,
	30, 30, 31, 32, 33, 33, 34, 35, 35, 36, 37, 38, 39, 39, 40, 41,
	42, 43, 43, 44, 45, 46, 47, 48, 49, 49, 50, 51, 52, 53, 54, 55,
	56, 57, 58, 59, 60, 61, 62, 63, 64, 65, 66, 67, 68, 69, 70, 71,
	73, 74, 75, 76, 77, 78, 79, 81, 82, 83, 84, 85, 87, 88, 89, 90,
	91, 93, 94, 95, 97, 98, 99, 100, 102, 103, 105, 106, 107, 109, 110, 111,
	113, 114, 116, 117, 119, 120, 121, 123, 124, 126, 127, 129, 130, 132, 133, 135,
	137, 138, 140, 141, 143, 145, 146, 148, 149, 151, 153, 154, 156, 158, 159, 161,
	163, 165, 166, 168, 170, 172, 173, 175, 177, 179, 181, 182, 184, 186, 188, 190,
	192, 194, 196, 197, 199, 201, 203, 205, 207, 209, 211, 213, 215, 217, 219, 221,
	223, 225, 227, 229, 231, 234, 236, 238, 240, 242, 244, 246, 248, 251, 253, 255,
};

static uint8_t rand8(struct fx *f)
{
	/* xorshift32: cheap, good enough for flicker */
	f->rng ^= f->rng << 13;
	f->rng ^= f->rng >> 17;
	f->rng ^= f->rng << 5;
	return (uint8_t)f->rng;
}

void fx_reset(struct fx *f)
{
	f->t = 0;
	f->step = 0;
	f->head = 0;
	memset(f->heat, 0, sizeof(f->heat));
	for (int m = 0; m < FX_METEORS; m++) {
		f->meteor[m] = -1;
	}
}

uint8_t fx_lerp8(uint8_t a, uint8_t b, uint32_t p1024)
{
	return (uint8_t)(a + (((int32_t)b - a) * (int32_t)p1024) / 1024);
}

#define HUE_MAX 1536 /* 6 sectors of 256 */

struct hsv {
	int32_t h; /* 0..HUE_MAX-1 */
	uint8_t s, v;
};

static struct hsv rgb_to_hsv(uint8_t r, uint8_t g, uint8_t b)
{
	uint8_t max = MAX(r, MAX(g, b));
	uint8_t min = MIN(r, MIN(g, b));
	int32_t d = max - min;
	struct hsv o = {.v = max};

	if (d == 0) {
		return o; /* grey: no hue, no saturation */
	}
	o.s = (uint8_t)(d * 255 / max);
	if (max == r) {
		o.h = (g - b) * 256 / d;
	} else if (max == g) {
		o.h = 512 + (b - r) * 256 / d;
	} else {
		o.h = 1024 + (r - g) * 256 / d;
	}
	if (o.h < 0) {
		o.h += HUE_MAX;
	}
	return o;
}

static struct led_rgb hsv_to_rgb(int32_t h, uint8_t s, uint8_t v)
{
	uint32_t f = (uint32_t)h % 256;
	uint8_t p = (uint8_t)(v * (255 - s) / 255);
	uint8_t q = (uint8_t)(v * (255 - s * f / 255) / 255);
	uint8_t t = (uint8_t)(v * (255 - s * (255 - f) / 255) / 255);

	switch (((uint32_t)h / 256) % 6) {
	case 0:
		return (struct led_rgb){.r = v, .g = t, .b = p};
	case 1:
		return (struct led_rgb){.r = q, .g = v, .b = p};
	case 2:
		return (struct led_rgb){.r = p, .g = v, .b = t};
	case 3:
		return (struct led_rgb){.r = p, .g = q, .b = v};
	case 4:
		return (struct led_rgb){.r = t, .g = p, .b = v};
	default:
		return (struct led_rgb){.r = v, .g = p, .b = q};
	}
}

/* Hue 0-255 at full saturation and value. */
static struct led_rgb hue(uint8_t h)
{
	return hsv_to_rgb((int32_t)h * HUE_MAX / 256, 255, 255);
}

/* Color between `a` and `b` at p/1024, through HSV. */
struct led_rgb fx_blend(const struct shown *a, const struct shown *b, uint32_t p)
{
	struct hsv x = rgb_to_hsv(a->r, a->g, a->b);
	struct hsv y = rgb_to_hsv(b->r, b->g, b->b);

	/* Black has no hue or saturation, grey no hue: take the other end's. */
	if (x.v == 0) {
		x.s = y.s;
	}
	if (y.v == 0) {
		y.s = x.s;
	}
	if (x.s == 0) {
		x.h = y.h;
	}
	if (y.s == 0) {
		y.h = x.h;
	}
	int32_t dh = y.h - x.h;

	if (dh > HUE_MAX / 2) {
		dh -= HUE_MAX;
	} else if (dh < -HUE_MAX / 2) {
		dh += HUE_MAX;
	}
	int32_t h = (x.h + dh * (int32_t)p / 1024 + HUE_MAX) % HUE_MAX;

	return hsv_to_rgb(h, fx_lerp8(x.s, y.s, p), fx_lerp8(x.v, y.v, p));
}

/* Sine 0-255 over one turn of x (0-255); a parabola is close enough for light. */
static uint8_t sin8(uint32_t x)
{
	uint32_t h = x & 127;
	uint32_t y = h * (128 - h) * 127 / 4096;

	return (uint8_t)((x & 128) ? 127 - y : 128 + y);
}

static struct led_rgb mix(struct led_rgb a, struct led_rgb b, uint32_t p1024)
{
	return (struct led_rgb){
		.r = fx_lerp8(a.r, b.r, p1024), .g = fx_lerp8(a.g, b.g, p1024), .b = fx_lerp8(a.b, b.b, p1024),
	};
}

/* Dawn color at q/1024: deep red → orange → warm white. */
static struct led_rgb dawn(uint32_t q)
{
	static const struct led_rgb red = {.r = 255, .g = 12, .b = 0};
	static const struct led_rgb orange = {.r = 255, .g = 90, .b = 10};
	static const struct led_rgb warm = {.r = 255, .g = 180, .b = 110};

	return q < 512 ? mix(red, orange, q * 2) : mix(orange, warm, (q - 512) * 2);
}

/* Heat along the path from `from` to `to` (inclusive, the short way unless `wrap`). */
static void paint(struct fx *f, uint32_t from, uint32_t to, bool wrap)
{
	if (wrap && to < from) {
		paint(f, from, f->n - 1U, false);
		from = 0;
	}
	for (uint32_t k = MIN(from, to); k <= MAX(from, to) && k < f->n; k++) {
		f->heat[k] = 255;
	}
}

/* Time-stepped effects: advance their state by one step (FX_TICK_MS of effect time). */
static void effect_step(struct fx *f)
{
	switch (f->effect) {
	case FX_FIRE:
		for (size_t p = 0; p < f->n; p++) {
			f->heat[p] = (uint8_t)((f->heat[p] * 3 + 90 + rand8(f) % 166) / 4);
		}
		break;
	case FX_CANDLE:
		for (size_t p = 0; p < f->n; p++) {
			f->heat[p] = (uint8_t)((f->heat[p] * 7 + 170 + rand8(f) % 86) / 8);
		}
		break;
	case FX_TWINKLE:
		for (size_t p = 0; p < f->n; p++) {
			f->heat[p] = (uint8_t)(f->heat[p] * 7 / 8);
			if (rand8(f) < 6) {
				f->heat[p] = 255;
			}
		}
		break;
	case FX_SPARKLE:
		for (size_t p = 0; p < f->n; p++) {
			f->heat[p] = (uint8_t)(f->heat[p] / 2);
			if (rand8(f) < 2) {
				f->heat[p] = 255;
			}
		}
		break;
	case FX_COMET: /* long tail that frays */
		for (size_t p = 0; p < f->n; p++) {
			f->heat[p] = (uint8_t)(f->heat[p] * (rand8(f) < 64 ? 6 : 7) / 8);
		}
		break;
	case FX_SCANNER: /* short tail */
		for (size_t p = 0; p < f->n; p++) {
			f->heat[p] = (uint8_t)(f->heat[p] / 2);
		}
		break;
	case FX_METEOR: {
		uint32_t v = MAX(1U, f->n / 60); /* pixels per step */

		for (size_t p = 0; p < f->n; p++) {
			if (rand8(f) < 128) {
				f->heat[p] = (uint8_t)(f->heat[p] * 3 / 4);
			}
		}
		for (int m = 0; m < FX_METEORS; m++) {
			if (f->meteor[m] < 0) {
				if (rand8(f) < 3) {
					f->meteor[m] = 0;
					f->heat[0] = 255;
				}
				continue;
			}
			uint32_t from = (uint32_t)f->meteor[m], to = from + v;

			paint(f, from, MIN(to, f->n - 1), false);
			f->meteor[m] = to < f->n ? (int16_t)to : -1;
		}
		break;
	}
	default:
		break;
	}
}

/* Once per frame, before the pixels: steps and moving heads. */
void fx_frame(struct fx *f)
{
	uint32_t steps = f->t / FX_TICK_MS - f->step;

	f->step += steps;
	for (uint32_t k = 0; k < MIN(steps, 8U); k++) {
		effect_step(f);
	}
	if (f->effect == FX_COMET) {
		uint32_t period = CLAMP(f->n * 25, 1500U, 6000U);
		uint32_t h = (uint32_t)((uint64_t)(f->t % period) * f->n / period);

		paint(f, f->head, h, true);
		f->head = (uint16_t)h;
	} else if (f->effect == FX_SCANNER) {
		uint32_t span = MAX(2 * (f->n - 1), 1U);
		uint32_t period = CLAMP(f->n * 40, 1500U, 5000U);
		uint32_t x = (uint32_t)((uint64_t)(f->t % period) * span / period);
		uint32_t h = x < f->n ? x : span - x;

		paint(f, f->head, h, false);
		f->head = (uint16_t)h;
	}
}

/* Heartbeat pulse: fast rise, slower fall; x in ms from its start. */
static uint32_t pulse(int32_t x, uint32_t amp)
{
	if (x < 0 || x >= 250) {
		return 0;
	}
	return x < 40 ? amp * x / 40 : amp * (250 - x) / 210;
}

/* One pixel of the effect at position p along the strip: its color and level (0-255). */
void fx_pixel(const struct fx *f, size_t p, uint32_t t, const struct shown *base,
	      struct led_rgb *c, uint8_t *level)
{
	const struct led_rgb b = {.r = base->r, .g = base->g, .b = base->b};

	*c = b;
	*level = 255;

	switch (f->effect) {
	case FX_RAINBOW: /* hue wheel, one turn every ~4 s, spread along the strip */
		*c = hue((uint8_t)(t / 16 + p * 256 / f->n));
		break;
	case FX_BREATHE: { /* 4 s period, eased so it lingers when dim */
		uint32_t ph = t % 4000;
		uint32_t tri = ph < 2000 ? ph * 255 / 2000 : (4000 - ph) * 255 / 2000;

		*level = (uint8_t)(20 + tri * tri / 255 * 235 / 255);
		break;
	}
	case FX_CHASE: { /* a dot with a tail runs along the strip; blinks on one LED */
		uint32_t d = (t / 60 + f->n - p) % f->n;

		if (f->n == 1) {
			*level = (t / 250) % 2 ? 255 : 30;
		} else {
			*level = d < 4 ? (uint8_t)(255 >> (2 * d)) : 0;
		}
		break;
	}
	case FX_FIRE: /* flickering orange, ignores the color */
		*c = (struct led_rgb){.r = 255, .g = (uint8_t)(f->heat[p] / 4), .b = 0};
		*level = f->heat[p];
		break;
	case FX_CANDLE: /* calm warm flicker, ignores the color */
		*c = (struct led_rgb){.r = 255, .g = 120, .b = 20};
		*level = f->heat[p];
		break;
	case FX_STROBE: /* 60 ms flash every 400 ms */
		*level = (t % 400) < 60 ? 255 : 0;
		break;
	case FX_TWINKLE: /* dim base, random pixels sparkle and fade */
		*level = (uint8_t)(40 + f->heat[p] * 215 / 255);
		break;
	case FX_COMET:   /* a head runs along the strip, a fraying tail behind */
	case FX_SCANNER: /* a dot sweeps back and forth with a short tail */
	case FX_METEOR:  /* meteors fall along the strip, tails decay unevenly */
		*level = f->heat[p];
		break;
	case FX_THEATER: /* every third LED lit, marching along */
		*level = p % 3 == (t / 150) % 3 ? 255 : 0;
		break;
	case FX_WIPE: { /* fill from the start, hold, clear from the start, hold */
		uint32_t fill = CLAMP(f->n * 20, 1000U, 6000U);
		uint32_t ph = t % (2 * fill + 1000);
		uint32_t edge;

		if (ph < fill) {
			edge = ph * f->n / fill;
			*level = p < edge ? 255 : 0;
		} else if (ph < fill + 500) {
			*level = 255;
		} else if (ph < 2 * fill + 500) {
			edge = (ph - fill - 500) * f->n / fill;
			*level = p < edge ? 0 : 255;
		} else {
			*level = 0;
		}
		break;
	}
	case FX_CYCLE: /* the whole strip through the hue wheel, one turn in ~8 s */
		*c = hue((uint8_t)(t / 32));
		break;
	case FX_AURORA: { /* green-blue-violet waves drifting both ways */
		uint32_t x = p * 256 / f->n;
		uint32_t a = sin8(x * 3 + t / 20);
		uint32_t w = sin8(x * 7 + 0x10000 - t / 31 % 0x10000);

		*c = hue((uint8_t)(85 + (a + w) / 2 * 110 / 255));
		*level = (uint8_t)(30 + sin8(x * 5 + t / 45) * (128 + w / 2) / 255 * 225 / 255);
		break;
	}
	case FX_GRADIENT: { /* from the color to its complement along the strip */
		struct hsv x = rgb_to_hsv(b.r, b.g, b.b);
		uint32_t off = f->n > 1 ? p * (HUE_MAX / 2) / (f->n - 1) : 0;

		*c = hsv_to_rgb((int32_t)((x.h + off) % HUE_MAX), x.s, 255);
		break;
	}
	case FX_LAVA: { /* slow red and orange blobs, ignores the color */
		uint32_t x = p * 256 / f->n;
		uint32_t m = (sin8(x * 2 + t / 50) + sin8(x * 5 + 0x10000 - t / 73 % 0x10000) +
			      sin8(x * 9 + t / 110)) / 3;
		uint32_t hot = m > 100 ? (m - 100) * 255 / 155 : 0;

		*c = (struct led_rgb){.r = 255, .g = (uint8_t)(hot * hot / 255 * 110 / 255), .b = 0};
		*level = (uint8_t)(25 + hot * 230 / 255);
		break;
	}
	case FX_SUNRISE: { /* FX_DAWN_MS from deep red to warm white, then hold */
		uint32_t q = (uint32_t)((uint64_t)MIN(t, FX_DAWN_MS) * 1024 / FX_DAWN_MS);

		*c = dawn(q);
		*level = (uint8_t)(8 + q * q / 1024 * 247 / 1024);
		break;
	}
	case FX_SUNSET: { /* the reverse, then the light turns off */
		uint32_t q = 1024 - (uint32_t)((uint64_t)MIN(t, FX_DAWN_MS) * 1024 / FX_DAWN_MS);

		*c = dawn(q);
		*level = (uint8_t)(q * q / 1024 * 255 / 1024);
		break;
	}
	case FX_POLICE: { /* red half, then blue half, two flashes each */
		uint32_t ph = t % 800;
		bool left = ph < 400;
		uint32_t w = ph % 400;
		bool flash = w < 70 || (w >= 130 && w < 200);

		*c = left ? (struct led_rgb){.r = 255} : (struct led_rgb){.b = 255};
		*level = flash && (f->n == 1 || (p < f->n / 2) == left) ? 255 : 0;
		break;
	}
	case FX_SPARKLE: /* the color, with short white glints */
		*c = mix(b, (struct led_rgb){.r = 255, .g = 255, .b = 255}, f->heat[p] * 4);
		break;
	case FX_HEARTBEAT: { /* lub-dub, about 55 beats a minute */
		int32_t ph = (int32_t)(t % 1100);

		*level = (uint8_t)(25 + MAX(pulse(ph, 230), pulse(ph - 220, 150)));
		break;
	}
	case FX_PROGRESS: /* a bar as long as the progress, its edge LED partly lit */
		*level = progress_level(p, f->n, f->prog);
		/* Under 100 % the head pulses (38-100 %, ~1.5 s): running, not done. */
		if ((int)p == progress_head(f->n, f->prog)) {
			*level = (uint8_t)(*level * (96U + sin8(t / 6) * 159U / 255U) / 255U);
		}
		break;
	default:
		break;
	}
}

/*
 * Color × effect level × brightness (HA's 0-255) is a perceived level; gamma
 * turns it into duty, then the output cap (percent) limits the physical
 * output, so 40 % means 40 % of the current.
 */
uint8_t fx_out(uint8_t c, uint8_t level, uint8_t bri, uint8_t max_pct)
{
	uint8_t perceived = (uint8_t)((uint32_t)c * level * bri / (255U * 255U));

	uint32_t duty = (uint32_t)gamma8[perceived] * max_pct;

	/* Rounded, and lit stays lit: a low cap must not turn dim levels off. */
	return duty ? (uint8_t)MAX((duty + 50U) / 100U, 1U) : 0;
}

int fx_flash_parse(const char *s)
{
	if (!strcmp(s, "short")) {
		return FX_FLASH_SHORT_MS;
	}
	if (!strcmp(s, "long")) {
		return FX_FLASH_LONG_MS;
	}
	return -EINVAL;
}

int fx_flash_lit(uint32_t elapsed, uint32_t ms)
{
	if (elapsed >= ms) {
		return -1;
	}
	return (elapsed / FX_FLASH_HALF_MS) % 2 == 0;
}

uint16_t led_count_used(uint16_t cfg)
{
	return CLAMP(cfg, 1, LED_COUNT_MAX);
}
