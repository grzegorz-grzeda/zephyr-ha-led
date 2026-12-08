/* SPDX-License-Identifier: Apache-2.0 */
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>
#include <zephyr/dfu/mcuboot.h>
#include <zephyr/app_version.h>

#include "app.h"

LOG_MODULE_REGISTER(app, LOG_LEVEL_INF);

int main(void)
{
	app_config_init();
	LOG_INF("zephyr-ha-led %s, device %s", APP_VERSION_STRING, app_device_id());

	/* Booted fine: keep this image, so MCUboot doesn't revert it. */
	if (!boot_is_img_confirmed()) {
		boot_write_img_confirmed();
		LOG_INF("image confirmed");
	}

	settings_subsys_init();
	settings_load();

	diag_init();

	led_init();
	relay_init();
	wifi_start();
	mqtt_ha_start();
	return 0;
}
