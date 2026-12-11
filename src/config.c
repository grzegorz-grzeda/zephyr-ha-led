/* SPDX-License-Identifier: Apache-2.0 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/settings/settings.h>

#include "app.h"

struct app_config app_cfg = {
	.mqtt_host = CONFIG_APP_MQTT_HOST,
	.mqtt_port = CONFIG_APP_MQTT_PORT,
	.topic_prefix = CONFIG_APP_MQTT_TOPIC_PREFIX,
	.discovery_prefix = CONFIG_APP_HA_DISCOVERY_PREFIX,
	.led_max_pct = CONFIG_APP_LED_MAX_BRIGHTNESS_PCT,
	.led_fade_ms = CONFIG_APP_LED_TRANSITION_MS,
	.led_count = CONFIG_APP_LED_COUNT,
	.led_pin = CONFIG_APP_LED_PIN,
	.led_speed = CONFIG_APP_LED_FX_SPEED,
	.th_interval_s = CONFIG_APP_TH_INTERVAL,
	.led_boot = BOOT_LAST,
	.fw_url = CONFIG_APP_FW_URL,
	.ntp_server = CONFIG_APP_NTP_SERVER,
	.tz = CONFIG_APP_TZ,
	/* relay_boot: all BOOT_OFF (0), never switch mains loads on by surprise */
};

static char device_id[2 * 8 + 1];

const char *app_device_id(void)
{
	return device_id;
}

/* Values are strings, written with `settings write string app/<key> <value>`. */
static int read_str(size_t len, settings_read_cb read_cb, void *cb_arg, char *dst, size_t size)
{
	if (len >= size) {
		return -ENOMEM;
	}
	int rc = read_cb(cb_arg, dst, len);

	if (rc < 0) {
		return rc;
	}
	/* `settings write string` stores no terminating NUL. */
	dst[rc] = '\0';
	return 0;
}

static int app_set(const char *key, size_t len, settings_read_cb read_cb, void *cb_arg)
{
	char port[8]; /* short values: numbers, boot policies */

	if (!strcmp(key, "host")) {
		return read_str(len, read_cb, cb_arg, app_cfg.mqtt_host, sizeof(app_cfg.mqtt_host));
	} else if (!strcmp(key, "port")) {
		int rc = read_str(len, read_cb, cb_arg, port, sizeof(port));

		if (rc == 0) {
			app_cfg.mqtt_port = (uint16_t)strtoul(port, NULL, 10);
		}
		return rc;
	} else if (!strcmp(key, "max_bri")) {
		int rc = read_str(len, read_cb, cb_arg, port, sizeof(port));

		if (rc == 0) {
			app_cfg.led_max_pct = CLAMP(strtoul(port, NULL, 10), 1, 100);
		}
		return rc;
	} else if (!strcmp(key, "led_count")) {
		int rc = read_str(len, read_cb, cb_arg, port, sizeof(port));

		if (rc == 0) {
			app_cfg.led_count = CLAMP(strtoul(port, NULL, 10), 1, LED_COUNT_MAX);
		}
		return rc;
	} else if (!strcmp(key, "led_pin")) {
		int rc = read_str(len, read_cb, cb_arg, port, sizeof(port));
		int pin = rc == 0 ? (int)strtoul(port, NULL, 10) : -1;

		if (led_pin_valid(pin)) {
			app_cfg.led_pin = (uint8_t)pin;
		}
		return rc;
	} else if (!strcmp(key, "fx_speed")) {
		int rc = read_str(len, read_cb, cb_arg, port, sizeof(port));

		if (rc == 0) {
			app_cfg.led_speed =
				CLAMP(strtoul(port, NULL, 10), LED_SPEED_MIN, LED_SPEED_MAX);
		}
		return rc;
	} else if (!strcmp(key, "fx_reverse")) {
		int rc = read_str(len, read_cb, cb_arg, port, sizeof(port));

		if (rc == 0) {
			app_cfg.led_reverse = port[0] == '1';
		}
		return rc;
	} else if (!strcmp(key, "th_interval")) {
		int rc = read_str(len, read_cb, cb_arg, port, sizeof(port));

		if (rc == 0) {
			app_cfg.th_interval_s =
				CLAMP(strtoul(port, NULL, 10), TH_INTERVAL_MIN, TH_INTERVAL_MAX);
		}
		return rc;
	} else if (!strcmp(key, "t_offset") || !strcmp(key, "h_offset")) {
		bool t = key[0] == 't';
		int32_t max = t ? TH_T_OFFSET_MAX : TH_H_OFFSET_MAX;
		int rc = read_str(len, read_cb, cb_arg, port, sizeof(port));

		if (rc == 0) {
			int16_t v = (int16_t)CLAMP(strtol(port, NULL, 10), -max, max);

			*(t ? &app_cfg.t_offset : &app_cfg.h_offset) = v;
		}
		return rc;
	} else if (!strcmp(key, "fade_ms")) {
		int rc = read_str(len, read_cb, cb_arg, port, sizeof(port));

		if (rc == 0) {
			app_cfg.led_fade_ms = (uint16_t)MIN(strtoul(port, NULL, 10), 60000);
		}
		return rc;
	} else if (!strcmp(key, "led_boot")) {
		int rc = read_str(len, read_cb, cb_arg, port, sizeof(port));

		rc = rc ?: boot_policy_parse(port);
		app_cfg.led_boot = rc >= 0 ? (uint8_t)rc : app_cfg.led_boot;
		return rc < 0 ? rc : 0;
	} else if (!strncmp(key, "relay", 5) && key[5] >= '1' &&
		   key[5] < '1' + (int)ARRAY_SIZE(app_cfg.relay_boot)) {
		int n = key[5] - '1';
		int rc = read_str(len, read_cb, cb_arg, port, sizeof(port));

		if (rc) {
			return rc;
		} else if (!strcmp(key + 6, "_boot")) {
			rc = boot_policy_parse(port);
			app_cfg.relay_boot[n] = rc >= 0 ? (uint8_t)rc : app_cfg.relay_boot[n];
			return rc < 0 ? rc : 0;
		} else if (!strcmp(key + 6, "_auto")) {
			app_cfg.relay_auto_s[n] = MIN(strtoul(port, NULL, 10), 86400);
			return 0;
		}
		return -ENOENT;
	} else if (!strcmp(key, "fw_url")) {
		return read_str(len, read_cb, cb_arg, app_cfg.fw_url, sizeof(app_cfg.fw_url));
	} else if (!strcmp(key, "ntp")) {
		return read_str(len, read_cb, cb_arg, app_cfg.ntp_server,
				sizeof(app_cfg.ntp_server));
	} else if (!strcmp(key, "tz")) {
		return read_str(len, read_cb, cb_arg, app_cfg.tz, sizeof(app_cfg.tz));
	} else if (!strcmp(key, "user")) {
		return read_str(len, read_cb, cb_arg, app_cfg.mqtt_user, sizeof(app_cfg.mqtt_user));
	} else if (!strcmp(key, "pass")) {
		return read_str(len, read_cb, cb_arg, app_cfg.mqtt_pass, sizeof(app_cfg.mqtt_pass));
	} else if (!strcmp(key, "admin")) {
		char pass[64];
		int rc = read_str(len, read_cb, cb_arg, pass, sizeof(pass));

		if (rc == 0) {
			web_set_admin(pass);
		}
		return rc;
	} else if (!strcmp(key, "api_token")) {
		char tok[33];
		int rc = read_str(len, read_cb, cb_arg, tok, sizeof(tok));

		if (rc == 0) {
			web_set_token(tok);
		}
		return rc;
	} else if (!strcmp(key, "prefix")) {
		return read_str(len, read_cb, cb_arg, app_cfg.topic_prefix,
				sizeof(app_cfg.topic_prefix));
	} else if (!strcmp(key, "discovery")) {
		return read_str(len, read_cb, cb_arg, app_cfg.discovery_prefix,
				sizeof(app_cfg.discovery_prefix));
	}
	return -ENOENT;
}

SETTINGS_STATIC_HANDLER_DEFINE(app, "app", NULL, app_set, NULL, NULL);

int app_config_save(const char *key, const char *val)
{
	char name[24];

	snprintf(name, sizeof(name), "app/%s", key);
	/* Stored like `settings write string`: the characters, no NUL. */
	return settings_save_one(name, val, strlen(val));
}

int app_config_save_policy(const char *key, uint8_t policy)
{
	return app_config_save(key, boot_policy_name(policy));
}

int app_config_init(void)
{
	uint8_t id[8];
	ssize_t n = hwinfo_get_device_id(id, sizeof(id));

	for (ssize_t i = 0; i < n; i++) {
		snprintf(&device_id[2 * i], 3, "%02x", id[i]);
	}
	return n > 0 ? 0 : -EIO;
}
