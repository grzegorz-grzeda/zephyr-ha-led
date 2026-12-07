/* SPDX-License-Identifier: Apache-2.0 */
#include <stdlib.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/logging/log.h>
#include <zephyr/shell/shell.h>

#include "app.h"

LOG_MODULE_REGISTER(relay, LOG_LEVEL_INF);

#define USER_NODE DT_PATH(zephyr_user)

static const struct gpio_dt_spec relays[] = {
	DT_FOREACH_PROP_ELEM_SEP(USER_NODE, relay_gpios, GPIO_DT_SPEC_GET_BY_IDX, (,))
};
static atomic_t states;

int relay_count(void)
{
	return ARRAY_SIZE(relays);
}

bool relay_get(int idx)
{
	return atomic_test_bit(&states, idx);
}

int relay_set(int idx, bool on)
{
	if (idx < 0 || idx >= relay_count()) {
		return -EINVAL;
	}
	int rc = gpio_pin_set_dt(&relays[idx], on);

	if (rc == 0) {
		atomic_set_bit_to(&states, idx, on);
		mqtt_ha_relay_changed(idx);
		LOG_INF("relay %d %s", idx + 1, on ? "on" : "off");
	}
	return rc;
}

int relay_init(void)
{
	for (int i = 0; i < relay_count(); i++) {
		/* Off at boot: never switch mains loads on by surprise. */
		int rc = gpio_pin_configure_dt(&relays[i], GPIO_OUTPUT_INACTIVE);

		if (rc) {
			LOG_ERR("relay %d: %d", i + 1, rc);
			return rc;
		}
	}
	return 0;
}

/* Shell: relay | relay <1-n> on|off|toggle */
static int cmd_relay(const struct shell *sh, size_t argc, char **argv)
{
	if (argc == 3) {
		int idx = (int)strtol(argv[1], NULL, 10) - 1;
		bool on = !strcmp(argv[2], "on") ||
			  (!strcmp(argv[2], "toggle") && !relay_get(idx));

		if (strcmp(argv[2], "on") && strcmp(argv[2], "off") && strcmp(argv[2], "toggle")) {
			shell_error(sh, "use on, off or toggle");
			return -EINVAL;
		}
		int rc = relay_set(idx, on);

		if (rc) {
			shell_error(sh, "relay %s: %d", argv[1], rc);
			return rc;
		}
	} else if (argc != 1) {
		shell_help(sh);
		return -EINVAL;
	}
	for (int i = 0; i < relay_count(); i++) {
		shell_print(sh, "relay %d (GPIO%u): %s", i + 1, relays[i].pin,
			    relay_get(i) ? "on" : "off");
	}
	return 0;
}

SHELL_CMD_ARG_REGISTER(relay, NULL, "Relays: relay [<1-n> on|off|toggle]", cmd_relay, 1, 2);
