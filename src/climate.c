/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Temperature and humidity from an optional Sensirion SHT3x on I2C0
 * (SDA GPIO6, SCL GPIO7), at address 0x44 or 0x45, whichever answers at
 * boot. Without one the device simply has no climate readings: no Home
 * Assistant entities, nothing on the Status tab.
 *
 * A delayed work item reads it every app/th_interval seconds (single shot,
 * so the sensor does not warm itself) and adds the offsets app/t_offset and
 * app/h_offset (tenths of °C and %RH; a sensor next to the ESP32 reads warm).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>
#include <zephyr/shell/shell.h>

#include "app.h"

LOG_MODULE_REGISTER(climate, LOG_LEVEL_INF);

static const struct device *const candidates[] = {
	DEVICE_DT_GET(DT_NODELABEL(sht3x_44)),
	DEVICE_DT_GET(DT_NODELABEL(sht3x_45)),
};

static const struct device *sensor;
static struct climate reading;
static K_MUTEX_DEFINE(lock);

static void read_handler(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(read_work, read_handler);

/* Tenths from a sensor value, rounded half away from zero. */
static int32_t tenths(const struct sensor_value *v)
{
	int64_t micro = (int64_t)v->val1 * 1000000 + v->val2;

	return (int32_t)((micro + (micro < 0 ? -50000 : 50000)) / 100000);
}

static int measure(struct climate *out)
{
	struct sensor_value t, h;
	int rc = sensor_sample_fetch(sensor);

	rc = rc ?: sensor_channel_get(sensor, SENSOR_CHAN_AMBIENT_TEMP, &t);
	rc = rc ?: sensor_channel_get(sensor, SENSOR_CHAN_HUMIDITY, &h);
	if (rc) {
		return rc;
	}
	out->t = tenths(&t) + app_cfg.t_offset;
	out->h = CLAMP(tenths(&h) + app_cfg.h_offset, 0, 1000);
	out->ok = true;
	return 0;
}

static void read_handler(struct k_work *work)
{
	struct climate c = {0};
	int rc = measure(&c);

	if (rc) {
		LOG_WRN("read failed: %d", rc);
	}
	k_mutex_lock(&lock, K_FOREVER);
	bool changed = c.ok != reading.ok || c.t != reading.t || c.h != reading.h;

	reading = c;
	k_mutex_unlock(&lock);
	if (changed || c.ok) {
		mqtt_ha_climate_changed();
	}
	k_work_reschedule(&read_work, K_SECONDS(app_cfg.th_interval_s));
}

int climate_init(void)
{
	for (size_t i = 0; i < ARRAY_SIZE(candidates); i++) {
		if (device_is_ready(candidates[i])) {
			sensor = candidates[i];
			LOG_INF("SHT3x at %s", sensor->name);
			k_work_reschedule(&read_work, K_NO_WAIT);
			return 0;
		}
	}
	LOG_INF("no SHT3x");
	return -ENODEV;
}

bool climate_present(void)
{
	return sensor != NULL;
}

struct climate climate_get(void)
{
	k_mutex_lock(&lock, K_FOREVER);
	struct climate c = reading;

	k_mutex_unlock(&lock);
	return c;
}

int climate_format(char *buf, size_t size, int32_t tenths_val)
{
	return snprintf(buf, size, "%s%d.%d", tenths_val < 0 ? "-" : "", abs(tenths_val) / 10,
			abs(tenths_val) % 10);
}

int climate_parse_tenths(const char *s, int32_t min, int32_t max, int32_t *out)
{
	const char *p = s;
	bool neg = false;
	int32_t v = 0;
	int digits = 0, frac = -1;

	if (!s || !*s) {
		return -EINVAL;
	}
	if (*p == '-' || *p == '+') {
		neg = *p++ == '-';
	}
	for (; *p; p++) {
		if (*p == '.' && frac < 0) {
			frac = 0;
		} else if (*p >= '0' && *p <= '9' && frac < 1 && digits < 6) {
			v = v * 10 + (*p - '0');
			digits++;
			frac = frac < 0 ? -1 : frac + 1;
		} else {
			return -EINVAL;
		}
	}
	if (!digits) {
		return -EINVAL;
	}
	v = frac == 1 ? v : v * 10; /* no or empty fraction: whole units */
	v = neg ? -v : v;
	if (v < min || v > max) {
		return -ERANGE;
	}
	*out = v;
	return 0;
}

static int save_num(const char *key, int32_t v)
{
	char val[12];

	snprintf(val, sizeof(val), "%d", v);
	return app_config_save(key, val);
}

int climate_set_interval(uint16_t s)
{
	app_cfg.th_interval_s = CLAMP(s, TH_INTERVAL_MIN, TH_INTERVAL_MAX);
	if (sensor) {
		k_work_reschedule(&read_work, K_NO_WAIT);
	}
	return save_num("th_interval", app_cfg.th_interval_s);
}

int climate_set_offsets(int16_t t, int16_t h)
{
	app_cfg.t_offset = CLAMP(t, -TH_T_OFFSET_MAX, TH_T_OFFSET_MAX);
	app_cfg.h_offset = CLAMP(h, -TH_H_OFFSET_MAX, TH_H_OFFSET_MAX);
	if (sensor) {
		k_work_reschedule(&read_work, K_NO_WAIT);
	}
	int rc = save_num("t_offset", app_cfg.t_offset);

	return rc ?: save_num("h_offset", app_cfg.h_offset);
}

/* Shell: climate | climate interval [s] | climate offset [t h] (°C, %RH, e.g. -1.5 0) */
static int cmd_climate(const struct shell *sh, size_t argc, char **argv)
{
	struct climate c = climate_get();
	char t[12], h[12];

	if (!sensor) {
		shell_print(sh, "no SHT3x (I2C0: SDA GPIO6, SCL GPIO7, address 0x44 or 0x45)");
		return 0;
	}
	if (!c.ok) {
		shell_print(sh, "%s: no reading", sensor->name);
		return 0;
	}
	climate_format(t, sizeof(t), c.t);
	climate_format(h, sizeof(h), c.h);
	shell_print(sh, "%s: %s °C, %s %%RH", sensor->name, t, h);
	return 0;
}

static int cmd_interval(const struct shell *sh, size_t argc, char **argv)
{
	if (argc == 2) {
		unsigned long s = strtoul(argv[1], NULL, 10);

		if (s < TH_INTERVAL_MIN || s > TH_INTERVAL_MAX) {
			shell_error(sh, "%d-%d", TH_INTERVAL_MIN, TH_INTERVAL_MAX);
			return -EINVAL;
		}
		int rc = climate_set_interval((uint16_t)s);

		if (rc) {
			shell_error(sh, "failed: %d", rc);
			return rc;
		}
	}
	shell_print(sh, "every %u s", app_cfg.th_interval_s);
	return 0;
}

static int cmd_offset(const struct shell *sh, size_t argc, char **argv)
{
	char t[12], h[12];

	if (argc == 3) {
		int32_t tv, hv;

		if (climate_parse_tenths(argv[1], -TH_T_OFFSET_MAX, TH_T_OFFSET_MAX, &tv) ||
		    climate_parse_tenths(argv[2], -TH_H_OFFSET_MAX, TH_H_OFFSET_MAX, &hv)) {
			shell_error(sh, "temperature -10..10 °C, humidity -20..20 %%RH, e.g. -1.5 0");
			return -EINVAL;
		}
		int rc = climate_set_offsets((int16_t)tv, (int16_t)hv);

		if (rc) {
			shell_error(sh, "failed: %d", rc);
			return rc;
		}
	} else if (argc != 1) {
		shell_error(sh, "climate offset <°C> <%%RH>");
		return -EINVAL;
	}
	climate_format(t, sizeof(t), app_cfg.t_offset);
	climate_format(h, sizeof(h), app_cfg.h_offset);
	shell_print(sh, "offset %s °C, %s %%RH", t, h);
	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(climate_cmds,
	SHELL_CMD_ARG(interval, NULL, "Read interval, stored: interval [10-3600 s]", cmd_interval,
		      1, 1),
	SHELL_CMD_ARG(offset, NULL, "Offsets, stored: offset [<°C> <%RH>]", cmd_offset, 1, 2),
	SHELL_SUBCMD_SET_END);
SHELL_CMD_REGISTER(climate, &climate_cmds, "Temperature and humidity (SHT3x)", cmd_climate);
