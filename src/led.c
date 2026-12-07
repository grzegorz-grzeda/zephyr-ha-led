/* SPDX-License-Identifier: Apache-2.0 */
#include <stdlib.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/led_strip.h>
#include <zephyr/logging/log.h>
#include <zephyr/shell/shell.h>

#include "app.h"

LOG_MODULE_REGISTER(led, LOG_LEVEL_INF);

#define STRIP_NODE DT_ALIAS(led_strip)
#define STRIP_LEN  DT_PROP(STRIP_NODE, chain_length)

static const struct device *const strip = DEVICE_DT_GET(STRIP_NODE);
static struct led_rgb pixels[STRIP_LEN];
static struct led_state state = {.brightness = 255, .r = 255, .g = 255, .b = 255};
static K_MUTEX_DEFINE(lock);

static uint8_t scale(uint8_t c, uint8_t brightness)
{
	return (uint8_t)((c * brightness) / 255);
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

/* Shell: led on | led off | led rgb <r> <g> <b> | led bri <0-255> */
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

SHELL_STATIC_SUBCMD_SET_CREATE(led_cmds,
	SHELL_CMD(on, NULL, "Turn on", cmd_on_off),
	SHELL_CMD(off, NULL, "Turn off", cmd_on_off),
	SHELL_CMD_ARG(rgb, NULL, "Set color: rgb <r> <g> <b>", cmd_rgb, 4, 0),
	SHELL_CMD_ARG(bri, NULL, "Set brightness: bri <0-255>", cmd_bri, 2, 0),
	SHELL_SUBCMD_SET_END);
SHELL_CMD_REGISTER(led, &led_cmds, "LED strip", NULL);
