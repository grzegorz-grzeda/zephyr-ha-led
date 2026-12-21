#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Stand-in for `keepassxc-cli attachment-export --stdout DB ENTRY ATTACHMENT` in the tests.

Writes $FAKE_KP_KEY to stdout and logs to $FAKE_KP_LOG (JSON): argv, the file stdout points
to, its mode and the core-dump limit it inherited.
FAKE_KP_SIGNAL=INT|TERM: then sends that signal to the caller (the owner's Ctrl-C, a kill) and
waits to be killed. FAKE_KP_RC=N: exit N after writing. FAKE_KP_EMPTY=1: write nothing.
"""
import json
import os
import resource
import signal
import stat
import sys
import time

out = os.readlink("/proc/self/fd/1")
mode = stat.S_IMODE(os.fstat(1).st_mode)
with open(os.environ["FAKE_KP_LOG"], "a") as f:
    f.write(json.dumps({"argv": sys.argv[1:], "stdout": out, "mode": mode,
                        "core": list(resource.getrlimit(resource.RLIMIT_CORE))}) + "\n")

if not os.environ.get("FAKE_KP_EMPTY"):
    with open(os.environ["FAKE_KP_KEY"], "rb") as f:
        sys.stdout.buffer.write(f.read())
    sys.stdout.flush()

sig = os.environ.get("FAKE_KP_SIGNAL")
if sig:
    os.kill(os.getppid(), getattr(signal, "SIG" + sig))
    time.sleep(30)
sys.exit(int(os.environ.get("FAKE_KP_RC", "0")))
