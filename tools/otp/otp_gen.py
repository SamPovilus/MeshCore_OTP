#!/usr/bin/env python3
"""Generate a matched set of one-time pads for two MeshCore nodes.

    otp_gen.py <pubkey-A-hex> <pubkey-B-hex> [--chars N] [--out DIR]

Writes:
    DIR/A/otp/<B>.tx.txt   (A -> B)      DIR/B/otp/<A>.rx.txt   (same bytes)
    DIR/A/otp/<B>.rx.txt   (B -> A)      DIR/B/otp/<A>.tx.txt   (same bytes)

Copy DIR/A/otp to node A's SD card as /otp (and DIR/B/otp to node B's).
Get each node's public key from the chat terminal ('otp' command or the welcome banner).

Pads come from the OS CSPRNG. Each byte is masked to 6 bits (unbiased: 256 is a multiple of 64).
Delete the DIR output once the cards are written; never generate or copy the same pad to more
than the two intended nodes, and never restore a pad that has already been used.
"""
import argparse
import os
import re
import secrets
import sys

ALPHABET = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"


def make_pad(n):
    return "".join(ALPHABET[b & 0x3F] for b in secrets.token_bytes(n))


def pubkey(s):
    s = s.strip().lower()
    if not re.fullmatch(r"[0-9a-f]{64}", s):
        raise argparse.ArgumentTypeError("public key must be 64 hex chars")
    return s


def write_new(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "x") as f:   # refuse to overwrite: an overwritten pad might already be in use
        f.write(text)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("a", type=pubkey)
    ap.add_argument("b", type=pubkey)
    ap.add_argument("--chars", type=int, default=65536, help="pad length per direction (default 65536)")
    ap.add_argument("--out", default="otp_out")
    args = ap.parse_args()
    if args.a == args.b:
        sys.exit("the two keys must differ")

    a_to_b = make_pad(args.chars)
    b_to_a = make_pad(args.chars)
    a_dir = os.path.join(args.out, args.a[:16], "otp")
    b_dir = os.path.join(args.out, args.b[:16], "otp")
    try:
        write_new(os.path.join(a_dir, args.b + ".tx.txt"), a_to_b)
        write_new(os.path.join(b_dir, args.a + ".rx.txt"), a_to_b)
        write_new(os.path.join(a_dir, args.b + ".rx.txt"), b_to_a)
        write_new(os.path.join(b_dir, args.a + ".tx.txt"), b_to_a)
    except FileExistsError as e:
        sys.exit(f"refusing to overwrite existing pad: {e.filename}")
    print(f"node {args.a[:16]}: copy {a_dir} to the SD card as /otp")
    print(f"node {args.b[:16]}: copy {b_dir} to the SD card as /otp")


if __name__ == "__main__":
    main()
