#pragma once

#include <helpers/IdentityStore.h>   // FILESYSTEM
#include "OtpPadStore.h"

/**
 * \brief  OtpPadStore backed by a filesystem: an SD card (fs::SDFS on ESP32) or internal flash.
 *
 * Files, in 'dir' (default "/otp"):
 *   <key>.tx.txt   pad for messages we send to that peer   (base64 alphabet, one line)
 *   <key>.rx.txt   pad for messages that peer sends to us
 *   <key>.state    our progress through both pads (binary, written by the firmware)
 *
 * <key> is the peer's public key in lowercase hex. On FAT (SD cards) use all 32 bytes (64 chars),
 * so pad files can be copied straight from a PC. SPIFFS limits paths to 31 chars, so for internal
 * flash pass key_bytes = 6 (12 hex chars: "/otp/" + 12 + ".state.tmp" = 27).
 */
class OtpFsPadStore : public OtpPadStore {
  FILESYSTEM* _fs;
  const char* _dir;
  uint8_t _key_bytes;

  void makePath(char* dest, const uint8_t* pub_key, const char* suffix);

public:
  OtpFsPadStore(FILESYSTEM& fs, const char* dir = "/otp", uint8_t key_bytes = 32)
    : _fs(&fs), _dir(dir), _key_bytes(key_bytes > 32 ? 32 : key_bytes) { }

  void begin();

  // helpers for loading pads over a serial console (boards without an SD card)
  bool appendPad(const uint8_t* pub_key, bool tx, const char* data, int len);
  // delete both pads and the state for a peer
  void removePeer(const uint8_t* pub_key);

  uint32_t padLength(const uint8_t* pub_key, bool tx) override;
  bool readPad(const uint8_t* pub_key, bool tx, uint32_t offset, char* dest, int len) override;
  bool loadState(const uint8_t* pub_key, OtpPeerState& st) override;
  bool saveState(const uint8_t* pub_key, const OtpPeerState& st) override;
};
