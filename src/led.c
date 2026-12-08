/* SPDX-License-Identifier: Apache-2.0 */
/*
 * LED strip: color, brightness, output cap, effects and transitions.
 *
 * A command sets the target state. The displayed color and brightness fade
 * from what is shown now to the target over the transition time: the color
 * through HSV (the short way round the hue wheel, so red → blue passes
 * magenta, not a dark mix), the brightness linearly. Effects shape each pixel
 * on top of that. Gamma correction maps the result to LED duty, so equal
 * steps look equal; the output cap applies after it, on the physical output.
 * A delayed work item renders every TICK_MS while an effect runs or a fade
 * is in progress, and stops after.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/led_strip.h>
#include <zephyr/logging/log.h>
#include <zephyr/random/random.h>
#include <zephyr/settings/settings.h>
#include <zephyr/shell/shell.h>

#include "app.h"

LOG_MODULE_REGISTER(led, LOG_LEVEL_INF);

#define STRIP_NODE DT_ALIAS(led_strip)
#define STRIP_LEN  DT_PROP(STRIP_NODE, chain_length)
#define TICK_MS    30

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
	FX_COUNT,
};

static const char *const fx_names[FX_COUNT] = {
	"None", "Rainbow", "Breathe", "Chase", "Fire", "Candle", "Strobe", "Twinkle",
};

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
static int64_t fade_start, fx_start;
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

static uint8_t lerp8(uint8_t a, uint8_t b, uint32_t p1024)
{
	return (uint8_t)(a + (((int32_t)b - a) * (int32_t)p1024) / 1024);
}

static bool fading(int64_t now)
{
	return fade_ms && now < fade_start + fade_ms;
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

/* One pixel of the effect: its color and level (0-255). */
static void effect_pixel(size_t i, uint32_t t, const struct shown *base, struct led_rgb *c,
			 uint8_t *level)
{
	*c = (struct led_rgb){.r = base->r, .g = base->g, .b = base->b};
	*level = 255;

	switch (state.effect) {
	case FX_RAINBOW: /* hue wheel, one turn every ~4 s, spread along the strip */
		*c = hue((uint8_t)(t / 16 + i * 256 / N));
		break;
	case FX_BREATHE: { /* 4 s period, eased so it lingers when dim */
		uint32_t ph = t % 4000;
		uint32_t tri = ph < 2000 ? ph * 255 / 2000 : (4000 - ph) * 255 / 2000;

		*level = (uint8_t)(20 + tri * tri / 255 * 235 / 255);
		break;
	}
	case FX_CHASE: { /* a dot with a tail runs along the strip; blinks on one LED */
		uint32_t d = (t / 60 + N - i) % N;

		if (N == 1) {
			*level = (t / 250) % 2 ? 255 : 30;
		} else {
			*level = d < 4 ? (uint8_t)(255 >> (2 * d)) : 0;
		}
		break;
	}
	case FX_FIRE: /* flickering orange, ignores the color */
		heat[i] = (uint8_t)((heat[i] * 3 + 90 + rand8() % 166) / 4);
		*c = (struct led_rgb){.r = 255, .g = (uint8_t)(heat[i] / 4), .b = 0};
		*level = heat[i];
		break;
	case FX_CANDLE: /* calm warm flicker, ignores the color */
		heat[i] = (uint8_t)((heat[i] * 7 + 170 + rand8() % 86) / 8);
		*c = (struct led_rgb){.r = 255, .g = 120, .b = 20};
		*level = heat[i];
		break;
	case FX_STROBE: /* 60 ms flash every 400 ms */
		*level = (t % 400) < 60 ? 255 : 0;
		break;
	case FX_TWINKLE: /* dim base, random pixels sparkle and fade */
		heat[i] = (uint8_t)(heat[i] * 7 / 8);
		if (rand8() < 6) {
			heat[i] = 255;
		}
		*level = (uint8_t)(40 + heat[i] * 215 / 255);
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

	return (uint8_t)(gamma8[perceived] * app_cfg.led_max_pct / 100U);
}

/* Render the frame for `now`. Returns true while more frames are needed. */
static bool render(int64_t now)
{
	struct shown s = shown_at(now);
	uint32_t t = (uint32_t)(now - fx_start);

	for (size_t i = 0; i < STRIP_LEN; i++) {
		struct led_rgb c;
		uint8_t level;

		if (i >= N) {
			pixels[i] = (struct led_rgb){0};
			continue;
		}
		effect_pixel(i, t, &s, &c, &level);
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
	return fading(now) || (state.effect != FX_NONE && s.bri > 0);
}

static void tick_handler(struct k_work *work)
{
	k_mutex_lock(&lock, K_FOREVER);
	bool more = render(k_uptime_get());

	k_mutex_unlock(&lock);
	if (more) {
		k_work_reschedule(&tick, K_MSEC(TICK_MS));
	}
}

int led_init(void)
{
	if (!device_is_ready(strip)) {
		LOG_ERR("LED strip not ready");
		return -ENODEV;
	}
	rng = sys_rand32_get() | 1;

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
	if (s->effect != state.effect) {
		fx_start = now;
		memset(heat, 0, sizeof(heat));
	}
	state = *s;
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
 * Shell: led on | off | rgb <r> <g> <b> [ms] | bri <0-255> | fx [name] |
 * max [1-100] | fade [ms] | boot [off|on|last]. Without [ms] changes use the default fade.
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
	SHELL_CMD_ARG(max, NULL, "Output cap, stored: max [1-100]", cmd_max, 1, 1),
	SHELL_CMD_ARG(count, NULL, "Number of LEDs, stored: count [1-300]", cmd_count, 1, 1),
	SHELL_CMD_ARG(fade, NULL, "Default fade, stored: fade [0-60000 ms]", cmd_fade, 1, 1),
	SHELL_CMD_ARG(boot, NULL, "State at power-on, stored: boot [off|on|last]", cmd_boot, 1, 1),
	SHELL_SUBCMD_SET_END);
SHELL_CMD_REGISTER(led, &led_cmds, "LED strip", NULL);
