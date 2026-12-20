#!/usr/bin/env python3
"""Generate a matched pair of one-time pads for two MeshCore nodes.

    otp_gen.py <pubkey-A> <pubkey-B> [--chars N] [--out DIR]

Keys are hex: the full 64 chars, or at least the first 8. Writes, in DIR/otp:
    <A8>to<B8>.txt    pad for messages from A to B
    <B8>to<A8>.txt    pad for messages from B to A
where <X8> is the first 8 hex chars of a key. The same two files go on BOTH nodes: each node works
out which one is its TX pad from its own key. Copy DIR/otp to each SD card as /otp.

Pads come from the OS CSPRNG. Each byte is masked to 6 bits (unbiased: 256 is a multiple of 64).
Delete the output once the cards are written; never copy the pads to anything but the two
intended nodes, and never restore a pad that has already been used.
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
    if not re.fullmatch(r"[0-9a-f]{8,64}", s):
        raise argparse.ArgumentTypeError("public key must be hex: the first 8 or more chars")
    return s[:8]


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
        sys.exit("the two keys must differ in their first 8 hex chars")

    out_dir = os.path.join(args.out, "otp")
    names = [f"{args.a}to{args.b}.txt", f"{args.b}to{args.a}.txt"]
    for name in names:
        if os.path.exists(os.path.join(out_dir, name)):
            sys.exit(f"refusing to overwrite existing pad: {os.path.join(out_dir, name)}")
    for name in names:
        write_new(os.path.join(out_dir, name), make_pad(args.chars))
    print(f"wrote {out_dir}/{names[0]} and {names[1]}")
    print(f"copy {out_dir} to BOTH nodes' SD cards as /otp")


if __name__ == "__main__":
    main()
