/* SPDX-License-Identifier: Apache-2.0 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/led_strip.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>
#include <zephyr/shell/shell.h>

#include "app.h"

LOG_MODULE_REGISTER(led, LOG_LEVEL_INF);

#define STRIP_NODE DT_ALIAS(led_strip)
#define STRIP_LEN  DT_PROP(STRIP_NODE, chain_length)

static const struct device *const strip = DEVICE_DT_GET(STRIP_NODE);
static struct led_rgb pixels[STRIP_LEN];
static struct led_state state = {.brightness = 255, .r = 255, .g = 255, .b = 255};
static K_MUTEX_DEFINE(lock);

/* Brightness is HA's 0-255; the output cap (percent) applies on top. */
static uint8_t scale(uint8_t c, uint8_t brightness)
{
	return (uint8_t)((c * brightness * app_cfg.led_max_pct) / (255 * 100));
}

static int apply(void)
{
	struct led_rgb px = {0};

	if (state.on) {
		px.r = scale(state.r, state.brightness);
		px.g = scale(state.g, state.brightness);
		px.b = scale(state.b, state.brightness);
	}
	for (size_t i = 0; i < STRIP_LEN; i++) {
		pixels[i] = px;
	}
	return led_strip_update_rgb(strip, pixels, STRIP_LEN);
}

int led_init(void)
{
	if (!device_is_ready(strip)) {
		LOG_ERR("LED strip not ready");
		return -ENODEV;
	}
	return led_set(&state);
}

struct led_state led_get(void)
{
	k_mutex_lock(&lock, K_FOREVER);
	struct led_state s = state;

	k_mutex_unlock(&lock);
	return s;
}

int led_set(const struct led_state *s)
{
	k_mutex_lock(&lock, K_FOREVER);
	state = *s;
	int rc = apply();

	k_mutex_unlock(&lock);
	if (rc) {
		LOG_ERR("LED update failed: %d", rc);
	}
	return rc;
}

int led_set_max_pct(uint8_t pct)
{
	char val[4];

	pct = CLAMP(pct, 1, 100);
	snprintf(val, sizeof(val), "%u", pct);
	k_mutex_lock(&lock, K_FOREVER);
	app_cfg.led_max_pct = pct;
	int rc = apply();

	k_mutex_unlock(&lock);
	/* Stored like `settings write string`: the characters, no NUL. */
	int src = settings_save_one("app/max_bri", val, strlen(val));

	return rc ?: src;
}

/* Shell: led on | off | rgb <r> <g> <b> | bri <0-255> | max [1-100] */
static int cmd_on_off(const struct shell *sh, size_t argc, char **argv)
{
	struct led_state s = led_get();

	s.on = argv[0][1] == 'n';
	mqtt_ha_state_changed();
	return led_set(&s);
}

static int cmd_rgb(const struct shell *sh, size_t argc, char **argv)
{
	struct led_state s = led_get();

	s.on = true;
	s.r = (uint8_t)strtoul(argv[1], NULL, 0);
	s.g = (uint8_t)strtoul(argv[2], NULL, 0);
	s.b = (uint8_t)strtoul(argv[3], NULL, 0);
	mqtt_ha_state_changed();
	return led_set(&s);
}

static int cmd_bri(const struct shell *sh, size_t argc, char **argv)
{
	struct led_state s = led_get();

	s.brightness = (uint8_t)strtoul(argv[1], NULL, 0);
	mqtt_ha_state_changed();
	return led_set(&s);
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
	SHELL_CMD_ARG(rgb, NULL, "Set color: rgb <r> <g> <b>", cmd_rgb, 4, 0),
	SHELL_CMD_ARG(bri, NULL, "Set brightness: bri <0-255>", cmd_bri, 2, 0),
	SHELL_CMD_ARG(max, NULL, "Output cap, stored: max [1-100]", cmd_max, 1, 1),
	SHELL_SUBCMD_SET_END);
SHELL_CMD_REGISTER(led, &led_cmds, "LED strip", NULL);
