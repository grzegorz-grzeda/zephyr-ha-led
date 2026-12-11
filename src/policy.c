/* SPDX-License-Identifier: Apache-2.0 */
/* Boot policies of the light and relays (enum boot_policy). Pure C, unit-tested. */
#include <errno.h>
#include <string.h>
#include <zephyr/sys/util.h>

#include "app.h"

static const char *const policy_names[] = {"off", "on", "last"};

const char *boot_policy_name(uint8_t p)
{
	return p < ARRAY_SIZE(policy_names) ? policy_names[p] : "?";
}

int boot_policy_parse(const char *s)
{
	for (size_t i = 0; i < ARRAY_SIZE(policy_names); i++) {
		if (!strcmp(s, policy_names[i])) {
			return (int)i;
		}
	}
	return -EINVAL;
}

bool boot_policy_apply(uint8_t policy, bool last)
{
	return policy == BOOT_ON || (policy == BOOT_LAST && last);
}
