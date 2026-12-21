# One-time pad tools

* `otp_gen.py`: generates a matched pair of pads for two nodes.
* `otp_load.py`: loads pads into a node's internal flash over USB serial, for boards without an SD slot.

`otp_gen.py` uses only the Python standard library; `otp_load.py` also needs `pyserial`. Neither needs a network.

## Pad files

Pads are named by direction, using the first 8 hex chars of each public key:

```
/otp/<alice8>to<bob8>.txt     messages from Alice to Bob
/otp/<bob8>to<alice8>.txt     messages from Bob to Alice
```

Both nodes get the **same two files**. Alice's node uses `<alice8>to<bob8>` as its TX pad and
`<bob8>to<alice8>` as its RX pad; Bob's node does the opposite. Each node also keeps its own
progress file, `<self8>_<peer8>.st`, which the firmware writes.

## Example: generating and loading pads on an offline computer

Alice (T-Deck Plus, key `a1b2c3d4…`) and Bob (T-Deck Plus, key `b0b0b0b0…`) want OTP between their two nodes.

### 1. Collect both public keys (online is fine, keys are not secret)

Flash `LilyGo_TDeck_otp_chat` on each node, open the serial terminal (115200 baud) and run `otp`:

```
otp
   my key:   a1b2c3d4…(64 hex chars)
   select a recipient with 'to' first
```

Only the first 8 chars are needed. Also let the nodes hear each other's adverts (`advert`) so each
has the other as a contact.

### 2. Prepare the offline computer

Any laptop booted from a live USB (Tails, Debian Live…) with Wi-Fi switched off and no cable.
Copy `otp_gen.py` over on a USB stick and compare its `sha256sum` with the copy in the repo.
Work in a RAM disk so the pads never touch a disk:

```sh
mkdir -p /dev/shm/pads && cd /dev/shm/pads
```

### 3. Generate

```sh
python3 otp_gen.py a1b2c3d4 b0b0b0b0 --chars 65536 --out .
```

```
wrote ./otp/a1b2c3d4tob0b0b0b0.txt and b0b0b0b0toa1b2c3d4.txt
copy ./otp to BOTH nodes' SD cards as /otp
```

65536 chars per direction is about 400 full-length messages each way and uses 128 KB per node.

### 4a. Load: boards with an SD card (T-Deck / T-Deck Plus)

1. Format a microSD card as FAT32 for each node.
2. Copy the `otp` folder to the root of **both** cards.
3. Put the cards in and boot. The terminal prints `OTP: pads on SD card in /otp`. On Alice's node:

```
to Bob
otp
   TX pad a1b2c3d4tob0b0b0b0.txt: 65536 chars, 65536 left
   RX pad b0b0b0b0toa1b2c3d4.txt: 65536 chars
send HelloBob
```

On Bob's side this shows up as `[otp] HelloBob`.

### 4b. Load: boards without an SD card (internal flash, e.g. Heltec V4)

Flash `heltec_v4_otp_chat`, plug each node into the **offline** computer in turn and run:

```sh
pip install pyserial      # do this before going offline, or use a distro package
python3 otp_load.py --port /dev/ttyACM0 ./otp
```

The script reads the node's key, picks the two pads that involve it, and loads them. It refuses
to touch a pad that already exists on the node. Internal flash is small: keep pads to a few KB on
nRF52 boards.

### 5. Destroy the copies

Power off the live system (the RAM disk is gone with it). If you ever wrote pads to an SSD or
USB stick, `shred` can't be trusted there, so treat that drive as holding the pad.

## Rules that keep it secure

* **Never use a pad twice.** That means:
  * don't copy a pad to more than the two nodes;
  * don't restore a backup of the SD card or of `/otp/*.st`;
  * don't re-load a pad after `otp wipe`.
  The `.st` file records how much of each pad has been used. Deleting it makes the node start
  from offset 0 again.
* The SD card holds the unused pad, so treat it like a key. Whoever has it can read future messages.
* Messages may only use `A-Z a-z 0-9 + /` (no spaces yet).
* File names carry only 8 hex chars (32 bits) of each key. Two of your contacts sharing the same
  first 8 chars is very unlikely, but check before generating if you have many contacts.

## Phone app / on-screen firmware (companion)

The companion builds `LilyGo_TDeck_otp_companion_ble` and `heltec_v4_otp_companion_ble` (and `_usb`
variants) run the normal MeshCore companion firmware with the same OTP hook. Messages to a contact
that has pads are encrypted; incoming OTP messages reach the app and the screen as `[otp] text`.

- Load pads first: SD card for the T-Deck, or `otp_load.py` while the board runs the `*_otp_chat`
  build (the pads and their state stay in internal flash when you flash the companion build).
- Messages to an OTP contact may only use `A-Z a-z 0-9 + /`. Anything else (spaces too) is refused,
  never sent in the clear; the app just shows the send as failed.
- Both nodes must have each other as contacts (adverts, or add them in the app).
