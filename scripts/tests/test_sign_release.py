# SPDX-License-Identifier: Apache-2.0
"""Tests of scripts/sign_release.py, scripts/mcuboot_image.py and scripts/check_mcuboot_key.py.

Run: python3 -m unittest discover -s scripts/tests -v   (needs imgtool, e.g. the Zephyr venv)

The script runs as the owner would run it (a subprocess), with temporary ECDSA P-256 keys made
here, a fake gh (one draft release in a directory), a fake keepassxc-cli (prints a test key) and
the real imgtool. The test key stands in for the production key through
fakes/sign_release_test_key.py (it replaces the module constant EXPECTED_FP); key files go to a
directory under /dev/shm, so the script's tmpfs check runs for real. Expected values come from
independent tools: imgtool verify, hashlib, the cryptography package and stat(1).
"""
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

from cryptography.hazmat.primitives import serialization

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPTS = os.path.dirname(HERE)
REPO = os.path.dirname(SCRIPTS)
FAKES = os.path.join(HERE, "fakes")
SIGN_RELEASE = os.path.join(SCRIPTS, "sign_release.py")
SIGN_RELEASE_TEST_KEY = os.path.join(FAKES, "sign_release_test_key.py")
MCUBOOT_IMAGE = os.path.join(SCRIPTS, "mcuboot_image.py")
CHECK_MCUBOOT_KEY = os.path.join(SCRIPTS, "check_mcuboot_key.py")
REPO_PUBKEY = os.path.join(REPO, "keys", "home-fw-signing-a.pub.pem")

VERSION = "v1.0.0"
APP = f"zephyr-ha-led-{VERSION}"
# What a 1.0.0 production build writes to zephyr.imgtool-args.
ARGS = ["--version", "1.0.0+0", "--header-size", "0x20", "--slot-size", "1835008",
        "--align", "4"]


def imgtool(*args, check=True):
    return subprocess.run([sys.executable, "-m", "imgtool.main", *args], check=check,
                          capture_output=True, text=True)


def sha256_file(path):
    with open(path, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


def fingerprint(pub_pem_path):
    with open(pub_pem_path, "rb") as f:
        key = serialization.load_pem_public_key(f.read())
    der = key.public_bytes(serialization.Encoding.DER,
                           serialization.PublicFormat.SubjectPublicKeyInfo)
    return hashlib.sha256(der).hexdigest()


def fs_type(path):
    return subprocess.run(["stat", "-f", "-c", "%T", path], check=True, capture_output=True,
                          text=True).stdout.strip()


def payload(seed):
    """An app binary as Zephyr writes it: the header space zeroed, then the code."""
    return bytes(0x20) + hashlib.sha256(seed).digest() * 128


class Keys:
    """Temporary ECDSA P-256 keys, made once for the whole run (keygen is slow-ish)."""
    dir = None

    @classmethod
    def make(cls):
        if cls.dir:
            return
        cls.dir = tempfile.mkdtemp(prefix="zled-sign-test-keys-")
        for name in ("prod", "wrong", "dev"):
            imgtool("keygen", "-k", cls.path(name), "-t", "ecdsa-p256")
            with open(cls.path(name + ".pub"), "w") as f:
                f.write(imgtool("getpub", "-k", cls.path(name), "-e", "pem").stdout)

    @classmethod
    def path(cls, name):
        return os.path.join(cls.dir, name + ".pem")


def tearDownModule():
    if Keys.dir:
        shutil.rmtree(Keys.dir)


class Release:
    """A draft release as CI leaves it, served by fake_gh.py."""

    def __init__(self, root, dev_payload_seed=b"app", tag=VERSION, args=ARGS,
                 prerelease=False):
        self.root = root
        self.tag = tag
        self.app = f"zephyr-ha-led-{tag}"
        self.assets = os.path.join(root, "gh", "assets")
        os.makedirs(self.assets)
        bin_path = os.path.join(self.assets, self.app + ".bin")
        with open(bin_path, "wb") as f:
            f.write(payload(b"app"))
        self.write_args(args)
        dev_src = os.path.join(root, "dev-src.bin")
        with open(dev_src, "wb") as f:
            f.write(payload(dev_payload_seed))
        imgtool("sign", *args, "--key", Keys.path("dev"), dev_src,
                os.path.join(self.assets, self.app + ".dev-signed.bin"))
        with open(os.path.join(self.assets, f"mcuboot-{tag}.bin"), "wb") as f:
            f.write(b"mcuboot")
        self.write_sums()
        self.set_meta(isDraft=True, isPrerelease=prerelease, body="Release notes.\n")

    def write_args(self, args):
        with open(self.asset(self.app + ".imgtool-args"), "w") as f:
            f.write("\n".join(args) + "\n")

    def write_sums(self):
        lines = [f"{sha256_file(os.path.join(self.assets, n))}  {n}\n"
                 for n in sorted(os.listdir(self.assets)) if n != "SHA256SUMS"]
        with open(os.path.join(self.assets, "SHA256SUMS"), "w") as f:
            f.writelines(lines)

    def set_meta(self, **kw):
        meta = {"tag": self.tag, "isDraft": True, "isPrerelease": False, "body": ""}
        meta.update(kw)
        with open(os.path.join(self.root, "gh", "release.json"), "w") as f:
            json.dump(meta, f)

    def meta(self):
        with open(os.path.join(self.root, "gh", "release.json")) as f:
            return json.load(f)

    def gh_calls(self):
        path = os.path.join(self.root, "gh", "calls.log")
        if not os.path.exists(path):
            return []
        with open(path) as f:
            return [json.loads(line) for line in f]

    def asset(self, name):
        return os.path.join(self.assets, name)


class SignReleaseTest(unittest.TestCase):
    def setUp(self):
        Keys.make()
        self.tmp = tempfile.mkdtemp(prefix="zled-sign-test-")
        self.key_dir = tempfile.mkdtemp(prefix="zled-sign-test-", dir="/dev/shm")
        self.out_dir = os.path.join(self.tmp, "out")
        os.mkdir(self.out_dir)
        self.kp_log = os.path.join(self.tmp, "kp.log")
        self.imgtool_log = os.path.join(self.tmp, "imgtool.log")

    def tearDown(self):
        shutil.rmtree(self.tmp)
        shutil.rmtree(self.key_dir)

    def run_script(self, release, vault_key="prod", answer="y\n", extra=(), signal=None,
                   imgtool_cmd=None, env_extra=None, stand_in=True, pubkey=None,
                   key_dir=None):
        env = dict(os.environ)
        for k in ("FAKE_KP_SIGNAL", "FAKE_KP_RC", "FAKE_KP_EMPTY", "FAKE_GH_AUTH_FAIL",
                  "IMGTOOL_FAIL_SIGN"):
            env.pop(k, None)
        env.update({
            "FAKE_GH_DIR": os.path.join(release.root, "gh"),
            "FAKE_KP_KEY": Keys.path(vault_key),
            "FAKE_KP_LOG": self.kp_log,
            "IMGTOOL_LOG": self.imgtool_log,
            "ZLED_GH": f"{sys.executable} {FAKES}/fake_gh.py",
            "ZLED_KEEPASSXC": f"{sys.executable} {FAKES}/fake_keepassxc.py",
            "ZLED_IMGTOOL": imgtool_cmd or f"{sys.executable} {FAKES}/logging_imgtool.py",
        })
        if signal:
            env["FAKE_KP_SIGNAL"] = signal
        env.update(env_extra or {})
        if stand_in:
            script = [SIGN_RELEASE_TEST_KEY, fingerprint(Keys.path("prod.pub"))]
        else:
            script = [SIGN_RELEASE]
        cmd = [sys.executable, *script, release.tag,
               "--pubkey", pubkey or Keys.path("prod.pub"),
               "--key-dir", key_dir or self.key_dir, "--out-dir", self.out_dir,
               "--db", os.path.join(self.tmp, "vault.kdbx"), *extra]
        return subprocess.run(cmd, input=answer, capture_output=True, text=True, env=env,
                              timeout=120)

    def kp_calls(self):
        if not os.path.exists(self.kp_log):
            return []
        with open(self.kp_log) as f:
            return [json.loads(line) for line in f]

    def imgtool_calls(self):
        if not os.path.exists(self.imgtool_log):
            return []
        with open(self.imgtool_log) as f:
            return f.read().split()

    def uploads(self, release):
        return [c for c in release.gh_calls() if c[:2] in (["release", "upload"],
                                                           ["release", "edit"])]

    def assert_key_file_removed(self):
        calls = self.kp_calls()
        self.assertEqual(len(calls), 1, "the key was fetched once")
        key_file = calls[0]["stdout"]
        self.assertEqual(os.path.dirname(key_file), self.key_dir)
        self.assertFalse(os.path.exists(key_file), "key file left behind")
        self.assertEqual(os.listdir(self.key_dir), [])

    def assert_refused_before_the_vault(self, r, release):
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("error:", r.stderr)
        self.assertEqual(self.kp_calls(), [], "the key was exported")
        self.assertEqual(self.uploads(release), [])
        self.assertTrue(release.meta()["isDraft"])

    # --- success ------------------------------------------------------------------------

    def test_signed_image_verifies_with_the_public_key_and_is_published_on_yes(self):
        rel = Release(self.tmp)
        r = self.run_script(rel)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

        signed = rel.asset(APP + ".signed.bin")
        self.assertTrue(os.path.exists(signed))
        self.assertEqual(imgtool("verify", "-k", Keys.path("prod.pub"), signed,
                                 check=False).returncode, 0)
        self.assertNotEqual(imgtool("verify", "-k", Keys.path("dev"), signed,
                                    check=False).returncode, 0)
        with open(rel.asset("SHA256SUMS")) as f:
            self.assertIn(f"{sha256_file(signed)}  {APP}.signed.bin", f.read())
        meta = rel.meta()
        self.assertFalse(meta["isDraft"])
        self.assertIn("Release notes.", meta["body"])
        self.assertIn("home-fw-signing-a", meta["body"])
        self.assertIn(fingerprint(Keys.path("prod.pub")), meta["body"])
        self.assert_key_file_removed()

    def test_pre_release_tag_signs_with_the_core_version_and_publishes(self):
        tag = "v1.1.0-rc.1"
        args = [a.replace("1.0.0+0", "1.1.0+0") for a in ARGS]
        rel = Release(self.tmp, tag=tag, args=args, prerelease=True)
        r = self.run_script(rel)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        signed = rel.asset(f"zephyr-ha-led-{tag}.signed.bin")
        self.assertEqual(imgtool("verify", "-k", Keys.path("prod.pub"), signed,
                                 check=False).returncode, 0)
        self.assertIn("Home Assistant does not offer it", r.stdout)
        self.assertFalse(rel.meta()["isDraft"])
        self.assert_key_file_removed()

    def test_pre_release_tag_on_a_release_not_marked_pre_release_is_refused(self):
        args = [a.replace("1.0.0+0", "1.1.0+0") for a in ARGS]
        rel = Release(self.tmp, tag="v1.1.0-rc.1", args=args, prerelease=False)
        r = self.run_script(rel)
        self.assert_refused_before_the_vault(r, rel)
        self.assertIn("pre-release", r.stderr)

    def test_pre_release_with_another_core_version_in_the_args_is_refused(self):
        rel = Release(self.tmp, tag="v1.1.0-rc.1", args=ARGS, prerelease=True)
        r = self.run_script(rel)
        self.assert_refused_before_the_vault(r, rel)

    def test_malformed_tags_are_refused(self):
        rel = Release(self.tmp)
        for tag in ("v1.1.0-", "v1.1.0-RC1", "v1.1.0-rc..1", "1.1.0", "v1.1.0+1"):
            with self.subTest(tag):
                rel.tag = tag
                r = self.run_script(rel)
                self.assertNotEqual(r.returncode, 0)
                self.assertEqual(self.kp_calls(), [])

    def test_key_file_is_private_in_ram_and_no_core_dump(self):
        rel = Release(self.tmp)
        self.run_script(rel, extra=["--dry-run"])
        call = self.kp_calls()[0]
        self.assertEqual(call["mode"], 0o600)
        self.assertEqual(os.path.dirname(call["stdout"]), self.key_dir)
        self.assertIn(fs_type(self.key_dir), ("tmpfs", "ramfs"))
        self.assertEqual(call["core"], [0, 0])

    def test_keepassxc_gets_the_database_entry_and_attachment(self):
        rel = Release(self.tmp)
        self.run_script(rel, extra=["--dry-run", "--entry", "fw/key-a", "--attachment",
                                    "a.pem"])
        argv = self.kp_calls()[0]["argv"]
        self.assertEqual(argv, ["attachment-export", "--stdout",
                                os.path.join(self.tmp, "vault.kdbx"), "fw/key-a", "a.pem"])

    def test_answer_no_leaves_the_release_a_draft(self):
        rel = Release(self.tmp)
        r = self.run_script(rel, answer="n\n")
        self.assertTrue(rel.meta()["isDraft"], r.stdout + r.stderr)
        self.assertNotIn(["release", "edit", VERSION, "--draft=false"], rel.gh_calls())
        self.assert_key_file_removed()

    def test_end_of_input_at_the_question_leaves_the_release_a_draft(self):
        rel = Release(self.tmp)
        r = self.run_script(rel, answer="")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertTrue(os.path.exists(rel.asset(APP + ".signed.bin")))
        self.assertTrue(rel.meta()["isDraft"])
        self.assertNotIn(["release", "edit", VERSION, "--draft=false"], rel.gh_calls())

    def test_dry_run_signs_and_verifies_locally_and_uploads_nothing(self):
        rel = Release(self.tmp)
        before = sorted(os.listdir(rel.assets))
        r = self.run_script(rel, answer="", extra=["--dry-run"])
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual(self.uploads(rel), [])
        self.assertEqual(sorted(os.listdir(rel.assets)), before)
        self.assertTrue(rel.meta()["isDraft"])
        signed = os.path.join(self.out_dir, APP + ".signed.bin")
        self.assertEqual(imgtool("verify", "-k", Keys.path("prod.pub"), signed,
                                 check=False).returncode, 0)
        self.assert_key_file_removed()

    def test_output_never_shows_key_material(self):
        rel = Release(self.tmp)
        r = self.run_script(rel)
        with open(Keys.path("prod")) as f:
            body = [ln for ln in f.read().splitlines() if ln and not ln.startswith("-----")]
        out = r.stdout + r.stderr
        self.assertNotIn("PRIVATE KEY", out)
        for line in body:
            self.assertNotIn(line, out)
        self.assertIn(fingerprint(Keys.path("prod.pub")), out)

    def test_stale_key_files_are_removed_at_start(self):
        stale = os.path.join(self.key_dir, "zled-sign-left-by-a-kill.pem")
        with open(stale, "w") as f:
            f.write("stale")
        rel = Release(self.tmp)
        r = self.run_script(rel, extra=["--dry-run"])
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertFalse(os.path.exists(stale))

    # --- the production key ---------------------------------------------------------------

    def test_repo_public_key_is_the_production_key_in_security_md(self):
        with open(os.path.join(REPO, "SECURITY.md")) as f:
            documented = re.findall(r"`([0-9a-f]{64})`", f.read())
        self.assertEqual(len(documented), 1)
        self.assertEqual(fingerprint(REPO_PUBKEY), documented[0])
        sys.path.insert(0, SCRIPTS)
        try:
            import mcuboot_image
        finally:
            sys.path.remove(SCRIPTS)
        self.assertEqual(mcuboot_image.PRODUCTION_KEY_FP, documented[0])

    def test_a_pubkey_other_than_the_production_key_is_refused(self):
        rel = Release(self.tmp)
        # The real script, no stand-in: --pubkey cannot replace the production key.
        r = self.run_script(rel, stand_in=False)
        self.assert_refused_before_the_vault(r, rel)

    def test_wrong_key_from_the_vault_is_refused_before_signing(self):
        rel = Release(self.tmp)
        r = self.run_script(rel, vault_key="wrong")
        self.assertNotEqual(r.returncode, 0)
        self.assertNotIn("sign", self.imgtool_calls())
        self.assertEqual(self.uploads(rel), [])
        self.assertTrue(rel.meta()["isDraft"])
        self.assertFalse(os.path.exists(os.path.join(self.out_dir, APP + ".signed.bin")))
        self.assert_key_file_removed()

    def test_real_production_key_with_a_test_key_in_the_vault_is_refused(self):
        rel = Release(self.tmp)
        r = self.run_script(rel, stand_in=False, pubkey=REPO_PUBKEY)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn(fingerprint(REPO_PUBKEY), r.stderr)
        self.assertNotIn("sign", self.imgtool_calls())
        self.assert_key_file_removed()

    # --- preflight and release refusals ---------------------------------------------------

    def test_key_dir_on_a_disk_is_refused(self):
        disk_dir = tempfile.mkdtemp(prefix=".zled-sign-test-", dir=HERE)
        try:
            if fs_type(disk_dir) in ("tmpfs", "ramfs"):
                self.skipTest("the repo itself is on tmpfs")
            rel = Release(self.tmp)
            r = self.run_script(rel, key_dir=disk_dir)
            self.assert_refused_before_the_vault(r, rel)
            self.assertEqual(os.listdir(disk_dir), [])
        finally:
            shutil.rmtree(disk_dir)

    def test_gh_not_logged_in_is_refused(self):
        rel = Release(self.tmp)
        r = self.run_script(rel, env_extra={"FAKE_GH_AUTH_FAIL": "1"})
        self.assert_refused_before_the_vault(r, rel)

    def test_imgtool_missing_is_refused(self):
        rel = Release(self.tmp)
        r = self.run_script(rel, imgtool_cmd="/nonexistent/imgtool")
        self.assert_refused_before_the_vault(r, rel)

    def test_published_release_is_refused(self):
        rel = Release(self.tmp)
        rel.set_meta(isDraft=False, body="")
        r = self.run_script(rel)
        self.assertNotEqual(r.returncode, 0)
        self.assertEqual(self.kp_calls(), [])
        self.assertEqual(self.uploads(rel), [])

    def test_asset_not_matching_sha256sums_is_refused(self):
        rel = Release(self.tmp)
        with open(rel.asset(APP + ".bin"), "ab") as f:
            f.write(b"\x00")
        r = self.run_script(rel)
        self.assert_refused_before_the_vault(r, rel)

    def test_tampered_sha256sums_is_refused(self):
        rel = Release(self.tmp)
        with open(rel.asset("SHA256SUMS")) as f:
            text = f.read()
        digest = sha256_file(rel.asset(APP + ".bin"))
        forged = ("0" if digest[0] != "0" else "1") + digest[1:]
        with open(rel.asset("SHA256SUMS"), "w") as f:
            f.write(text.replace(digest, forged))
        r = self.run_script(rel)
        self.assert_refused_before_the_vault(r, rel)

    def test_sha256sums_naming_a_path_outside_the_release_is_refused(self):
        rel = Release(self.tmp)
        outside = os.path.join(rel.root, "gh", "x")
        with open(outside, "w") as f:
            f.write("x")
        with open(rel.asset("SHA256SUMS"), "a") as f:
            f.write(f"{sha256_file(outside)}  ../x\n")
        r = self.run_script(rel)
        self.assert_refused_before_the_vault(r, rel)

    def test_asset_missing_from_sha256sums_is_refused(self):
        rel = Release(self.tmp)
        with open(rel.asset("SHA256SUMS")) as f:
            lines = [ln for ln in f if not ln.rstrip().endswith(".imgtool-args")]
        with open(rel.asset("SHA256SUMS"), "w") as f:
            f.writelines(lines)
        r = self.run_script(rel)
        self.assert_refused_before_the_vault(r, rel)

    def test_imgtool_args_other_than_the_pinned_build_are_refused(self):
        bad = {
            "a key": ARGS + ["--key", "/tmp/other.pem"],
            "--key=": ARGS + ["--key=/x"],
            "encryption": ARGS + ["--encrypt", "/x.pem"],
            "custom TLV": ARGS + ["--custom-tlv", "0xa0", "0x00"],
            "a positional path": ARGS + ["/tmp/other.bin"],
            "value swallowing": ["--version", "1.0.0+0", "--header-size", "--key",
                                 "/x.pem", "0x20", "--slot-size", "1835008", "--align", "4"],
            "--version twice": ARGS + ["--version", "1.0.0+0"],
            "--align missing": ARGS[:6],
            "other version": [a.replace("1.0.0+0", "0.9.0+0") for a in ARGS],
            "version prefix": [a.replace("1.0.0+0", "1.0.00+0") for a in ARGS],
            "other slot size": [a.replace("1835008", "0x1c0000") for a in ARGS],
            "other header size": [a.replace("0x20", "0x200") for a in ARGS],
            "other align": ARGS[:7] + ["8"],
            "--pad": ARGS + ["--pad"],
        }
        for name, args in bad.items():
            with self.subTest(name):
                root = tempfile.mkdtemp(dir=self.tmp)
                rel = Release(root)
                rel.write_args(args)
                rel.write_sums()
                if os.path.exists(self.kp_log):
                    os.unlink(self.kp_log)
                r = self.run_script(rel)
                self.assert_refused_before_the_vault(r, rel)
                self.assertIn("imgtool args", r.stderr)

    def test_payload_mismatch_with_the_dev_signed_image_is_refused(self):
        rel = Release(self.tmp, dev_payload_seed=b"another build")
        r = self.run_script(rel)
        self.assertNotEqual(r.returncode, 0)
        self.assertEqual(self.uploads(rel), [])
        self.assertTrue(rel.meta()["isDraft"])
        self.assert_key_file_removed()

    # --- the key file goes away on every path -------------------------------------------

    def test_key_file_removed_when_keepassxc_fails(self):
        cases = {"wrong master password": {"FAKE_KP_RC": "1", "FAKE_KP_EMPTY": "1"},
                 "error after output": {"FAKE_KP_RC": "1"},
                 "nothing exported": {"FAKE_KP_EMPTY": "1"}}
        for name, env in cases.items():
            with self.subTest(name):
                if os.path.exists(self.kp_log):
                    os.unlink(self.kp_log)
                rel = Release(tempfile.mkdtemp(dir=self.tmp))
                r = self.run_script(rel, env_extra=env)
                self.assertNotEqual(r.returncode, 0)
                self.assertIn("keepassxc-cli", r.stderr)
                self.assertNotIn("sign", self.imgtool_calls())
                self.assertEqual(self.uploads(rel), [])
                self.assert_key_file_removed()

    def test_key_file_removed_when_signing_fails(self):
        rel = Release(self.tmp)
        r = self.run_script(rel, env_extra={"IMGTOOL_FAIL_SIGN": "1"})
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("sign", self.imgtool_calls())
        self.assertEqual(self.uploads(rel), [])
        self.assert_key_file_removed()

    def test_key_file_removed_on_ctrl_c(self):
        rel = Release(self.tmp)
        r = self.run_script(rel, signal="INT")
        self.assertNotEqual(r.returncode, 0)
        self.assertEqual(self.uploads(rel), [])
        self.assert_key_file_removed()

    def test_key_file_removed_when_killed(self):
        rel = Release(self.tmp)
        r = self.run_script(rel, signal="TERM")
        self.assertNotEqual(r.returncode, 0)
        self.assertEqual(self.uploads(rel), [])
        self.assert_key_file_removed()

    def test_key_file_removed_on_an_unexpected_error(self):
        rel = Release(self.tmp)
        # An imgtool that answers `version` but prints garbage for getpub.
        broken = os.path.join(self.tmp, "broken_imgtool.py")
        with open(broken, "w") as f:
            f.write("import sys\nsys.stdout.write('not a key')\n")
        r = self.run_script(rel, imgtool_cmd=f"{sys.executable} {broken}")
        self.assertNotEqual(r.returncode, 0)
        self.assertEqual(self.uploads(rel), [])
        self.assert_key_file_removed()


class SamePayloadTest(unittest.TestCase):
    """mcuboot_image.py same-payload A B: the CI check that two images differ only in the
    signature (production build's hash-only image vs the dev-signed one, owner-signed vs dev)."""

    def setUp(self):
        Keys.make()
        self.tmp = tempfile.mkdtemp(prefix="zled-payload-test-")

    def tearDown(self):
        shutil.rmtree(self.tmp)

    def image(self, name, seed, key=None, args=ARGS):
        src = os.path.join(self.tmp, name + ".bin")
        with open(src, "wb") as f:
            f.write(payload(seed))
        out = os.path.join(self.tmp, name + ".signed.bin")
        imgtool("sign", *args, *(["--key", Keys.path(key)] if key else []), src, out)
        return out

    def run_same(self, a, b):
        return subprocess.run([sys.executable, MCUBOOT_IMAGE, "same-payload", a, b],
                              capture_output=True, text=True)

    def same(self, a, b):
        return self.run_same(a, b).returncode

    def test_same_payload_signed_with_different_keys_or_unsigned_is_the_same(self):
        unsigned = self.image("u", b"app")
        dev = self.image("d", b"app", key="dev")
        prod = self.image("p", b"app", key="prod")
        self.assertEqual(self.same(unsigned, dev), 0)
        self.assertEqual(self.same(dev, prod), 0)

    def test_different_payload_is_not_the_same(self):
        self.assertNotEqual(self.same(self.image("a", b"app", key="dev"),
                                      self.image("b", b"other", key="dev")), 0)

    def test_different_header_version_is_not_the_same(self):
        other = [a.replace("1.0.0+0", "1.0.1+0") for a in ARGS]
        self.assertNotEqual(self.same(self.image("a", b"app", key="dev"),
                                      self.image("b", b"app", key="dev", args=other)), 0)

    def test_payload_not_matching_its_hash_is_not_the_same(self):
        # The same byte flipped in both: equal bytes, but neither matches its hash TLV.
        a = self.image("a", b"app", key="dev")
        b = self.image("b", b"app", key="prod")
        for path in (a, b):
            with open(path, "r+b") as f:
                f.seek(0x100)
                byte = f.read(1)
                f.seek(0x100)
                f.write(bytes([byte[0] ^ 1]))
        self.assertNotEqual(self.same(a, b), 0)

    def test_truncated_or_garbage_input_is_an_error_not_a_crash(self):
        good = self.image("g", b"app", key="dev")
        with open(good, "rb") as f:
            data = f.read()
        cases = {"empty": b"", "garbage": b"\xff" * 64, "header only": data[:32],
                 "cut in the payload": data[:len(data) // 2],
                 "cut in the TLV area": data[:-10]}
        for name, content in cases.items():
            with self.subTest(name):
                bad = os.path.join(self.tmp, "bad.bin")
                with open(bad, "wb") as f:
                    f.write(content)
                for a, b in ((good, bad), (bad, good)):
                    r = self.run_same(a, b)
                    self.assertEqual(r.returncode, 1, r.stderr)
                    self.assertTrue(r.stderr.startswith("error:"), r.stderr)
                    self.assertNotIn("Traceback", r.stderr)


class CheckMcubootKeyTest(unittest.TestCase):
    """check_mcuboot_key.py: CI's check that the production MCUboot embeds exactly the
    production key. Build directories are faked with imgtool getpub's C output, which is what
    MCUboot's build writes to autogen-pubkey*.c."""

    def setUp(self):
        Keys.make()
        self.dir = tempfile.mkdtemp(prefix="zled-mcuboot-key-test-")

    def tearDown(self):
        shutil.rmtree(self.dir)

    def embed(self, key_pem, index=0):
        name = "autogen-pubkey.c" if index == 0 else f"autogen-pubkey-{index}.c"
        suffix = [] if index == 0 else ["--name-suffix", f"_{index}"]
        with open(os.path.join(self.dir, name), "w") as f:
            f.write(imgtool("getpub", "-k", key_pem, *suffix).stdout)

    def check(self, *extra):
        return subprocess.run([sys.executable, CHECK_MCUBOOT_KEY, self.dir, *extra],
                              capture_output=True, text=True).returncode

    def test_the_production_key_alone_passes(self):
        self.embed(REPO_PUBKEY)
        self.assertEqual(self.check(), 0)

    def test_another_key_fails(self):
        self.embed(Keys.path("dev.pub"))
        self.assertNotEqual(self.check(), 0)
        self.assertEqual(self.check("--fp", fingerprint(Keys.path("dev.pub"))), 0)

    def test_a_second_key_beside_the_production_key_fails(self):
        self.embed(REPO_PUBKEY)
        self.embed(Keys.path("dev.pub"), index=1)
        self.assertNotEqual(self.check(), 0)

    def test_no_key_fails(self):
        self.assertNotEqual(self.check(), 0)


if __name__ == "__main__":
    unittest.main()
