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

CHUNK = 128   # pad chars per line, well under the ~256-byte USB serial receive buffer of
              # ESP32-S3 boards (and the terminal's 512-char line buffer)
RETRIES = 8


def crc16(data):
    """CRC-16/CCITT-FALSE, same as otp::crc16 in the firmware."""
    crc = 0xFFFF
    for b in data.encode():
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) if crc & 0x8000 else (crc << 1)
            crc &= 0xFFFF
    return crc


def read_until(ser, needles, timeout=10.0):
    buf = b""
    end = time.time() + timeout
    while time.time() < end:
        buf += ser.read(ser.in_waiting or 1)
        for n in needles:
            if n in buf:
                return buf.decode(errors="replace")
    raise TimeoutError(f"no reply from node; got: {buf.decode(errors='replace')[-200:]}")


def command(ser, line, needles):
    data = line.encode() + b"\r"
    for i in range(0, len(data), 32):   # pace the writes so the board's receive buffer keeps up
        ser.write(data[i:i + 32])
        ser.flush()
        time.sleep(0.005)
    return read_until(ser, needles)


def resync(ser):
    """End any half-received line on the node (it answers 'unknown command') and drop the noise."""
    ser.write(b"\r")
    time.sleep(0.5)
    ser.reset_input_buffer()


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
        # Many boards (e.g. ESP32-S3 native USB) reboot when the port opens: wait for the
        # terminal's welcome banner, or for the line to go quiet if it didn't reboot.
        try:
            read_until(ser, [b"for basic commands"], timeout=10)
        except TimeoutError:
            pass
        time.sleep(0.5)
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
            for attempt in range(RETRIES):
                try:
                    reply = command(ser, f"otp new {name}", [b"pad created", b"   ERROR"])
                    break
                except TimeoutError:
                    resync(ser)   # the line was damaged on the way in: flush it and try again
            else:
                sys.exit(f"{name}: no answer to 'otp new' after {RETRIES} tries")
            if "pad created" not in reply:
                sys.exit(f"{name}: node refused: it already has this pad. Nothing loaded for it.")
            pad = open(os.path.join(args.folder, f)).read().strip()
            have, failures = 0, 0
            while have < len(pad):
                chunk = pad[have:have + CHUNK]
                try:
                    reply = command(ser, f"otp load {name} {have} {chunk} {crc16(chunk):04x}",
                                    [b", length ", b"rejected, length "])
                    time.sleep(0.05)
                    reply += ser.read(ser.in_waiting).decode(errors="replace")
                except TimeoutError as e:
                    reply = str(e)
                m = re.search(r"length (\d+)", reply)
                new_have = int(m.group(1)) if m else have
                if "pad now loaded" in reply and new_have == have + len(chunk):
                    have, failures = new_have, 0
                else:
                    # The line was damaged or lost on the way. The node stored nothing (or, if only
                    # our view of the reply was lost, reports the length it really has): flush any
                    # half-received line and carry on from the node's length.
                    failures += 1
                    if failures > RETRIES:
                        sys.exit(f"{name}: giving up at char {have} after {RETRIES} retries")
                    resync(ser)
                    if m and new_have <= len(pad):
                        have = new_have
                print(f"\r{name}: {have}/{len(pad)}", end="", flush=True)
            print(f"  ({'TX' if name.startswith(me) else 'RX'})")
        print("done. Delete the pad files from this computer.")


if __name__ == "__main__":
    main()
