#!/usr/bin/env python3
"""Load pads into a node's internal flash over USB serial (for boards without an SD slot).

    otp_load.py --port /dev/ttyUSB0 otp_out/otp

Reads the node's public key, then loads every <from8>to<to8>.txt in the folder where one side is
this node. The node must run the OTP chat terminal firmware (e.g. env heltec_v4_otp_chat).
A pad that already exists on the node is never touched; 'otp wipe' it first if you really mean to.
Needs pyserial (pip install pyserial). Works offline.
"""
import argparse
import os
import re
import sys
import time

CHUNK = 400   # the terminal's line buffer is 512 chars, incl. "otp load <name> "


def read_until(ser, needles, timeout=5.0):
    buf = b""
    end = time.time() + timeout
    while time.time() < end:
        buf += ser.read(ser.in_waiting or 1)
        for n in needles:
            if n in buf:
                return buf.decode(errors="replace")
    raise TimeoutError(f"no reply from node; got: {buf.decode(errors='replace')[-200:]}")


def command(ser, line, needles):
    ser.write(line.encode() + b"\r")
    return read_until(ser, needles)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", required=True)
    ap.add_argument("folder", help="folder holding <from8>to<to8>.txt pads (otp_gen.py's DIR/otp)")
    args = ap.parse_args()

    try:
        import serial
    except ImportError:
        sys.exit("needs pyserial: pip install pyserial")

    with serial.Serial(args.port, 115200, timeout=0.2) as ser:
        time.sleep(2)                    # many boards reset when the port opens
        ser.reset_input_buffer()
        out = command(ser, "otp", [b"my key:"])
        time.sleep(0.3)
        out += ser.read(ser.in_waiting).decode(errors="replace")
        m = re.search(r"my key:\s*([0-9A-Fa-f]{8})", out)
        if not m:
            sys.exit(f"could not read the node's key: {out.strip()}")
        me = m.group(1).lower()

        pads = sorted(f for f in os.listdir(args.folder)
                      if re.fullmatch(r"[0-9a-f]{8}to[0-9a-f]{8}\.txt", f) and (f[:8] == me) != (f[10:18] == me))
        if not pads:
            sys.exit(f"no pads for node {me} in {args.folder}")

        for f in pads:
            name = f[:-4]
            reply = command(ser, f"otp new {name}", [b"pad created", b"   ERROR"])
            if "pad created" not in reply:
                sys.exit(f"{name}: node refused (pad already exists?). Nothing loaded for it.")
            pad = open(os.path.join(args.folder, f)).read().strip()
            for i in range(0, len(pad), CHUNK):
                reply = command(ser, f"otp load {name} {pad[i:i + CHUNK]}", [b"pad now loaded", b"   ERROR"])
                if "pad now loaded" not in reply:
                    sys.exit(f"{name}: load failed at char {i}: {reply.strip()[-120:]}")
                print(f"\r{name}: {min(i + CHUNK, len(pad))}/{len(pad)}", end="", flush=True)
            print(f"  ({'TX' if name.startswith(me) else 'RX'})")
        print("done. Delete the pad files from this computer.")


if __name__ == "__main__":
    main()
