/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Optional climate sensors on I2C0 (SDA GPIO6, SCL GPIO7), looked for at boot
 * (SPEC-0002): temperature and humidity from the first of SHT3x 0x44, SHT3x
 * 0x45, AHT20 0x38; pressure from a BMP280 at 0x76 or 0x77 (Zephyr's BME280
 * driver, forced mode). Without any the device simply has no climate
 * readings: no Home Assistant entities, nothing on the Status tab.
 *
 * A delayed work item reads them every app/th_interval seconds (single shot,
 * so the sensors do not warm themselves) and adds the offsets app/t_offset and
 * app/h_offset (tenths of °C and %RH; a sensor next to the ESP32 reads warm).
 * Pressure is absolute (station) pressure, no offset.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/logging/log.h>
#include <zephyr/shell/shell.h>

#include <node/node.h>

#include "app.h"

LOG_MODULE_REGISTER(climate, LOG_LEVEL_INF);

static const struct {
	const struct device *dev;
	const char *name;
} candidates[] = {
	{DEVICE_DT_GET(DT_NODELABEL(sht3x_44)), "SHT3x"},
	{DEVICE_DT_GET(DT_NODELABEL(sht3x_45)), "SHT3x"},
	{DEVICE_DT_GET(DT_NODELABEL(aht20_38)), "AHT20"},
};

static const struct device *const baro_candidates[] = {
	DEVICE_DT_GET(DT_NODELABEL(bmp280_76)),
	DEVICE_DT_GET(DT_NODELABEL(bmp280_77)),
};

static const struct device *sensor; /* temperature, humidity */
static const char *sensor_name;
static const struct device *baro;   /* pressure */
static struct climate reading;
static K_MUTEX_DEFINE(lock);

static void read_handler(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(read_work, read_handler);

/* A sensor value × scale (micro-units / div), rounded half away from zero. */
static int32_t scaled(const struct sensor_value *v, int64_t div)
{
	int64_t micro = (int64_t)v->val1 * 1000000 + v->val2;

	return (int32_t)((micro + (micro < 0 ? -div / 2 : div / 2)) / div);
}

static int measure_th(struct climate *out)
{
	struct sensor_value t, h;
	int rc = sensor_sample_fetch(sensor);

	rc = rc ?: sensor_channel_get(sensor, SENSOR_CHAN_AMBIENT_TEMP, &t);
	rc = rc ?: sensor_channel_get(sensor, SENSOR_CHAN_HUMIDITY, &h);
	if (rc) {
		return rc;
	}
	out->t = scaled(&t, 100000) + app_cfg.t_offset; /* tenths */
	out->h = CLAMP(scaled(&h, 100000) + app_cfg.h_offset, 0, 1000);
	out->ok = true;
	return 0;
}

static int measure_p(struct climate *out)
{
	struct sensor_value p;
	int rc = sensor_sample_fetch(baro);

	rc = rc ?: sensor_channel_get(baro, SENSOR_CHAN_PRESS, &p);
	if (rc) {
		return rc;
	}
	out->p = scaled(&p, 1000); /* kPa → hPa × 10 */
	out->p_ok = true;
	return 0;
}

static void read_handler(struct k_work *work)
{
	struct climate c = {0};
	int rc;

	if (sensor) {
		rc = measure_th(&c);
		if (rc) {
			LOG_WRN("%s read failed: %d", sensor_name, rc);
		}
	}
	if (baro) {
		rc = measure_p(&c);
		if (rc) {
			LOG_WRN("BMP280 read failed: %d", rc);
		}
	}
	k_mutex_lock(&lock, K_FOREVER);
	bool changed = c.ok != reading.ok || c.t != reading.t || c.h != reading.h ||
		       c.p_ok != reading.p_ok || c.p != reading.p;

	reading = c;
	k_mutex_unlock(&lock);
	if (changed || c.ok || c.p_ok) {
		ha_climate_changed();
	}
	k_work_reschedule(&read_work, K_SECONDS(app_cfg.th_interval_s));
}

int climate_init(void)
{
	for (size_t i = 0; i < ARRAY_SIZE(candidates) && !sensor; i++) {
		if (device_is_ready(candidates[i].dev)) {
			sensor = candidates[i].dev;
			sensor_name = candidates[i].name;
			LOG_INF("%s at %s", sensor_name, sensor->name);
		}
	}
	for (size_t i = 0; i < ARRAY_SIZE(baro_candidates) && !baro; i++) {
		if (device_is_ready(baro_candidates[i])) {
			baro = baro_candidates[i];
			LOG_INF("BMP280 at %s", baro->name);
		}
	}
	if (!sensor && !baro) {
		LOG_INF("no climate sensor");
		return -ENODEV;
	}
	k_work_reschedule(&read_work, K_NO_WAIT);
	return 0;
}

bool climate_present(void)
{
	return sensor != NULL;
}

const char *climate_name(void)
{
	return sensor_name;
}

bool climate_has_pressure(void)
{
	return baro != NULL;
}

struct climate climate_get(void)
{
	k_mutex_lock(&lock, K_FOREVER);
	struct climate c = reading;

	k_mutex_unlock(&lock);
	return c;
}

int climate_set_interval(uint16_t s)
{
	app_cfg.th_interval_s = CLAMP(s, TH_INTERVAL_MIN, TH_INTERVAL_MAX);
	if (sensor || baro) {
		k_work_reschedule(&read_work, K_NO_WAIT);
	}
	return 0;
}

int climate_set_offsets(int16_t t, int16_t h)
{
	app_cfg.t_offset = CLAMP(t, -TH_T_OFFSET_MAX, TH_T_OFFSET_MAX);
	app_cfg.h_offset = CLAMP(h, -TH_H_OFFSET_MAX, TH_H_OFFSET_MAX);
	if (sensor || baro) {
		k_work_reschedule(&read_work, K_NO_WAIT);
	}
	return 0;
}

/* Diagnostics (<base>/diag, the Status tab): the readings there are. */
int node_app_diag_extra(char *buf, size_t len)
{
	struct climate c = climate_get();
	char j[96];
	int n = climate_json(j, sizeof(j), &c);

	if (n <= 0) {
		return 0;
	}
	j[n - 1] = '\0'; /* {"a":1,"b":2} → ,"a":1,"b":2 */
	return snprintf(buf, len, ",%s", j + 1);
}

/* Shell: climate | climate interval [s] | climate offset [t h] (°C, %RH, e.g. -1.5 0) */
static int cmd_climate(const struct shell *sh, size_t argc, char **argv)
{
	struct climate c = climate_get();
	char t[12], h[12];

	if (!sensor && !baro) {
		shell_print(sh, "no climate sensor (I2C0: SDA GPIO6, SCL GPIO7; SHT3x 0x44/0x45, "
				"AHT20 0x38, BMP280 0x76/0x77)");
		return 0;
	}
	if (sensor && !c.ok) {
		shell_print(sh, "%s (%s): no reading", sensor_name, sensor->name);
	} else if (sensor) {
		climate_format(t, sizeof(t), c.t);
		climate_format(h, sizeof(h), c.h);
		shell_print(sh, "%s (%s): %s °C, %s %%RH", sensor_name, sensor->name, t, h);
	}
	if (baro && !c.p_ok) {
		shell_print(sh, "BMP280 (%s): no reading", baro->name);
	} else if (baro) {
		climate_format(t, sizeof(t), c.p);
		shell_print(sh, "BMP280 (%s): %s hPa", baro->name, t);
	}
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
		int rc = app_config_set_num("th_interval", (long)s);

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
		int rc = app_config_set_num("t_offset", tv);

		rc = rc ?: app_config_set_num("h_offset", hv);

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
SHELL_CMD_REGISTER(climate, &climate_cmds, "Temperature, humidity, pressure (SHT3x/AHT20, BMP280)", cmd_climate);
