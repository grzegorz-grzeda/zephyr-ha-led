#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""The real imgtool, with each subcommand logged to $IMGTOOL_LOG (tests check what ran).

IMGTOOL_FAIL_SIGN=1: `sign` fails (after being logged).
"""
import os
import sys

from imgtool.main import imgtool

sub = sys.argv[1] if len(sys.argv) > 1 else ""
with open(os.environ["IMGTOOL_LOG"], "a") as f:
    f.write(sub + "\n")
if sub == "sign" and os.environ.get("IMGTOOL_FAIL_SIGN"):
    print("Error: signing failed (test)", file=sys.stderr)
    sys.exit(1)
sys.argv[0] = "imgtool"
imgtool()
