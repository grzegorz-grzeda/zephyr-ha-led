#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Sign a zled release with the production key and publish it (the owner, on their machine).

    scripts/sign_release.py vX.Y.Z[-PRE] [--dry-run]

CI leaves a draft release with the unsigned app (zephyr-ha-led-vX.Y.Z.bin), the imgtool sign
arguments of its build (.imgtool-args), the same app signed with MCUboot's dev key
(.dev-signed.bin) and SHA256SUMS. This script:

1. checks imgtool and `gh auth status`, downloads the draft's assets and checks them against
   SHA256SUMS and the pinned imgtool arguments;
2. exports the private key home-fw-signing-a from KeePassXC (keepassxc-cli asks for the master
   password on the terminal itself) into a 0600 file in a RAM directory (/dev/shm, tmpfs or
   ramfs only), removed (overwritten, then unlinked) on every exit path, Ctrl-C included; core
   dumps are off;
3. checks the key's public half against keys/home-fw-signing-a.pub.pem, which must itself be the
   production key (EXPECTED_FP), before signing;
4. signs (imgtool sign <published args> --key ...) to zephyr-ha-led-vX.Y.Z.signed.bin, verifies
   it with the repo's public key and checks it has the dev-signed image's header and payload;
5. uploads it, adds it to SHA256SUMS, notes the key and its fingerprint in the release notes and,
   after a y/N question, publishes the draft. --dry-run stops after step 4 (no upload) and leaves
   the signed image in --out-dir.

A pre-release tag (vX.Y.Z-rc.1, from VERSION's EXTRAVERSION) must be a GitHub pre-release:
Home Assistant's releases/latest skips those, so it is published for SMP or USB tests only. Its
image carries MCUboot version X.Y.Z+0 (MCUboot has no pre-release field).

Key material is never printed: only names and SHA-256 fingerprints (of the DER public key).
Needs gh (logged in) and imgtool (the Zephyr venv). Commands overridable for tests: ZLED_GH,
ZLED_KEEPASSXC, ZLED_IMGTOOL.
"""
import argparse
import base64
import contextlib
import glob
import hashlib
import json
import os
import re
import resource
import shlex
import shutil
import signal
import subprocess
import sys
import tempfile

import mcuboot_image

APP = "zephyr-ha-led"
REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_PUBKEY = os.path.join(REPO_ROOT, "keys", "home-fw-signing-a.pub.pem")
DEFAULT_KEEPASSXC = "flatpak run --command=keepassxc-cli org.keepassxc.KeePassXC"
KEY_PREFIX = "zled-sign-"

# The production key: the public key file must have this fingerprint, whatever --pubkey says.
EXPECTED_FP = mcuboot_image.PRODUCTION_KEY_FP

# The imgtool sign arguments a zled build publishes (zephyr.imgtool-args): exactly these four
# options, once each. The layout ones are pinned to the board's partitions; anything else (a key,
# encryption, custom TLVs, a path) is refused.
PINNED_ARGS = {"--header-size": "0x20", "--slot-size": "1835008", "--align": "4"}
ARG_OPTIONS = {"--version", *PINNED_ARGS}

RAM_FS_TYPES = {"tmpfs", "ramfs"}


class Refused(Exception):
    """A check failed: nothing more is done."""


def command(env_name, default):
    return shlex.split(os.environ.get(env_name, default))


def run(cmd, **kw):
    """Run a command that never sees key material on its output; raise Refused if it fails."""
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, **kw)
    except FileNotFoundError:
        raise Refused(f"{cmd[0]} not found")
    if r.returncode:
        raise Refused(f"{shlex.join(cmd[:3])} ... failed: {(r.stderr or r.stdout).strip()}")
    return r.stdout


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def pem_fingerprint(pem):
    """SHA-256 of the DER SubjectPublicKeyInfo in a PEM public key."""
    m = re.search(r"-----BEGIN PUBLIC KEY-----(.+?)-----END PUBLIC KEY-----", pem, re.S)
    if not m:
        raise Refused("no public key found")
    return hashlib.sha256(base64.b64decode("".join(m.group(1).split()))).hexdigest()


def read_sums(path):
    sums = {}
    with open(path) as f:
        for line in f:
            m = re.fullmatch(r"([0-9a-f]{64}) [ *]([A-Za-z0-9][A-Za-z0-9._+-]*)",
                             line.rstrip("\n"))
            if not m or ".." in m.group(2):
                raise Refused(f"SHA256SUMS: bad line {line.strip()!r}")
            sums[m.group(2)] = m.group(1)
    return sums


def check_sums(asset_dir, required):
    sums = read_sums(os.path.join(asset_dir, "SHA256SUMS"))
    for name in required:
        if name not in sums:
            raise Refused(f"SHA256SUMS does not list {name}")
    for name, digest in sums.items():
        path = os.path.join(asset_dir, name)
        if not os.path.isfile(path):
            raise Refused(f"{name} is in SHA256SUMS but not in the release")
        if sha256_file(path) != digest:
            raise Refused(f"{name} does not match SHA256SUMS")
    return sums


def read_imgtool_args(path, version):
    with open(path) as f:
        args = [line.strip() for line in f if line.strip()]
    if len(args) % 2:
        raise Refused("imgtool args: not option/value pairs")
    seen = {}
    for opt, value in zip(args[0::2], args[1::2]):
        if opt not in ARG_OPTIONS:
            raise Refused(f"imgtool args: {opt!r} not allowed")
        if opt in seen:
            raise Refused(f"imgtool args: {opt} given twice")
        seen[opt] = value
    missing = ARG_OPTIONS - seen.keys()
    if missing:
        raise Refused(f"imgtool args: {', '.join(sorted(missing))} missing")
    for opt, pinned in PINNED_ARGS.items():
        if seen[opt] != pinned:
            raise Refused(f"imgtool args: {opt} {seen[opt]}, expected {pinned}")
    if not re.fullmatch(re.escape(version) + r"(\+\d+)?", seen["--version"]):
        raise Refused(f"imgtool args: --version {seen['--version']} is not {version}")
    return args


def mount_fs_type(path):
    """File system type of the mount holding path (/proc/mounts, longest mount point)."""
    path = os.path.realpath(path)
    best, fs = "", None
    with open("/proc/mounts") as f:
        for line in f:
            fields = line.split()
            if len(fields) < 3:
                continue
            mnt = re.sub(r"\\([0-7]{3})", lambda m: chr(int(m.group(1), 8)), fields[1])
            inside = path == mnt or path.startswith(mnt.rstrip("/") + "/")
            if inside and len(mnt) > len(best):
                best, fs = mnt, fields[2]
    return fs


def check_key_dir(key_dir):
    if not os.path.isdir(key_dir):
        raise Refused(f"key directory {key_dir} does not exist")
    fs = mount_fs_type(key_dir)
    if fs not in RAM_FS_TYPES:
        raise Refused(f"key directory {key_dir} is on {fs}, not tmpfs/ramfs: the key would "
                      "reach a disk")


def wipe(path):
    """Overwrite and remove a file; signals wait until it is gone."""
    blocked = {signal.SIGINT, signal.SIGTERM, signal.SIGHUP}
    old = signal.pthread_sigmask(signal.SIG_BLOCK, blocked)
    try:
        with open(path, "r+b") as f:
            f.write(bytes(os.fstat(f.fileno()).st_size))
            f.flush()
            os.fsync(f.fileno())
        os.unlink(path)
    except FileNotFoundError:
        pass
    finally:
        signal.pthread_sigmask(signal.SIG_SETMASK, old)


def wipe_stale_keys(key_dir):
    """Key files a killed earlier run (SIGKILL, power cut of a RAM-backed dir) left behind."""
    for path in glob.glob(os.path.join(key_dir, KEY_PREFIX + "*.pem")):
        print(f"removing a stale key file: {path}")
        wipe(path)


@contextlib.contextmanager
def vault_key(args):
    """The private key exported from KeePassXC into a private file under --key-dir."""
    old_umask = os.umask(0o077)
    try:
        fd, path = tempfile.mkstemp(prefix=KEY_PREFIX, suffix=".pem", dir=args.key_dir)
    finally:
        os.umask(old_umask)
    try:
        cmd = command("ZLED_KEEPASSXC", DEFAULT_KEEPASSXC) + [
            "attachment-export", "--stdout", args.db, args.entry, args.attachment]
        print(f"KeePassXC: {args.db}, entry {args.entry}, attachment {args.attachment}",
              flush=True)
        # stdin and stderr stay the terminal: keepassxc-cli asks for the master password.
        try:
            r = subprocess.run(cmd, stdout=fd)
        except FileNotFoundError:
            raise Refused(f"{cmd[0]} not found")
        os.close(fd)
        fd = None
        if r.returncode or os.path.getsize(path) == 0:
            raise Refused("keepassxc-cli did not export the key")
        yield path
    finally:
        if fd is not None:
            os.close(fd)
        wipe(path)


def sign(args, imgtool, sign_args, app_bin, out):
    """Sign app_bin with the vault key after checking it is the key MCUboot trusts."""
    with vault_key(args) as key:
        got = pem_fingerprint(run(imgtool + ["getpub", "-k", key, "-e", "pem"]))
        if got != EXPECTED_FP:
            raise Refused(f"the key from KeePassXC ({got}) is not the production key "
                          f"({EXPECTED_FP}): nothing signed")
        print(f"key {args.entry}: SHA-256 {got} matches {os.path.basename(args.pubkey)}")
        run(imgtool + ["sign", *sign_args, "--key", key, app_bin, out])


def sign_release(args):
    tag = args.version
    prerelease = "-" in tag
    version = tag[1:].split("-", 1)[0]  # MCUboot's X.Y.Z: no pre-release field
    gh = command("ZLED_GH", "gh")
    imgtool = command("ZLED_IMGTOOL", "imgtool")
    repo = ["-R", args.repo] if args.repo else []
    names = {k: f"{APP}-{tag}{k}" for k in (".bin", ".imgtool-args", ".dev-signed.bin",
                                           ".signed.bin")}

    # Preflight: everything that can fail before the key leaves the vault.
    with open(args.pubkey) as f:
        pub_fp = pem_fingerprint(f.read())
    if pub_fp != EXPECTED_FP:
        raise Refused(f"{args.pubkey} has SHA-256 {pub_fp}, not the production key "
                      f"{EXPECTED_FP}")
    check_key_dir(args.key_dir)
    wipe_stale_keys(args.key_dir)
    print(f"imgtool {run(imgtool + ['version']).strip()}")
    run(gh + ["auth", "status"], cwd=REPO_ROOT)

    meta = json.loads(run(gh + ["release", "view", tag, *repo, "--json",
                                "isDraft,isPrerelease"], cwd=REPO_ROOT))
    if not meta.get("isDraft"):
        raise Refused(f"release {tag} is not a draft: already published?")
    if prerelease and not meta.get("isPrerelease"):
        raise Refused(f"release {tag} is not marked pre-release: Home Assistant would offer it")

    with tempfile.TemporaryDirectory(prefix="zled-release-") as tmp:
        assets = os.path.join(tmp, "assets")
        run(gh + ["release", "download", tag, *repo, "-D", assets], cwd=REPO_ROOT)
        check_sums(assets, [names[".bin"], names[".imgtool-args"], names[".dev-signed.bin"]])
        print(f"{tag}: assets match SHA256SUMS")
        sign_args = read_imgtool_args(os.path.join(assets, names[".imgtool-args"]), version)

        signed = os.path.join(tmp, names[".signed.bin"])
        sign(args, imgtool, sign_args, os.path.join(assets, names[".bin"]), signed)
        run(imgtool + ["verify", "-k", args.pubkey, signed])
        print(f"{names['.signed.bin']}: verifies with {os.path.basename(args.pubkey)}")
        try:
            same = mcuboot_image.same_payload(signed,
                                              os.path.join(assets, names[".dev-signed.bin"]))
        except ValueError as e:
            raise Refused(str(e))
        if not same:
            raise Refused(f"{names['.signed.bin']} and {names['.dev-signed.bin']} differ "
                          "in header or payload")
        print(f"{names['.signed.bin']}: same header and payload as {names['.dev-signed.bin']}")

        if args.dry_run:
            out = os.path.join(args.out_dir, names[".signed.bin"])
            shutil.copy(signed, out)
            print(f"dry run: {out} (nothing uploaded)")
            return 0

        sums_path = os.path.join(assets, "SHA256SUMS")
        sums = read_sums(sums_path)
        sums[names[".signed.bin"]] = sha256_file(signed)
        with open(sums_path, "w") as f:
            f.writelines(f"{d}  {n}\n" for n, d in sorted(sums.items()))
        run(gh + ["release", "upload", tag, *repo, signed, sums_path, "--clobber"],
            cwd=REPO_ROOT)

        key_name = args.entry.rsplit("/", 1)[-1]
        note = (f"Signed by the owner with `{key_name}` (ECDSA P-256), "
                f"public key SHA-256 `{EXPECTED_FP}`.")
        body = json.loads(run(gh + ["release", "view", tag, *repo, "--json", "body"],
                              cwd=REPO_ROOT))["body"]
        if note not in body:
            notes = os.path.join(tmp, "notes.md")
            with open(notes, "w") as f:
                f.write(body.rstrip("\n") + "\n\n" + note + "\n")
            run(gh + ["release", "edit", tag, *repo, "--notes-file", notes], cwd=REPO_ROOT)
        print(f"uploaded {names['.signed.bin']} and SHA256SUMS to the draft {tag}")

    try:
        offer = ("a pre-release: Home Assistant does not offer it" if prerelease
                 else "Home Assistant offers it as the update")
        answer = input(f"Publish {tag} now ({offer})? [y/N] ")
    except EOFError:
        answer = ""
    if answer.strip().lower() not in ("y", "yes"):
        print(f"{tag} left as a draft: publish later with "
              f"`gh release edit {tag} --draft=false`")
        return 0
    run(gh + ["release", "edit", tag, *repo, "--draft=false"], cwd=REPO_ROOT)
    print(f"{tag} published")
    return 0


def parse_args(argv):
    env = os.environ.get
    p = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    p.add_argument("version", help="release tag, vX.Y.Z or vX.Y.Z-PRE (e.g. v1.1.0-rc.1)")
    p.add_argument("--dry-run", action="store_true",
                   help="sign and verify locally, upload nothing")
    p.add_argument("--db", default=env("ZLED_SIGN_DB", os.path.expanduser("~/Passwords.kdbx")),
                   help="KeePassXC database (env ZLED_SIGN_DB)")
    p.add_argument("--entry", default=env("ZLED_SIGN_ENTRY", "home-fw-signing-a"),
                   help="entry holding the key (env ZLED_SIGN_ENTRY)")
    p.add_argument("--attachment", default=env("ZLED_SIGN_ATTACHMENT", "home-fw-signing-a.pem"),
                   help="attachment with the PEM private key (env ZLED_SIGN_ATTACHMENT)")
    p.add_argument("--pubkey", default=DEFAULT_PUBKEY,
                   help="public key MCUboot trusts (default keys/home-fw-signing-a.pub.pem); "
                        "must be the production key")
    p.add_argument("--key-dir", default=env("ZLED_KEY_DIR", "/dev/shm"),
                   help="RAM directory (tmpfs/ramfs) for the key file (env ZLED_KEY_DIR)")
    p.add_argument("--out-dir", default=".", help="where --dry-run leaves the signed image")
    p.add_argument("-R", "--repo", help="GitHub OWNER/REPO (default: this checkout's)")
    args = p.parse_args(argv)
    if not re.fullmatch(r"v\d+\.\d+\.\d+(-[a-z0-9]+(\.[a-z0-9]+)*)?", args.version):
        p.error(f"version {args.version!r} is not vX.Y.Z or vX.Y.Z-PRE")
    return args


def on_term(signum, _frame):
    raise SystemExit(128 + signum)


def main(argv):
    args = parse_args(argv)
    # No core dump can carry the key out of RAM.
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    signal.signal(signal.SIGTERM, on_term)
    signal.signal(signal.SIGHUP, on_term)
    try:
        return sign_release(args)
    except Refused as e:
        print(f"error: {e}", file=sys.stderr)
    except KeyboardInterrupt:
        print("interrupted", file=sys.stderr)
        return 130
    except SystemExit as e:
        print("terminated", file=sys.stderr)
        return e.code
    except (OSError, ValueError, subprocess.SubprocessError) as e:
        print(f"error: {e}", file=sys.stderr)
    return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
