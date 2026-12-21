# SPDX-License-Identifier: Apache-2.0
# Image configuration script of the app (sysbuild.cmake adds it after sysbuild's own
# MAIN_image_default.cmake, so these settings win): no signing key, a hash-only image.
set_config_string(${ZCMAKE_APPLICATION} CONFIG_MCUBOOT_SIGNATURE_KEY_FILE "")
set_config_bool(${ZCMAKE_APPLICATION} CONFIG_MCUBOOT_GENERATE_UNSIGNED_IMAGE y)
