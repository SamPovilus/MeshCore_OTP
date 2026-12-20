#pragma once

#include <stdint.h>

#define OTP_RX_HISTORY  16

struct OtpRxRange {
  uint32_t start;
  uint16_t len;
  uint16_t sig;     // folded hash of the ciphertext, to tell a harmless duplicate from pad reuse
};

struct OtpPeerState {
  uint32_t tx_next;     // first unused TX pad char. Persisted BEFORE a message using it is sent.
  uint32_t rx_floor;    // RX offsets below this are rejected (evicted from history)
  uint8_t  rx_count;
  OtpRxRange rx[OTP_RX_HISTORY];   // most recently accepted RX ranges, oldest first
};

/**
 * \brief  Where pads and per-peer state live (SD card, internal flash, RAM for tests).
 *         Pads are stored as text in the OTP alphabet; one char per position.
 */
class OtpPadStore {
public:
  // number of pad chars available, 0 if there is no pad for this peer/direction
  virtual uint32_t padLength(const uint8_t* pub_key, bool tx) = 0;
  // copy 'len' pad chars starting at 'offset' into 'dest' (no NUL)
  virtual bool readPad(const uint8_t* pub_key, bool tx, uint32_t offset, char* dest, int len) = 0;
  // returns false if there is no saved state (st is then left untouched)
  virtual bool loadState(const uint8_t* pub_key, OtpPeerState& st) = 0;
  virtual bool saveState(const uint8_t* pub_key, const OtpPeerState& st) = 0;
  virtual ~OtpPadStore() { }
};
