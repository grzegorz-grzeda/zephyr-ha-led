#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""MCUboot image checks for the release flow (stdlib only).

    scripts/mcuboot_image.py same-payload A.bin B.bin

Exit 0 when both images have the same header, payload and protected TLVs, each matching its own
SHA-256 TLV: they differ at most in the signature (unsigned, dev-signed, owner-signed).
"""
import hashlib
import struct
import sys

# SHA-256 of the DER public key of the production key home-fw-signing-a (SECURITY.md,
# home-network ADR-0009): MCUboot's embedded key and the signing key are checked against it.
PRODUCTION_KEY_FP = "454c1cbb664c521456d5a0b131070554f734653f0176e10ef478ec5f27f09fa8"

IMAGE_MAGIC = 0x96F3B83D
TLV_INFO_MAGIC = 0x6907
TLV_PROT_INFO_MAGIC = 0x6908
TLV_SHA256 = 0x10


def unpack(fmt, data, off):
    """struct.unpack_from that raises ValueError when the data is too short."""
    if off < 0 or off + struct.calcsize(fmt) > len(data):
        raise ValueError("image truncated")
    return struct.unpack_from(fmt, data, off)


def hashed_part(data):
    """Return (header + payload + protected TLVs, SHA-256 TLV value) of an image.

    Raises ValueError for anything that is not a well-formed MCUboot image.
    """
    magic, _load, hdr_size, prot_size, img_size = unpack("<IIHHI", data, 0)
    if magic != IMAGE_MAGIC:
        raise ValueError("no MCUboot image magic")
    end = hdr_size + img_size
    if prot_size:
        if unpack("<H", data, end)[0] != TLV_PROT_INFO_MAGIC:
            raise ValueError("bad protected TLV area")
        end += prot_size
    info_magic, tlv_total = unpack("<HH", data, end)
    if info_magic != TLV_INFO_MAGIC or len(data) < end + tlv_total:
        raise ValueError("bad TLV area")
    digest = None
    off = end + 4
    while off + 4 <= end + tlv_total:
        kind, length = unpack("<HH", data, off)
        if off + 4 + length > end + tlv_total:
            raise ValueError("TLV runs past the TLV area")
        if kind == TLV_SHA256:
            digest = data[off + 4:off + 4 + length]
        off += 4 + length
    if digest is None:
        raise ValueError("no SHA-256 TLV")
    return data[:end], digest


def same_payload(path_a, path_b):
    """True if both images hash the same bytes and each hash TLV matches its bytes."""
    parts = []
    for path in (path_a, path_b):
        with open(path, "rb") as f:
            hashed, digest = hashed_part(f.read())
        if hashlib.sha256(hashed).digest() != digest:
            raise ValueError(f"{path}: SHA-256 TLV does not match the image")
        parts.append(hashed)
    return parts[0] == parts[1]


def main(argv):
    if len(argv) != 3 or argv[0] != "same-payload":
        print(__doc__, file=sys.stderr)
        return 2
    try:
        same = same_payload(argv[1], argv[2])
    except (OSError, ValueError) as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    if not same:
        print(f"error: {argv[1]} and {argv[2]} differ in header or payload", file=sys.stderr)
        return 1
    print(f"same header and payload: {argv[1]} {argv[2]}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
