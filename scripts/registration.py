#!/usr/bin/env python3
"""Turns the registration line of a device into files for a server operator.

The device prints the line in its shell after `courier provision <subject>` or
`courier credential`:

    courier-registration:1:<CRED_I in hex>

CRED_I is public data: the credential with the public key of the device. The private key
stays in the device. This tool reads the line from a console capture or from stdin and
writes:

    <out>.cred   CRED_I as bytes, the format of the demo server (`device.cred`)
    <out>.json   CRED_I as hex and as base64url, its SHA-256, subject and kid

Usage: registration.py <out-prefix> [capture-file]
Only the Python standard library is used.
"""
import base64
import hashlib
import json
import re
import sys

LINE = re.compile(r"courier-registration:1:([0-9a-fA-F]+)")


def head(data, pos):
    """Reads one CBOR head: (major type, argument, next position). Definite lengths only."""
    major, info = data[pos] >> 5, data[pos] & 0x1F
    if info < 24:
        return major, info, pos + 1
    size = {24: 1, 25: 2, 26: 4, 27: 8}[info]
    return major, int.from_bytes(data[pos + 1:pos + 1 + size], "big"), pos + 1 + size


def parse_ccs(cred):
    """Checks {2: sub, 8: {1: {1: 2, 2: kid, -1: 1, -2: x, -3: y}}} and returns the fields."""
    major, count, pos = head(cred, 0)
    if (major, count) != (5, 2) or cred[pos] != 0x02:
        raise ValueError("no CCS with a subject")
    major, length, pos = head(cred, pos + 1)
    if major != 3:
        raise ValueError("subject is no text")
    subject = cred[pos:pos + length].decode()
    pos += length
    if cred[pos:pos + 4] != bytes([0x08, 0xA1, 0x01, 0xA5]) or cred[pos + 4:pos + 7] != bytes([1, 2, 2]):
        raise ValueError("no cnf claim with a COSE_Key of type EC2")
    major, length, pos = head(cred, pos + 7)
    if major != 2:
        raise ValueError("kid is no byte string")
    kid = cred[pos:pos + length]
    pos += length
    if cred[pos:pos + 5] != bytes([0x20, 0x01, 0x21, 0x58, 0x20]):
        raise ValueError("no P-256 key")
    x = cred[pos + 5:pos + 37]
    if cred[pos + 37:pos + 40] != bytes([0x22, 0x58, 0x20]) or len(cred) != pos + 72:
        raise ValueError("no P-256 key")
    return subject, kid, x, cred[pos + 40:pos + 72]


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    text = open(sys.argv[2], errors="replace").read() if len(sys.argv) > 2 else sys.stdin.read()
    matches = set(m.lower() for m in LINE.findall(text))
    if len(matches) != 1:
        sys.exit(f"expected one registration line, found {len(matches)} different ones")
    cred = bytes.fromhex(matches.pop())
    if len(cred) > 190:
        sys.exit("CRED_I is longer than 190 bytes")
    try:
        subject, kid, x, y = parse_ccs(cred)
    except (ValueError, IndexError, KeyError) as e:
        sys.exit(f"CRED_I is malformed: {e}")
    with open(sys.argv[1] + ".cred", "wb") as f:
        f.write(cred)
    record = {
        "courier-registration": 1,
        "subject": subject,
        "kid": kid.hex(),
        "cred_i": cred.hex(),
        "cred_i_base64url": base64.urlsafe_b64encode(cred).rstrip(b"=").decode(),
        "cred_i_sha256": hashlib.sha256(cred).hexdigest(),
        "public_key_x": x.hex(),
        "public_key_y": y.hex(),
    }
    with open(sys.argv[1] + ".json", "w") as f:
        json.dump(record, f, indent=2)
        f.write("\n")
    print(f"{subject}: kid {kid.hex()}, SHA-256(CRED_I) {record['cred_i_sha256']}")


if __name__ == "__main__":
    main()
