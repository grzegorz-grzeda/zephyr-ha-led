/* SPDX-License-Identifier: Apache-2.0 */
/* Boot policies of the light and relays: what is on after a power cut. */
#include <errno.h>
#include <zephyr/ztest.h>

#include "app.h"

ZTEST(policy, test_names_round_trip)
{
	for (uint8_t p = BOOT_OFF; p <= BOOT_LAST; p++) {
		zassert_equal(boot_policy_parse(boot_policy_name(p)), p);
	}
	zassert_str_equal(boot_policy_name(7), "?");
	zassert_equal(boot_policy_parse("On"), -EINVAL, "names are lower case");
	zassert_equal(boot_policy_parse(""), -EINVAL);
}

ZTEST(policy, test_apply)
{
	zassert_false(boot_policy_apply(BOOT_OFF, true));
	zassert_true(boot_policy_apply(BOOT_ON, false));
	zassert_true(boot_policy_apply(BOOT_LAST, true));
	zassert_false(boot_policy_apply(BOOT_LAST, false));
	zassert_false(boot_policy_apply(7, true), "unknown policy: off");
}

ZTEST_SUITE(policy, NULL, NULL, NULL, NULL, NULL);
