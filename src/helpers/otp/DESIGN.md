# One-Time Pad (OTP) layer for MeshCore direct messages — design

Status: prototype on branch `feature/otp` (fork SamPovilus/MeshCore_OTP). Native tests: `pio test -e native -f test_otp`.
Usage and the offline pad workflow are in `tools/otp/README.md`.

## 1. What exists today

* Direct messages (`PAYLOAD_TYPE_TXT_MSG`) are already encrypted: per-contact ECDH (x25519)
  shared secret -> AES-128 (ECB) + 2-byte truncated HMAC (`Utils::encryptThenMAC`).
* Send path: `BaseChatMesh::sendMessage()` -> `composeMsgPacket()` builds
  `[timestamp:4][flags/attempt:1][text]` -> `createDatagram()`.
  The companion firmware calls it from `CMD_SEND_TXT_MSG` in `examples/companion_radio/MyMesh.cpp`.
* Receive path: `BaseChatMesh::onPeerDataRecv()` -> `TXT_TYPE_PLAIN` branch ->
  virtual `onMessageRecv(contact, pkt, ts, text)` -> ACK hash computed over the *wire* text.
* `MAX_TEXT_LEN` = 160 chars. Text must pass `isValidUtf8TextAndPadding()`.
* `MeshEventListener` exists but only *observes* messages, it cannot change them.
  **There is no message transform API**, so we add one (section 3).

The OTP is an *inner* layer: plaintext -> OTP ciphertext (still base64-alphabet text) ->
normal MeshCore message -> AES. The mesh, repeaters and the packet format see an ordinary
text message, so the over-the-air protocol stays the same.

## 2. Cipher

* Alphabet (v1): the 64 base64 characters `A-Z a-z 0-9 + /`, index 0..63.
  Kept in one table so it can later be swapped (e.g. space instead of `+`, which v1 can't send).
* Encrypt: `c[i] = A[(idx(p[i]) + pad[off+i]) mod 64]`. Decrypt: subtract.
* Pad values are 0..63. The generator must use a CSPRNG with rejection sampling
  (take `byte & 0x3F`, which is unbiased because 256 is a multiple of 64).
* A plaintext character outside the alphabet makes the send fail. Nothing is silently dropped.

### Wire format (inside the normal message text)

```
'~'  FMT  L  OFFSET[L]  CIPHERTEXT
```

* `~`: marker (not in base64).
* `FMT`: header format identifier, one char.
  * `A` was the first prototype (no check). It's reserved, and neither sent nor accepted.
  * `B` = base64 alphabet + CRC-16. The header holds only the offset.
* `L`: one base64 digit giving the length of the rest of the header (1..5).
* `OFFSET`: big-endian base64 digits giving the position in the sender's TX pad.
* `CIPHERTEXT` = encrypt(`PLAINTEXT` + `CHECK`). `CHECK` is the CRC-16/CCITT-FALSE of the header chars
  plus the plaintext, written as 3 base64 digits (18 bits; the top 2 are always 0). The CRC is
  encrypted with the pad too, so it costs 3 pad chars per message.
* Overhead: 7–9 chars. A 160-char message carries 152 chars of text.
* A message is decoded only if its header is well formed **and** the CRC matches. Everything else
  is delivered exactly as received, so "~5 min away", "~Bob says hi" and even "~BBAnana" pass
  through untouched. The chance that random text passes as OTP is about 1 in 2^18.
* A changed character always fails the CRC, so corruption or a clumsy edit shows up as raw text.
  It is **not** a cryptographic MAC: someone who knows the plaintext could in principle adjust
  ciphertext and CRC together. AES + its MAC protect against that today. A pad-keyed one-time
  MAC (polynomial MAC, as in Poly1305) would be a format `C`.

## 3. The boundary: a tiny "text codec" hook in base MeshCore

This is the only change to upstream files. New header `src/helpers/TextMessageCodec.h`:

```cpp
class TextMessageCodec {
public:
  enum { CODEC_REJECT = -1, CODEC_PASS = 0, CODEC_DONE = 1 };
  // outgoing plaintext -> wire text. PASS = send text unchanged.
  virtual int encodeOutgoing(const uint8_t* peer_pub_key, uint32_t timestamp, const char* text,
                             char* out, int out_max) = 0;
  // incoming wire text -> plaintext. PASS = deliver unchanged.
  virtual int decodeIncoming(const uint8_t* peer_pub_key, uint32_t timestamp, const char* text,
                             char* out, int out_max) = 0;
  virtual ~TextMessageCodec() {}
};
```

Changes to `BaseChatMesh` (estimate: about 25 lines in total):

* `.h`: include the header, add a `TextMessageCodec* _codec` member (NULL in the constructor) and
  `void setTextCodec(TextMessageCodec* c)`.
* `.cpp` `sendMessage()`: if `_codec`, encode into a local buffer before `composeMsgPacket()`.
  `REJECT` -> `MSG_SEND_FAILED`. The ACK is computed over the wire text exactly as today.
* `.cpp` `onPeerDataRecv()` `TXT_TYPE_PLAIN` branch: decode into a separate buffer and pass that
  to `onMessageRecv()`. `data[]` is left untouched, so the ACK hash still matches the sender.

`CLI_DATA`, `CLI_COMMAND`, `SIGNED_PLAIN` and channel messages are not touched.
With no codec registered the behaviour is byte-for-byte what it is today.
This hook is generic (compression, transliteration and other uses), so it is the one piece
worth proposing upstream, as its own small PR after opening an issue.

## 4. The OTP module (all new files, under `src/helpers/otp/`)

* `OtpFormat.{h,cpp}`: alphabet, header write/parse, mod-64 encrypt/decrypt. Pure C++.
* `OtpCodec.{h,cpp}`: implements `TextMessageCodec`. Handles pad allocation, retries and replay detection. Pure C++.
* `OtpPadStore.h`: storage interface. `OtpFsPadStore.{h,cpp}` implements it on any `FILESYSTEM` (SD or internal flash).

### Pads: one per direction per peer

* Files are named by direction: `/otp/<alice8>to<bob8>.txt` and `/otp/<bob8>to<alice8>.txt`,
  where `<x8>` is the first 8 hex chars of a public key. Each is plain base64 text on one line
  (a trailing newline is allowed).
* Both nodes get the same two files. A node knows its own key, so `<self8>to<peer8>` is its TX
  pad and `<peer8>to<self8>` its RX pad. `tools/otp/otp_gen.py` writes the pair.
* Every path fits the 31-char SPIFFS limit, so SD and internal flash use the same names.
  8 hex chars is 32 bits of key, enough to tell one person's contacts apart.
* Pads are read in place with `seek()`, so a pad can be as big as the card allows.

### State (`/otp/<self8>_<peer8>.st`, local to each node)

* `tx_next`: the next unused TX offset. It is **saved before the packet is sent**. A crash can
  waste pad, but it never reuses it. If saving fails, the send is refused.
* RX: the last 16 accepted `(offset, len, ciphertext-hash)` ranges, plus `rx_floor`.
  * Same range and same ciphertext: a duplicate, decoded again.
  * Overlapping range with different ciphertext: `[otp? PAD REUSE]`.
  * Below the floor: `[otp? replay]`.
  * Out-of-order messages within the history window are accepted.
* Saves write `.st.tmp` and then rename it. A state file that exists but can't be read makes
  both pads count as fully used (fail safe), and does **not** reset to 0.

### Retries

The companion app resends with `attempt+1`, normally with the same `msg_timestamp`.
Allocating new pad for every attempt would waste pad and show duplicates at the receiver.
`OtpCodec` therefore keeps a small cache `{pubkey prefix, timestamp, text hash} -> offset`
(about 4 entries) and reuses the offset. The same plaintext with the same pad gives the
same ciphertext, so nothing leaks.

### Delivery to the app

v1: decoded text is delivered with a visible prefix (e.g. `[otp] `) so the user can tell an
OTP message from a plain one. Error cases are delivered as `[otp?] <raw>` (unknown pad,
pad exhausted, replay).

## 5. Getting pads onto the device

* **SD card (T-Deck / T-Deck Plus, chosen for v1).** Copy the `otp` folder from `otp_gen.py` onto
  both cards. The SD card shares the radio's SPI bus (SD CS = GPIO 39).
* **Internal flash (boards without SD).** Use the serial commands `otp new <name>` (refuses if
  the pad already exists) and `otp load <name> <offset> <chars> <crc16>`, driven by
  `tools/otp/otp_load.py`. A chunk is appended only if the offset equals the pad's current length
  and the CRC matches, so a line damaged on the serial link is rejected and resent, never stored.
  (Tested on a T-Deck: the ESP32-S3's USB serial does drop characters under load.)
* **Why not UF2?** UF2 is drag-and-drop *firmware* flashing for nRF52/RP2040. The ESP32-S3 in
  the T-Deck is flashed with esptool and has no UF2 bootloader. Even on nRF52, a UF2 writes raw
  flash: pads would need their own reserved flash region outside the filesystem (or the UF2 would
  overwrite the identity and contacts), plus custom code to read it. The ESP32 equivalent would
  be a dedicated partition written with `esptool write_flash <addr> pads.bin`. Both are doable
  later (an `OtpPadStore` for a raw partition), but SD is simpler and lets you swap pads without
  a computer.
* Later: one companion-protocol opcode (`CMD_OTP`) for uploading from the phone app.

### Capacity

1 pad char per message char. nRF52 `InternalFS` is small (tens of KB, shared with contacts and
prefs). Boards with QSPI or `ExtraFS` and ESP32 (SPIFFS, about 1MB+) have much more room.
Example: 8KB per direction is about 50 full-length messages each way.

## 6. Security notes

* OTP secrecy only holds if the pads are truly random, **never reused**, and kept secret.
  The device stores unused pad in plaintext flash, so whoever captures the device gets all
  future traffic (past traffic is safe only if consumed pad is gone).
* LittleFS/SPIFFS are copy-on-write. Overwriting consumed pad bytes is best-effort and is
  **not** guaranteed secure erasure.
* Mod-64 addition is malleable. The CRC in format `B` catches accidents and naive edits, and the
  outer AES layer plus its 2-byte MAC limits who can tamper at all. For integrity that doesn't
  depend on AES, a later format could spend a few more pad chars on a one-time MAC.
* The offset is sent in clear (inside AES), which reveals how much traffic has passed. That is
  accepted.

## 7. Footprint on upstream files

| File | Change |
|---|---|
| `src/helpers/BaseChatMesh.h` | +include, +member, +setter (~4 lines) |
| `src/helpers/BaseChatMesh.cpp` | encode in `sendMessage`, decode in `onPeerDataRecv` (~20 lines) |
| `examples/companion_radio/MyMesh.cpp/.h` | register codec, one `CMD_OTP` branch (~10 lines) |
| everything else | new files: `src/helpers/TextMessageCodec.h`, `src/helpers/otp/*`, `tools/otp_*.py` |

Behind a build flag `-D WITH_OTP` so default builds are unchanged.
