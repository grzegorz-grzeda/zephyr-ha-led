/* SPDX-License-Identifier: Apache-2.0 */
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/app_version.h>
#include <node/id.h>
#include <node/node.h>

#include "app.h"

LOG_MODULE_REGISTER(app, LOG_LEVEL_INF);

/* BOOT button, short press: toggle the light. */
void node_app_button_short(void)
{
	struct led_state s = led_get();

	s.on = !s.on;
	led_set(&s);
	ha_state_changed();
}

/* BOOT button held 10 s: the light turns red, then the Node core erases the settings. */
void node_app_factory_armed(void)
{
	static const struct led_state red = {.on = true, .brightness = 255, .r = 255};

	led_set_fade(&red, 0);
}

int main(void)
{
	node_init(); /* Device ID, host name, settings, diagnostics, watchdog */
	LOG_INF("zephyr-ha-led %s, device %s", APP_VERSION_STRING, node_device_id());

	led_init();
	relay_init();
	climate_init();

	node_start(); /* clock, BOOT button, Wi-Fi or Setup mode, page, MQTT */
	return 0;
}
