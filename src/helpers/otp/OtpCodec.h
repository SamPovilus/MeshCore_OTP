#pragma once

#include <helpers/TextMessageCodec.h>
#include "OtpFormat.h"
#include "OtpPadStore.h"

#define OTP_RETRY_CACHE_SIZE  4
#define OTP_KEY_PREFIX_LEN    8

// prefixes put in front of received text so the user can see what happened
#define OTP_PREFIX_OK          "[otp] "
#define OTP_PREFIX_NO_PAD      "[otp? no pad] "
#define OTP_PREFIX_PAD_END     "[otp? past end of pad] "
#define OTP_PREFIX_REPLAY      "[otp? replay] "
#define OTP_PREFIX_REUSE       "[otp? PAD REUSE] "

/**
 * \brief  TextMessageCodec that one-time-pad encrypts direct messages to peers that have a pad.
 *
 * Outgoing: peer has a TX pad -> encrypt (or REJECT if the text has chars outside the alphabet,
 *           or the pad is used up). No TX pad -> PASS, message goes out as normal.
 * Incoming: a well-formed "~B" message whose CRC checks out -> decoded, prefixed with OTP_PREFIX_OK
 *           (or the raw text with an "[otp? ...]" prefix for replay / pad reuse / missing pad).
 *           Anything else, including a failed CRC, is delivered unchanged.
 */
class OtpCodec : public TextMessageCodec {
public:
  enum Status {
    OK = 0, NO_PAD, PAD_EXHAUSTED, BAD_CHAR, TOO_LONG, STORE_FAILED,
  };

  explicit OtpCodec(OtpPadStore& store) : _store(&store), _next_retry(0), last_status(OK) {
    for (int i = 0; i < OTP_RETRY_CACHE_SIZE; i++) _retry[i].valid = false;
  }

  int encodeOutgoing(const uint8_t* peer_pub_key, uint32_t timestamp, const char* text,
                     char* out, int out_max) override;
  int decodeIncoming(const uint8_t* peer_pub_key, uint32_t timestamp, const char* text,
                     char* out, int out_max) override;

  // why the last encodeOutgoing() returned CODEC_REJECT (for UI / CLI feedback)
  Status lastStatus() const { return last_status; }

  // pad chars left to send to this peer (0 if no pad)
  uint32_t txRemaining(const uint8_t* peer_pub_key);

private:
  struct RetryEntry {
    bool valid;
    uint8_t key[OTP_KEY_PREFIX_LEN];
    uint32_t timestamp;
    uint32_t text_hash;
    uint32_t offset;
  };

  OtpPadStore* _store;
  RetryEntry _retry[OTP_RETRY_CACHE_SIZE];
  int _next_retry;
  Status last_status;

  void loadState(const uint8_t* pub_key, OtpPeerState& st);
  RetryEntry* findRetry(const uint8_t* pub_key, uint32_t timestamp, uint32_t text_hash);
  void rememberRetry(const uint8_t* pub_key, uint32_t timestamp, uint32_t text_hash, uint32_t offset);
  static void recordRx(OtpPeerState& st, uint32_t start, uint16_t len, uint16_t sig);
  static int withPrefix(const char* prefix, const char* text, int text_len, char* out, int out_max);
};
