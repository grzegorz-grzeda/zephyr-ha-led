/* SPDX-License-Identifier: Apache-2.0 */
/*
 * LED strip: color, brightness, output cap, effects and transitions.
 *
 * A command sets the target state. The displayed color and brightness fade
 * from what is shown now to the target over the transition time: the color
 * through HSV (the short way round the hue wheel, so red → blue passes
 * magenta, not a dark mix), the brightness linearly. Effects shape each pixel
 * on top of that, on their own clock scaled by the effect speed (app/fx_speed);
 * app/fx_reverse runs them from the other end. Gamma correction maps the result to LED duty, so equal
 * steps look equal; the output cap applies after it, on the physical output.
 * A delayed work item renders every TICK_MS while an effect runs or a fade
 * is in progress, and stops after.
 *
 * Progress is a bar: the share of the strip that matches the progress is lit
 * in the color, the LED at its edge partly (progress.c). A new value slides
 * the bar there over PROG_MS. Below 100 % the head LED pulses, so nearly done
 * and done look different; empty or full, no frames run.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/led_strip.h>
#include <zephyr/drivers/pinctrl.h>
#include <zephyr/dt-bindings/pinctrl/esp32c6-gpio-sigmap.h>
#include <zephyr/logging/log.h>
#include <zephyr/random/random.h>
#include <zephyr/settings/settings.h>
#include <zephyr/shell/shell.h>

#include "app.h"
#include "progress.h"

LOG_MODULE_REGISTER(led, LOG_LEVEL_INF);

#define STRIP_NODE DT_ALIAS(led_strip)
#define STRIP_LEN  DT_PROP(STRIP_NODE, chain_length)
#define TICK_MS    30

/*
 * The data pin is chosen at runtime (app/led_pin): devicetree routes the I2S
 * data to the board's LED (GPIO8), route() moves it through the GPIO matrix.
 * Free pins only: no strapping (4, 5, 9, 15), I2C (6, 7), USB (12, 13),
 * UART0 (16, 17), relays (18-21) or flash (24-30) pins.
 */
#define BOARD_LED_PIN 8
static const uint8_t pins[] = {BOARD_LED_PIN, 22, 0, 1, 2, 3, 10, 11, 23};
static const struct device *const gpio0 = DEVICE_DT_GET(DT_NODELABEL(gpio0));
static uint8_t pin_now = BOARD_LED_PIN;

/* The driver always sends chain-length pixels; those past app/led_count stay dark. */
BUILD_ASSERT(STRIP_LEN == LED_COUNT_MAX, "chain-length must match LED_COUNT_MAX");
#define N ((size_t)app_cfg.led_count)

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

static const char *const fx_names[FX_COUNT] = {
	"None", "Rainbow", "Breathe", "Chase", "Fire", "Candle", "Strobe", "Twinkle",
	"Comet", "Theater", "Scanner", "Wipe", "Meteor rain", "Color cycle", "Aurora",
	"Gradient", "Lava", "Sunrise", "Sunset", "Police", "Sparkle", "Heartbeat",
	"Progress",
};

/* Sunrise and Sunset last this long at speed 100 %. */
#define DAWN_MS    600000U
#define METEORS    4
#define PROG_MS    400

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

/* What is shown: color and brightness, brightness 0 when off. */
struct shown {
	uint8_t r, g, b, bri;
};

static const struct device *const strip = DEVICE_DT_GET(STRIP_NODE);
static struct led_rgb pixels[STRIP_LEN];
static uint8_t heat[STRIP_LEN]; /* per-pixel effect state */
static struct led_state state = {.brightness = 255, .r = 255, .g = 255, .b = 255};
static struct shown from, to;
static int64_t fade_start, last_frame;
/* Effect clock: ms since the effect started, scaled by app/fx_speed. */
static uint32_t fx_t, fx_step;
static uint16_t head; /* Comet, Scanner: last head position */
static int16_t meteor[METEORS]; /* head positions, -1 = none */
static bool sunset_done;
/* Progress bar: slides from prog_from to state.progress, from prog_start. */
static uint16_t prog_from, prog_now;
static int64_t prog_start;
static uint32_t fade_ms;
static uint32_t rng;
static K_MUTEX_DEFINE(lock);

static void tick_handler(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(tick, tick_handler);

static uint8_t rand8(void)
{
	/* xorshift32: cheap, good enough for flicker */
	rng ^= rng << 13;
	rng ^= rng >> 17;
	rng ^= rng << 5;
	return (uint8_t)rng;
}

static void fx_reset(void)
{
	fx_t = 0;
	fx_step = 0;
	head = 0;
	memset(heat, 0, sizeof(heat));
	for (int m = 0; m < METEORS; m++) {
		meteor[m] = -1;
	}
}

static uint8_t lerp8(uint8_t a, uint8_t b, uint32_t p1024)
{
	return (uint8_t)(a + (((int32_t)b - a) * (int32_t)p1024) / 1024);
}

static bool fading(int64_t now)
{
	return fade_ms && now < fade_start + fade_ms;
}

static bool prog_moving(int64_t now)
{
	return now < prog_start + PROG_MS && prog_from != state.progress;
}

/* Where the bar stands at `now`: eased out, so it settles softly. */
static uint16_t prog_at(int64_t now)
{
	if (!prog_moving(now)) {
		return state.progress;
	}
	uint32_t q = (uint32_t)((now - prog_start) * 1024 / PROG_MS);
	uint32_t e = 1024 - (1024 - q) * (1024 - q) / 1024;
	int32_t d = (int32_t)state.progress - prog_from;

	return (uint16_t)(prog_from + d * (int32_t)e / 1024);
}

/* Effects that change on their own; the rest only while fading or sliding.
 * Progress pulses its head while it is neither empty nor full. */
static bool animated(uint8_t fx)
{
	return fx == FX_PROGRESS ? progress_head(N, state.progress) >= 0 : fx != FX_NONE;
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
static struct led_rgb blend(const struct shown *a, const struct shown *b, uint32_t p)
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

	return hsv_to_rgb(h, lerp8(x.s, y.s, p), lerp8(x.v, y.v, p));
}

static struct shown shown_at(int64_t now)
{
	if (!fading(now)) {
		return to;
	}
	uint32_t p = (uint32_t)((now - fade_start) * 1024 / fade_ms);
	struct led_rgb c = blend(&from, &to, p);

	return (struct shown){.r = c.r, .g = c.g, .b = c.b, .bri = lerp8(from.bri, to.bri, p)};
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
		.r = lerp8(a.r, b.r, p1024), .g = lerp8(a.g, b.g, p1024), .b = lerp8(a.b, b.b, p1024),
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
static void paint(uint32_t from, uint32_t to, bool wrap)
{
	if (wrap && to < from) {
		paint(from, N - 1, false);
		from = 0;
	}
	for (uint32_t k = MIN(from, to); k <= MAX(from, to) && k < N; k++) {
		heat[k] = 255;
	}
}

/* Time-stepped effects: advance their state by one step (TICK_MS of effect time). */
static void effect_step(void)
{
	switch (state.effect) {
	case FX_FIRE:
		for (size_t p = 0; p < N; p++) {
			heat[p] = (uint8_t)((heat[p] * 3 + 90 + rand8() % 166) / 4);
		}
		break;
	case FX_CANDLE:
		for (size_t p = 0; p < N; p++) {
			heat[p] = (uint8_t)((heat[p] * 7 + 170 + rand8() % 86) / 8);
		}
		break;
	case FX_TWINKLE:
		for (size_t p = 0; p < N; p++) {
			heat[p] = (uint8_t)(heat[p] * 7 / 8);
			if (rand8() < 6) {
				heat[p] = 255;
			}
		}
		break;
	case FX_SPARKLE:
		for (size_t p = 0; p < N; p++) {
			heat[p] = (uint8_t)(heat[p] / 2);
			if (rand8() < 2) {
				heat[p] = 255;
			}
		}
		break;
	case FX_COMET: /* long tail that frays */
		for (size_t p = 0; p < N; p++) {
			heat[p] = (uint8_t)(heat[p] * (rand8() < 64 ? 6 : 7) / 8);
		}
		break;
	case FX_SCANNER: /* short tail */
		for (size_t p = 0; p < N; p++) {
			heat[p] = (uint8_t)(heat[p] / 2);
		}
		break;
	case FX_METEOR: {
		uint32_t v = MAX(1U, N / 60); /* pixels per step */

		for (size_t p = 0; p < N; p++) {
			if (rand8() < 128) {
				heat[p] = (uint8_t)(heat[p] * 3 / 4);
			}
		}
		for (int m = 0; m < METEORS; m++) {
			if (meteor[m] < 0) {
				if (rand8() < 3) {
					meteor[m] = 0;
					heat[0] = 255;
				}
				continue;
			}
			uint32_t from = (uint32_t)meteor[m], to = from + v;

			paint(from, MIN(to, N - 1), false);
			meteor[m] = to < N ? (int16_t)to : -1;
		}
		break;
	}
	default:
		break;
	}
}

/* Once per frame, before the pixels: steps and moving heads. */
static void effect_frame(void)
{
	uint32_t steps = fx_t / TICK_MS - fx_step;

	fx_step += steps;
	for (uint32_t k = 0; k < MIN(steps, 8U); k++) {
		effect_step();
	}
	if (state.effect == FX_COMET) {
		uint32_t period = CLAMP(N * 25, 1500U, 6000U);
		uint32_t h = (uint32_t)((uint64_t)(fx_t % period) * N / period);

		paint(head, h, true);
		head = (uint16_t)h;
	} else if (state.effect == FX_SCANNER) {
		uint32_t span = MAX(2 * (N - 1), 1U);
		uint32_t period = CLAMP(N * 40, 1500U, 5000U);
		uint32_t x = (uint32_t)((uint64_t)(fx_t % period) * span / period);
		uint32_t h = x < N ? x : span - x;

		paint(head, h, false);
		head = (uint16_t)h;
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
static void effect_pixel(size_t p, uint32_t t, const struct shown *base, struct led_rgb *c,
			 uint8_t *level)
{
	const struct led_rgb b = {.r = base->r, .g = base->g, .b = base->b};

	*c = b;
	*level = 255;

	switch (state.effect) {
	case FX_RAINBOW: /* hue wheel, one turn every ~4 s, spread along the strip */
		*c = hue((uint8_t)(t / 16 + p * 256 / N));
		break;
	case FX_BREATHE: { /* 4 s period, eased so it lingers when dim */
		uint32_t ph = t % 4000;
		uint32_t tri = ph < 2000 ? ph * 255 / 2000 : (4000 - ph) * 255 / 2000;

		*level = (uint8_t)(20 + tri * tri / 255 * 235 / 255);
		break;
	}
	case FX_CHASE: { /* a dot with a tail runs along the strip; blinks on one LED */
		uint32_t d = (t / 60 + N - p) % N;

		if (N == 1) {
			*level = (t / 250) % 2 ? 255 : 30;
		} else {
			*level = d < 4 ? (uint8_t)(255 >> (2 * d)) : 0;
		}
		break;
	}
	case FX_FIRE: /* flickering orange, ignores the color */
		*c = (struct led_rgb){.r = 255, .g = (uint8_t)(heat[p] / 4), .b = 0};
		*level = heat[p];
		break;
	case FX_CANDLE: /* calm warm flicker, ignores the color */
		*c = (struct led_rgb){.r = 255, .g = 120, .b = 20};
		*level = heat[p];
		break;
	case FX_STROBE: /* 60 ms flash every 400 ms */
		*level = (t % 400) < 60 ? 255 : 0;
		break;
	case FX_TWINKLE: /* dim base, random pixels sparkle and fade */
		*level = (uint8_t)(40 + heat[p] * 215 / 255);
		break;
	case FX_COMET:   /* a head runs along the strip, a fraying tail behind */
	case FX_SCANNER: /* a dot sweeps back and forth with a short tail */
	case FX_METEOR:  /* meteors fall along the strip, tails decay unevenly */
		*level = heat[p];
		break;
	case FX_THEATER: /* every third LED lit, marching along */
		*level = p % 3 == (t / 150) % 3 ? 255 : 0;
		break;
	case FX_WIPE: { /* fill from the start, hold, clear from the start, hold */
		uint32_t f = CLAMP(N * 20, 1000U, 6000U);
		uint32_t ph = t % (2 * f + 1000);
		uint32_t edge;

		if (ph < f) {
			edge = ph * N / f;
			*level = p < edge ? 255 : 0;
		} else if (ph < f + 500) {
			*level = 255;
		} else if (ph < 2 * f + 500) {
			edge = (ph - f - 500) * N / f;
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
		uint32_t x = p * 256 / N;
		uint32_t a = sin8(x * 3 + t / 20);
		uint32_t w = sin8(x * 7 + 0x10000 - t / 31 % 0x10000);

		*c = hue((uint8_t)(85 + (a + w) / 2 * 110 / 255));
		*level = (uint8_t)(30 + sin8(x * 5 + t / 45) * (128 + w / 2) / 255 * 225 / 255);
		break;
	}
	case FX_GRADIENT: { /* from the color to its complement along the strip */
		struct hsv x = rgb_to_hsv(b.r, b.g, b.b);
		uint32_t off = N > 1 ? p * (HUE_MAX / 2) / (N - 1) : 0;

		*c = hsv_to_rgb((int32_t)((x.h + off) % HUE_MAX), x.s, 255);
		break;
	}
	case FX_LAVA: { /* slow red and orange blobs, ignores the color */
		uint32_t x = p * 256 / N;
		uint32_t m = (sin8(x * 2 + t / 50) + sin8(x * 5 + 0x10000 - t / 73 % 0x10000) +
			      sin8(x * 9 + t / 110)) / 3;
		uint32_t hot = m > 100 ? (m - 100) * 255 / 155 : 0;

		*c = (struct led_rgb){.r = 255, .g = (uint8_t)(hot * hot / 255 * 110 / 255), .b = 0};
		*level = (uint8_t)(25 + hot * 230 / 255);
		break;
	}
	case FX_SUNRISE: { /* DAWN_MS from deep red to warm white, then hold */
		uint32_t q = (uint32_t)((uint64_t)MIN(t, DAWN_MS) * 1024 / DAWN_MS);

		*c = dawn(q);
		*level = (uint8_t)(8 + q * q / 1024 * 247 / 1024);
		break;
	}
	case FX_SUNSET: { /* the reverse, then the light turns off */
		uint32_t q = 1024 - (uint32_t)((uint64_t)MIN(t, DAWN_MS) * 1024 / DAWN_MS);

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
		*level = flash && (N == 1 || (p < N / 2) == left) ? 255 : 0;
		break;
	}
	case FX_SPARKLE: /* the color, with short white glints */
		*c = mix(b, (struct led_rgb){.r = 255, .g = 255, .b = 255}, heat[p] * 4);
		break;
	case FX_HEARTBEAT: { /* lub-dub, about 55 beats a minute */
		int32_t ph = (int32_t)(t % 1100);

		*level = (uint8_t)(25 + MAX(pulse(ph, 230), pulse(ph - 220, 150)));
		break;
	}
	case FX_PROGRESS: /* a bar as long as the progress, its edge LED partly lit */
		*level = progress_level(p, N, prog_now);
		/* Under 100 % the head pulses (38-100 %, ~1.5 s): running, not done. */
		if ((int)p == progress_head(N, prog_now)) {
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
static uint8_t out(uint8_t c, uint8_t level, uint8_t bri)
{
	uint8_t perceived = (uint8_t)((uint32_t)c * level * bri / (255U * 255U));

	uint32_t duty = (uint32_t)gamma8[perceived] * app_cfg.led_max_pct;

	/* Rounded, and lit stays lit: a low cap must not turn dim levels off. */
	return duty ? (uint8_t)MAX((duty + 50U) / 100U, 1U) : 0;
}

/* Render the frame for `now`. Returns true while more frames are needed. */
static bool render(int64_t now)
{
	struct shown s = shown_at(now);
	/* A paused clock (no frames while idle) resumes without a jump. */
	uint32_t dt = (uint32_t)MIN(now - last_frame, 200);

	last_frame = now;
	prog_now = prog_at(now);
	fx_t += dt * app_cfg.led_speed / 100;
	effect_frame();
	if (state.effect == FX_SUNSET && state.on && fx_t >= DAWN_MS) {
		sunset_done = true;
	}

	for (size_t i = 0; i < STRIP_LEN; i++) {
		struct led_rgb c;
		uint8_t level;

		if (i >= N) {
			pixels[i] = (struct led_rgb){0};
			continue;
		}
		effect_pixel(app_cfg.led_reverse ? N - 1 - i : i, fx_t, &s, &c, &level);
		pixels[i] = (struct led_rgb){
			.r = out(c.r, level, s.bri),
			.g = out(c.g, level, s.bri),
			.b = out(c.b, level, s.bri),
		};
	}
	int rc = led_strip_update_rgb(strip, pixels, STRIP_LEN);

	if (rc) {
		LOG_ERR("LED update failed: %d", rc);
	}
	return fading(now) || prog_moving(now) || (animated(state.effect) && s.bri > 0);
}

static void tick_handler(struct k_work *work)
{
	k_mutex_lock(&lock, K_FOREVER);
	bool more = render(k_uptime_get());
	bool off = sunset_done;

	sunset_done = false;
	k_mutex_unlock(&lock);
	if (off) {
		/* Sunset ran its course: off, so Home Assistant shows it. */
		struct led_state s = led_get();

		s.on = false;
		led_set_fade(&s, 0);
		mqtt_ha_state_changed();
		return;
	}
	if (more) {
		k_work_reschedule(&tick, K_MSEC(TICK_MS));
	}
}

/* Move the data to `pin`. WS2812s keep their last color, so the old pin's
 * LEDs get a black frame first (also after a reboot without power loss); the
 * old pin then stays low. Called with the lock held, or before frames run. */
static int route(uint8_t pin)
{
	pinctrl_soc_pin_t p = {.pinmux = ESP32_PINMUX(pin, ESP_NOSIG, ESP_I2SO_SD_OUT)};

	memset(pixels, 0, sizeof(pixels));
	led_strip_update_rgb(strip, pixels, STRIP_LEN);
	k_msleep(20); /* 300 LEDs take 9 ms, then the latch */
	if (pin == pin_now) {
		return 0;
	}
	int rc = gpio_pin_configure(gpio0, pin_now, GPIO_OUTPUT_LOW);

	rc = rc ?: pinctrl_configure_pins(&p, 1, PINCTRL_REG_NONE);
	if (rc) {
		LOG_ERR("LED data to GPIO%u failed: %d", pin, rc);
		return rc;
	}
	pin_now = pin;
	LOG_INF("LED data on GPIO%u", pin);
	return 0;
}

int led_init(void)
{
	if (!device_is_ready(strip) || !device_is_ready(gpio0)) {
		LOG_ERR("LED strip not ready");
		return -ENODEV;
	}
	rng = sys_rand32_get() | 1;
	if (app_cfg.led_pin == LED_PIN_UNSET) {
		/* Up to 0.16 the data went to GPIO8 and GPIO22: a strip set up then
		 * (more than one LED) is on 22, so store that once. */
		if (app_cfg.led_count > 1) {
			app_cfg.led_pin = 22;
			settings_save_one("app/led_pin", "22", 2);
			LOG_INF("strip of %u LEDs from before: data pin set to GPIO22",
				app_cfg.led_count);
		} else {
			app_cfg.led_pin = CONFIG_APP_LED_PIN;
		}
	}
	route(app_cfg.led_pin);

	/* Start dark, then fade to the boot state (policy app/led_boot). */
	struct led_state s = state;
	bool saved = state_saved_light(&s);

	s.on = boot_policy_apply(app_cfg.led_boot, saved && s.on);
	led_set_fade(&state, 0);
	return led_set(&s);
}

struct led_state led_get(void)
{
	k_mutex_lock(&lock, K_FOREVER);
	struct led_state s = state;

	k_mutex_unlock(&lock);
	return s;
}

int led_set_fade(const struct led_state *s, uint32_t transition_ms)
{
	int64_t now = k_uptime_get();

	k_mutex_lock(&lock, K_FOREVER);
	from = shown_at(now);
	/* A new effect, or turning on, starts the effect over (Sunrise from dark). */
	if (s->effect != state.effect || (s->on && !state.on)) {
		fx_reset();
	}
	if (!fading(now) && !(animated(state.effect) && to.bri > 0)) {
		last_frame = now; /* no frames ran: don't count the idle time */
	}
	/* The bar slides from where it stands; into Progress, or on, from empty. */
	bool fill = s->effect == FX_PROGRESS &&
		    (state.effect != FX_PROGRESS || (s->on && !state.on));
	uint16_t at = fill ? 0 : prog_at(now);

	state = *s;
	state.progress = MIN(state.progress, PROGRESS_MAX);
	if (fill || at != state.progress) {
		prog_from = at;
		prog_start = now;
	}
	if (state.effect >= FX_COUNT) {
		state.effect = FX_NONE;
	}
	to = (struct shown){
		.r = s->r, .g = s->g, .b = s->b, .bri = s->on ? s->brightness : 0,
	};
	fade_start = now;
	fade_ms = transition_ms;
	k_mutex_unlock(&lock);

	/* Render the first frame now; the tick continues if needed. */
	k_work_reschedule(&tick, K_NO_WAIT);
	state_changed();
	return 0;
}

int led_set(const struct led_state *s)
{
	return led_set_fade(s, app_cfg.led_fade_ms);
}

int led_set_default_fade(uint16_t ms)
{
	char val[6];

	app_cfg.led_fade_ms = MIN(ms, 60000);
	snprintf(val, sizeof(val), "%u", app_cfg.led_fade_ms);
	/* Stored like `settings write string`: the characters, no NUL. */
	return settings_save_one("app/fade_ms", val, strlen(val));
}

int led_set_count(uint16_t n)
{
	char val[6];

	n = CLAMP(n, 1, LED_COUNT_MAX);
	snprintf(val, sizeof(val), "%u", n);
	k_mutex_lock(&lock, K_FOREVER);
	app_cfg.led_count = n;
	k_mutex_unlock(&lock);
	k_work_reschedule(&tick, K_NO_WAIT);
	/* Stored like `settings write string`: the characters, no NUL. */
	return settings_save_one("app/led_count", val, strlen(val));
}

const uint8_t *led_pins(size_t *count)
{
	*count = ARRAY_SIZE(pins);
	return pins;
}

bool led_pin_valid(int pin)
{
	for (size_t i = 0; i < ARRAY_SIZE(pins); i++) {
		if (pins[i] == pin) {
			return true;
		}
	}
	return false;
}

int led_set_pin(uint8_t pin)
{
	char val[4];

	if (!led_pin_valid(pin)) {
		return -EINVAL;
	}
	k_mutex_lock(&lock, K_FOREVER);
	int rc = route(pin);

	if (!rc) {
		app_cfg.led_pin = pin;
	}
	k_mutex_unlock(&lock);
	k_work_reschedule(&tick, K_NO_WAIT);
	if (rc) {
		return rc;
	}
	snprintf(val, sizeof(val), "%u", pin);
	return settings_save_one("app/led_pin", val, strlen(val));
}

int led_set_speed(uint16_t pct)
{
	char val[6];

	pct = CLAMP(pct, LED_SPEED_MIN, LED_SPEED_MAX);
	snprintf(val, sizeof(val), "%u", pct);
	k_mutex_lock(&lock, K_FOREVER);
	app_cfg.led_speed = pct;
	k_mutex_unlock(&lock);
	mqtt_ha_fx_changed();
	return settings_save_one("app/fx_speed", val, strlen(val));
}

int led_set_reverse(bool reverse)
{
	k_mutex_lock(&lock, K_FOREVER);
	app_cfg.led_reverse = reverse;
	k_mutex_unlock(&lock);
	k_work_reschedule(&tick, K_NO_WAIT);
	mqtt_ha_fx_changed();
	return settings_save_one("app/fx_reverse", reverse ? "1" : "0", 1);
}

int led_effect_count(void)
{
	return FX_COUNT;
}

const char *led_effect_name(int idx)
{
	return idx >= 0 && idx < FX_COUNT ? fx_names[idx] : fx_names[FX_NONE];
}

int led_effect_find(const char *name)
{
	for (int i = 0; i < FX_COUNT; i++) {
		if (!strcasecmp(name, fx_names[i])) {
			return i;
		}
	}
	return -ENOENT;
}

int led_set_max_pct(uint8_t pct)
{
	char val[4];

	pct = CLAMP(pct, 1, 100);
	snprintf(val, sizeof(val), "%u", pct);
	k_mutex_lock(&lock, K_FOREVER);
	app_cfg.led_max_pct = pct;
	k_mutex_unlock(&lock);
	k_work_reschedule(&tick, K_NO_WAIT);
	/* Stored like `settings write string`: the characters, no NUL. */
	return settings_save_one("app/max_bri", val, strlen(val));
}

/*
 * Shell: led on | off | rgb <r> <g> <b> [ms] | bri <0-255> | fx [name] | progress [%] |
 * max [1-100] | speed [10-400] | reverse [on|off] | pin [gpio] | count [1-300] | fade [ms] |
 * boot [off|on|last]. Without [ms] changes use the default fade.
 */
static int cmd_on_off(const struct shell *sh, size_t argc, char **argv)
{
	struct led_state s = led_get();

	s.on = argv[0][1] == 'n';
	int rc = led_set(&s);

	mqtt_ha_state_changed();
	return rc;
}

static int cmd_rgb(const struct shell *sh, size_t argc, char **argv)
{
	struct led_state s = led_get();

	s.on = true;
	s.r = (uint8_t)strtoul(argv[1], NULL, 0);
	s.g = (uint8_t)strtoul(argv[2], NULL, 0);
	s.b = (uint8_t)strtoul(argv[3], NULL, 0);
	int rc = argc > 4 ? led_set_fade(&s, strtoul(argv[4], NULL, 0)) : led_set(&s);

	mqtt_ha_state_changed();
	return rc;
}

static int cmd_bri(const struct shell *sh, size_t argc, char **argv)
{
	struct led_state s = led_get();

	s.brightness = (uint8_t)strtoul(argv[1], NULL, 0);
	int rc = led_set(&s);

	mqtt_ha_state_changed();
	return rc;
}

static int cmd_fx(const struct shell *sh, size_t argc, char **argv)
{
	struct led_state s = led_get();

	if (argc == 2) {
		int fx = led_effect_find(argv[1]);

		if (fx < 0) {
			shell_error(sh, "unknown effect");
			return fx;
		}
		s.on = true;
		s.effect = (uint8_t)fx;
		led_set(&s);
		mqtt_ha_state_changed();
	}
	for (int i = 0; i < FX_COUNT; i++) {
		shell_print(sh, "%c %s", i == s.effect ? '*' : ' ', fx_names[i]);
	}
	return 0;
}

static int cmd_progress(const struct shell *sh, size_t argc, char **argv)
{
	struct led_state s = led_get();
	char buf[8];

	if (argc == 2) {
		if (progress_parse(argv[1], strlen(argv[1]), &s.progress)) {
			shell_error(sh, "0-100, one decimal");
			return -EINVAL;
		}
		s.on = true;
		s.effect = FX_PROGRESS;
		led_set(&s);
		mqtt_ha_state_changed();
	}
	progress_format(buf, sizeof(buf), s.progress);
	shell_print(sh, "progress %s%%%s", buf, s.effect == FX_PROGRESS ? "" : " (effect off)");
	return 0;
}

static int cmd_max(const struct shell *sh, size_t argc, char **argv)
{
	if (argc == 2) {
		int rc = led_set_max_pct((uint8_t)CLAMP(strtoul(argv[1], NULL, 0), 1, 100));

		if (rc) {
			shell_error(sh, "failed: %d", rc);
			return rc;
		}
	}
	shell_print(sh, "max brightness %u%%", app_cfg.led_max_pct);
	return 0;
}

static int cmd_speed(const struct shell *sh, size_t argc, char **argv)
{
	if (argc == 2) {
		unsigned long n = strtoul(argv[1], NULL, 0);

		if (n < LED_SPEED_MIN || n > LED_SPEED_MAX) {
			shell_error(sh, "%d-%d", LED_SPEED_MIN, LED_SPEED_MAX);
			return -EINVAL;
		}
		int rc = led_set_speed((uint16_t)n);

		if (rc) {
			shell_error(sh, "failed: %d", rc);
			return rc;
		}
	}
	shell_print(sh, "effect speed %u%%", app_cfg.led_speed);
	return 0;
}

static int cmd_reverse(const struct shell *sh, size_t argc, char **argv)
{
	if (argc == 2) {
		bool on = !strcmp(argv[1], "on");

		if (!on && strcmp(argv[1], "off")) {
			shell_error(sh, "use on or off");
			return -EINVAL;
		}
		int rc = led_set_reverse(on);

		if (rc) {
			shell_error(sh, "failed: %d", rc);
			return rc;
		}
	}
	shell_print(sh, "reverse %s", app_cfg.led_reverse ? "on" : "off");
	return 0;
}

static int cmd_pin(const struct shell *sh, size_t argc, char **argv)
{
	if (argc == 2) {
		int rc = led_set_pin((uint8_t)strtoul(argv[1], NULL, 10));

		if (rc == -EINVAL) {
			shell_error(sh, "pins: 8 (board LED), 22, 0, 1, 2, 3, 10, 11, 23");
		}
		if (rc) {
			return rc;
		}
	}
	shell_print(sh, "LED data on GPIO%u%s", app_cfg.led_pin,
		    app_cfg.led_pin == BOARD_LED_PIN ? " (board LED)" : "");
	return 0;
}

static int cmd_count(const struct shell *sh, size_t argc, char **argv)
{
	if (argc == 2) {
		unsigned long n = strtoul(argv[1], NULL, 0);

		if (n < 1 || n > LED_COUNT_MAX) {
			shell_error(sh, "1-%d", LED_COUNT_MAX);
			return -EINVAL;
		}
		int rc = led_set_count((uint16_t)n);

		if (rc) {
			shell_error(sh, "failed: %d", rc);
			return rc;
		}
	}
	shell_print(sh, "%u LEDs", app_cfg.led_count);
	return 0;
}

static int cmd_fade(const struct shell *sh, size_t argc, char **argv)
{
	if (argc == 2) {
		int rc = led_set_default_fade((uint16_t)MIN(strtoul(argv[1], NULL, 0), 60000));

		if (rc) {
			shell_error(sh, "failed: %d", rc);
			return rc;
		}
	}
	shell_print(sh, "default fade %u ms", app_cfg.led_fade_ms);
	return 0;
}

static int cmd_boot(const struct shell *sh, size_t argc, char **argv)
{
	if (argc == 2) {
		int p = boot_policy_parse(argv[1]);

		if (p < 0) {
			shell_error(sh, "use off, on or last");
			return p;
		}
		app_cfg.led_boot = (uint8_t)p;
		p = app_config_save_policy("led_boot", (uint8_t)p);
		if (p) {
			shell_error(sh, "failed: %d", p);
			return p;
		}
	}
	shell_print(sh, "at boot: %s", boot_policy_name(app_cfg.led_boot));
	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(led_cmds,
	SHELL_CMD(on, NULL, "Turn on", cmd_on_off),
	SHELL_CMD(off, NULL, "Turn off", cmd_on_off),
	SHELL_CMD_ARG(rgb, NULL, "Set color: rgb <r> <g> <b> [fade ms]", cmd_rgb, 4, 1),
	SHELL_CMD_ARG(bri, NULL, "Set brightness: bri <0-255>", cmd_bri, 2, 0),
	SHELL_CMD_ARG(fx, NULL, "Effects: fx [name]", cmd_fx, 1, 1),
	SHELL_CMD_ARG(progress, NULL, "Progress bar in the color: progress [0-100]",
		      cmd_progress, 1, 1),
	SHELL_CMD_ARG(max, NULL, "Output cap, stored: max [1-100]", cmd_max, 1, 1),
	SHELL_CMD_ARG(speed, NULL, "Effect speed, stored: speed [10-400 %]", cmd_speed, 1, 1),
	SHELL_CMD_ARG(reverse, NULL, "Effects run backwards, stored: reverse [on|off]",
		      cmd_reverse, 1, 1),
	SHELL_CMD_ARG(pin, NULL, "LED data pin, stored: pin [8|22|0|1|2|3|10|11|23]", cmd_pin, 1,
		      1),
	SHELL_CMD_ARG(count, NULL, "Number of LEDs, stored: count [1-300]", cmd_count, 1, 1),
	SHELL_CMD_ARG(fade, NULL, "Default fade, stored: fade [0-60000 ms]", cmd_fade, 1, 1),
	SHELL_CMD_ARG(boot, NULL, "State at power-on, stored: boot [off|on|last]", cmd_boot, 1, 1),
	SHELL_SUBCMD_SET_END);
SHELL_CMD_REGISTER(led, &led_cmds, "LED strip", NULL);
