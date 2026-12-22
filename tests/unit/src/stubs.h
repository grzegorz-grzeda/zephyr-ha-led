/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ZLED_TEST_STUBS_H_
#define ZLED_TEST_STUBS_H_

#include <stdbool.h>

/* What the fake climate_present() answers (an SHT3x found at boot). */
extern bool zled_test_climate_present;
/* Its chip name when present (NULL: "SHT3x"), and whether a BMP280 was found. */
extern const char *zled_test_climate_name;
extern bool zled_test_pressure;

#endif
