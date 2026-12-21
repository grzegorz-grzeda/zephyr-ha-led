#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Run scripts/sign_release.py with a test key standing in for the production key.

    sign_release_test_key.py FINGERPRINT ARGS...

The tests cannot sign with home-fw-signing-a, so this replaces the script's EXPECTED_FP (a
module constant, no option or environment variable in the script itself) and runs its main().
"""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
import sign_release  # noqa: E402

sign_release.EXPECTED_FP = sys.argv[1]
sys.exit(sign_release.main(sys.argv[2:]))
