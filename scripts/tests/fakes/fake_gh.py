#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Stand-in for `gh release ...` in the sign_release.py tests: one release kept in a directory.

$FAKE_GH_DIR/release.json  {"tag": ..., "isDraft": bool, "body": str}
$FAKE_GH_DIR/assets/       the release's assets
$FAKE_GH_DIR/calls.log     one JSON argv per call
FAKE_GH_AUTH_FAIL=1: `gh auth status` fails (not logged in).
"""
import json
import os
import shutil
import sys

root = os.environ["FAKE_GH_DIR"]
meta_path = os.path.join(root, "release.json")
assets = os.path.join(root, "assets")

args = sys.argv[1:]
with open(os.path.join(root, "calls.log"), "a") as f:
    f.write(json.dumps(args) + "\n")

# Drop -R/--repo OWNER/REPO wherever it is.
for flag in ("-R", "--repo"):
    while flag in args:
        i = args.index(flag)
        del args[i:i + 2]

with open(meta_path) as f:
    meta = json.load(f)

if args == ["auth", "status"]:
    if os.environ.get("FAKE_GH_AUTH_FAIL"):
        print("You are not logged into any GitHub hosts.", file=sys.stderr)
        sys.exit(1)
    sys.exit(0)

if args[:1] != ["release"] or len(args) < 3 or args[2] != meta["tag"]:
    print(f"fake gh: release not found: {args}", file=sys.stderr)
    sys.exit(1)

cmd, rest = args[1], args[3:]
if cmd == "view":
    fields = rest[rest.index("--json") + 1].split(",")
    print(json.dumps({k: meta[k] for k in fields}))
elif cmd == "download":
    dest = rest[rest.index("-D") + 1]
    os.makedirs(dest, exist_ok=True)
    for name in os.listdir(assets):
        shutil.copy(os.path.join(assets, name), dest)
elif cmd == "upload":
    for path in rest:
        if not path.startswith("-"):
            shutil.copy(path, assets)
elif cmd == "edit":
    for a in rest:
        if a == "--draft=false":
            meta["isDraft"] = False
    if "--notes-file" in rest:
        with open(rest[rest.index("--notes-file") + 1]) as f:
            meta["body"] = f.read()
    with open(meta_path, "w") as f:
        json.dump(meta, f)
else:
    print(f"fake gh: unsupported {args}", file=sys.stderr)
    sys.exit(2)
