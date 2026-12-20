# One-time pad tools

* `otp_gen.py`: generates a matched pair of pads for two nodes.
* `otp_load.py`: loads pads into a node's internal flash over USB serial, for boards without an SD slot.

Both scripts use only the Python standard library (`otp_load.py` also needs `pyserial`). Neither needs a network.

## Example: generating and loading pads on an offline computer

Alice (T-Deck Plus, `aaaa…`) and Bob (T-Deck Plus, `bbbb…`) want OTP between their two nodes.

### 1. Collect both public keys (online is fine, keys are not secret)

Flash `LilyGo_TDeck_otp_chat` on each node, open the serial terminal (115200 baud) and run `otp`:

```
otp
   my key:   aaaaaaaa…(64 hex chars)
   select a recipient with 'to' first
```

Also let the nodes hear each other's adverts (`advert`) so each has the other as a contact.
Write the two keys down or put them on a USB stick.

### 2. Prepare the offline computer

Any laptop booted from a live USB (Tails, Debian Live…) with Wi-Fi switched off and no cable.
Copy `otp_gen.py` over on a USB stick and compare its `sha256sum` with the copy in the repo.
Work in a RAM disk so the pads never touch a disk:

```sh
mkdir -p /dev/shm/pads && cd /dev/shm/pads
```

### 3. Generate

```sh
python3 otp_gen.py <alice-key> <bob-key> --chars 65536 --out .
```

```
node aaaaaaaaaaaaaaaa: copy ./aaaaaaaaaaaaaaaa/otp to the SD card as /otp
node bbbbbbbbbbbbbbbb: copy ./bbbbbbbbbbbbbbbb/otp to the SD card as /otp
```

You now have:

```
aaaaaaaaaaaaaaaa/otp/<bob-key>.tx.txt     == bbbbbbbbbbbbbbbb/otp/<alice-key>.rx.txt   (Alice -> Bob)
aaaaaaaaaaaaaaaa/otp/<bob-key>.rx.txt     == bbbbbbbbbbbbbbbb/otp/<alice-key>.tx.txt   (Bob -> Alice)
```

65536 chars is about 400 full-length messages each way and uses 128 KB per node.

### 4a. Load: boards with an SD card (T-Deck / T-Deck Plus)

1. Format a microSD card as FAT32.
2. Copy `aaaaaaaaaaaaaaaa/otp` to the root of Alice's card, so it ends up as `/otp/<bob-key>.tx.txt`.
   Do the same for Bob with his folder.
3. Put the cards in, boot. The terminal prints `OTP: pads on SD card`. Then:

```
to Bob
otp
   TX pad: 65536 chars, 65536 left
   RX pad: 65536 chars
send HelloBob
```

On Bob's side this shows up as `[otp] HelloBob`.

### 4b. Load: boards without an SD card (internal flash, e.g. Heltec V3)

Flash `Heltec_v3_otp_chat`, plug the node into the **offline** computer and run:

```sh
pip install pyserial      # do this before going offline, or use a distro package
python3 otp_load.py --port /dev/ttyUSB0 --to Bob \
    --tx aaaaaaaaaaaaaaaa/otp/<bob-key>.tx.txt \
    --rx aaaaaaaaaaaaaaaa/otp/<bob-key>.rx.txt
```

Internal flash is small: keep pads to a few KB on nRF52 boards.

### 5. Destroy the copies

Power off the live system (the RAM disk is gone with it). If you ever wrote pads to an SSD or
USB stick, `shred` can't be trusted there, so treat that drive as holding the pad.

## Rules that keep it secure

* **Never use a pad twice.** That means:
  * don't copy a pad to more than the two nodes;
  * don't restore a backup of the SD card or of `/otp/*.state`;
  * don't re-load a pad after `otp wipe`.
  The `.state` file next to the pads records how much has been used. Deleting it makes the node
  start from offset 0 again.
* The SD card holds the unused pad, so treat it like a key. Whoever has it can read future messages.
* Messages may only use `A-Z a-z 0-9 + /` (no spaces yet).
