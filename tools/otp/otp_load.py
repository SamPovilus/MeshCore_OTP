#!/usr/bin/env python3
"""Load a pair of pads into a node's internal flash over USB serial (for boards without an SD slot).

    otp_load.py --port /dev/ttyUSB0 --to <contact-name-prefix> --tx <file> --rx <file>

The node must run the OTP chat terminal firmware (e.g. env Heltec_v3_otp_chat) and already
have the peer as a contact. Needs pyserial (pip install pyserial). Works offline.
"""
import argparse
import sys
import time

CHUNK = 400   # the terminal's line buffer is 512 chars, incl. "otp load tx "


def read_until(ser, needle, timeout=5.0):
    buf = b""
    end = time.time() + timeout
    while time.time() < end:
        buf += ser.read(ser.in_waiting or 1)
        if needle in buf:
            return buf.decode(errors="replace")
    raise TimeoutError(f"no '{needle.decode()}' from node; got: {buf.decode(errors='replace')[-200:]}")


def command(ser, line, needle):
    ser.write(line.encode() + b"\r")
    return read_until(ser, needle)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", required=True)
    ap.add_argument("--to", required=True, help="contact name (or prefix) of the peer")
    ap.add_argument("--tx", required=True, help="pad file for messages TO the peer (<peer>.tx.txt)")
    ap.add_argument("--rx", required=True, help="pad file for messages FROM the peer (<peer>.rx.txt)")
    args = ap.parse_args()

    try:
        import serial
    except ImportError:
        sys.exit("needs pyserial: pip install pyserial")

    with serial.Serial(args.port, 115200, timeout=0.2) as ser:
        time.sleep(2)                    # many boards reset when the port opens
        ser.reset_input_buffer()
        out = command(ser, f"to {args.to}", b".\n")   # "Recipient X now selected." / "Error: ... not found."
        if "now selected" not in out:
            sys.exit(f"could not select contact '{args.to}': {out.strip()}")
        status = command(ser, "otp", b"RX pad:")
        time.sleep(0.3)
        status += ser.read(ser.in_waiting).decode(errors="replace")
        if "TX pad: 0 chars" not in status or "RX pad: 0 chars" not in status:
            sys.exit("node already has a pad for this peer; run 'otp wipe' first if you really mean to replace it")

        for direction, path in (("tx", args.tx), ("rx", args.rx)):
            pad = open(path).read().strip()
            for i in range(0, len(pad), CHUNK):
                command(ser, f"otp load {direction} {pad[i:i + CHUNK]}", b"pad now")
                print(f"\r{direction}: {min(i + CHUNK, len(pad))}/{len(pad)}", end="", flush=True)
            print()
        command(ser, "otp", b"RX pad:")
        time.sleep(0.3)
        print("done. Check with 'otp' in the terminal; then delete the pad files from this computer.")


if __name__ == "__main__":
    main()
