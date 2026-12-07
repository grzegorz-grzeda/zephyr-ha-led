/* SPDX-License-Identifier: Apache-2.0 */
/*
 * LED strip: color, brightness, output cap, effects and transitions.
 *
 * A command sets the target state. The displayed color and brightness fade
 * from what is shown now to the target over the transition time. Effects
 * shape each pixel on top of that. A delayed work item renders every
 * TICK_MS while an effect runs or a fade is in progress, and stops after.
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

static struct shown shown_at(int64_t now)
{
	if (!fading(now)) {
		return to;
	}
	uint32_t p = (uint32_t)((now - fade_start) * 1024 / fade_ms);

	return (struct shown){
		.r = lerp8(from.r, to.r, p),
		.g = lerp8(from.g, to.g, p),
		.b = lerp8(from.b, to.b, p),
		.bri = lerp8(from.bri, to.bri, p),
	};
}

/* Hue 0-255 at full saturation and value. */
static struct led_rgb hue(uint8_t h)
{
	uint8_t region = h / 43;
	uint8_t up = (uint8_t)((h - region * 43) * 6);
	uint8_t down = 255 - up;

	switch (region) {
	case 0:
		return (struct led_rgb){.r = 255, .g = up, .b = 0};
	case 1:
		return (struct led_rgb){.r = down, .g = 255, .b = 0};
	case 2:
		return (struct led_rgb){.r = 0, .g = 255, .b = up};
	case 3:
		return (struct led_rgb){.r = 0, .g = down, .b = 255};
	case 4:
		return (struct led_rgb){.r = up, .g = 0, .b = 255};
	default:
		return (struct led_rgb){.r = 255, .g = 0, .b = down};
	}
}

/* One pixel of the effect: its color and level (0-255). */
static void effect_pixel(size_t i, uint32_t t, const struct shown *base, struct led_rgb *c,
			 uint8_t *level)
{
	*c = (struct led_rgb){.r = base->r, .g = base->g, .b = base->b};
	*level = 255;

	switch (state.effect) {
	case FX_RAINBOW: /* hue wheel, one turn every ~4 s, spread along the strip */
		*c = hue((uint8_t)(t / 16 + i * 256 / STRIP_LEN));
		break;
	case FX_BREATHE: { /* 4 s period, eased so it lingers when dim */
		uint32_t ph = t % 4000;
		uint32_t tri = ph < 2000 ? ph * 255 / 2000 : (4000 - ph) * 255 / 2000;

		*level = (uint8_t)(20 + tri * tri / 255 * 235 / 255);
		break;
	}
	case FX_CHASE: { /* a dot with a tail runs along the strip; blinks on one LED */
		uint32_t d = (t / 60 + STRIP_LEN - i) % STRIP_LEN;

		if (STRIP_LEN == 1) {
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

/* Brightness is HA's 0-255; level and the output cap (percent) apply on top. */
static uint8_t out(uint8_t c, uint8_t level, uint8_t bri)
{
	return (uint8_t)((uint32_t)c * level * bri * app_cfg.led_max_pct / (255U * 255U * 100U));
}

/* Render the frame for `now`. Returns true while more frames are needed. */
static bool render(int64_t now)
{
	struct shown s = shown_at(now);
	uint32_t t = (uint32_t)(now - fx_start);

	for (size_t i = 0; i < STRIP_LEN; i++) {
		struct led_rgb c;
		uint8_t level;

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
	return led_set(&state);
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
	return 0;
}

int led_set(const struct led_state *s)
{
	return led_set_fade(s, 0);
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

/* Shell: led on | off | rgb <r> <g> <b> [ms] | bri <0-255> | fx [name] | max [1-100] */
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
	int rc = led_set_fade(&s, argc > 4 ? strtoul(argv[4], NULL, 0) : 0);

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

SHELL_STATIC_SUBCMD_SET_CREATE(led_cmds,
	SHELL_CMD(on, NULL, "Turn on", cmd_on_off),
	SHELL_CMD(off, NULL, "Turn off", cmd_on_off),
	SHELL_CMD_ARG(rgb, NULL, "Set color: rgb <r> <g> <b> [fade ms]", cmd_rgb, 4, 1),
	SHELL_CMD_ARG(bri, NULL, "Set brightness: bri <0-255>", cmd_bri, 2, 0),
	SHELL_CMD_ARG(fx, NULL, "Effects: fx [name]", cmd_fx, 1, 1),
	SHELL_CMD_ARG(max, NULL, "Output cap, stored: max [1-100]", cmd_max, 1, 1),
	SHELL_SUBCMD_SET_END);
SHELL_CMD_REGISTER(led, &led_cmds, "LED strip", NULL);
