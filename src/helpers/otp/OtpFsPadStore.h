#pragma once

#include <helpers/IdentityStore.h>   // FILESYSTEM
#include "OtpPadStore.h"

#define OTP_NAME_KEY_BYTES  4   // keys appear in file names as their first 8 hex chars

/**
 * \brief  OtpPadStore backed by a filesystem: an SD card (fs::SDFS on ESP32) or internal flash.
 *
 * Files, in 'dir' (default "/otp"), named by direction so they are identical on both nodes:
 *   <alice8>to<bob8>.txt   pad for messages from Alice to Bob   (base64 alphabet, one line)
 *   <bob8>to<alice8>.txt   pad for messages from Bob to Alice
 *   <self8>_<peer8>.st     this node's progress through both pads (binary, written by the firmware)
 *
 * <x8> is the first 8 hex chars (lowercase) of a public key. On Alice's node <alice8>to<bob8> is
 * the TX pad and <bob8>to<alice8> the RX pad; on Bob's node it's the other way round.
 * "/otp/" + 18 + ".st.tmp" = 30 chars, within the 31-char SPIFFS path limit.
 */
class OtpFsPadStore : public OtpPadStore {
  FILESYSTEM* _fs;
  const char* _dir;
  uint8_t _self_key[OTP_NAME_KEY_BYTES];

  void makePadPath(char* dest, const uint8_t* from_key, const uint8_t* to_key);
  void makeStatePath(char* dest, const uint8_t* peer_key, const char* suffix);
  void padPath(char* dest, const uint8_t* peer_key, bool tx);
  uint32_t trimmedLength(const char* path);

public:
  OtpFsPadStore(FILESYSTEM& fs, const uint8_t* self_pub_key, const char* dir = "/otp");

  void begin();

  // helpers for loading pads over a serial console (boards without an SD card).
  // 'name' is "<from8>to<to8>" (lowercase hex); exactly one side must be this node.
  bool isValidPadName(const char* name) const;
  bool createPad(const char* name);   // false if it already exists with content (never extend a pad)
  bool appendPad(const char* name, const char* data, int len);
  uint32_t padLengthByName(const char* name);   // 0 if missing or invalid name
  // delete both pads and the state for a peer
  void removePeer(const uint8_t* peer_key);

  uint32_t padLength(const uint8_t* pub_key, bool tx) override;
  bool readPad(const uint8_t* pub_key, bool tx, uint32_t offset, char* dest, int len) override;
  bool loadState(const uint8_t* pub_key, OtpPeerState& st) override;
  bool saveState(const uint8_t* pub_key, const OtpPeerState& st) override;
};
