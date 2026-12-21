#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check the keys an MCUboot build embeds (CI, production build).

    scripts/check_mcuboot_key.py BUILD/mcuboot/zephyr [--fp SHA256]

MCUboot's build turns every SB_CONFIG_BOOT_SIGNATURE_KEY_FILE entry into a C array in
autogen-pubkey*.c. Exit 0 only when there is exactly one such array and the SHA-256 of its
bytes (the DER public key) is --fp, by default the production key home-fw-signing-a.
"""
import argparse
import glob
import hashlib
import os
import re
import sys

from mcuboot_image import PRODUCTION_KEY_FP

ARRAY = re.compile(r"const\s+unsigned\s+char\s+(\w+)\s*\[\]\s*=\s*\{([^}]*)\}", re.S)


def embedded_keys(build_dir):
    """{array name: DER bytes} of every key in the build's autogen-pubkey*.c."""
    keys = {}
    for path in sorted(glob.glob(os.path.join(build_dir, "autogen-pubkey*.c"))):
        with open(path) as f:
            for name, body in ARRAY.findall(f.read()):
                keys[f"{os.path.basename(path)}:{name}"] = bytes(
                    int(h, 16) for h in re.findall(r"0x([0-9a-fA-F]{2})", body))
    return keys


def main(argv):
    p = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    p.add_argument("build_dir", help="the MCUboot image's zephyr/ build directory")
    p.add_argument("--fp", default=PRODUCTION_KEY_FP, help="expected SHA-256 (hex)")
    args = p.parse_args(argv)
    keys = embedded_keys(args.build_dir)
    if len(keys) != 1:
        print(f"error: {len(keys)} keys embedded ({', '.join(keys) or 'none'}), "
              "expected exactly one", file=sys.stderr)
        return 1
    (name, der), = keys.items()
    fp = hashlib.sha256(der).hexdigest()
    if fp != args.fp.lower():
        print(f"error: {name} has SHA-256 {fp}, expected {args.fp}", file=sys.stderr)
        return 1
    print(f"MCUboot embeds one key, SHA-256 {fp}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
