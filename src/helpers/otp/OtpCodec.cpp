#include "OtpCodec.h"
#include <string.h>

#define OTP_MAX_BODY  192   // larger than any MeshCore text message

void OtpCodec::loadState(const uint8_t* pub_key, OtpPeerState& st) {
  memset(&st, 0, sizeof(st));
  _store->loadState(pub_key, st);
  if (st.rx_count > OTP_RX_HISTORY) st.rx_count = OTP_RX_HISTORY;
}

uint32_t OtpCodec::txRemaining(const uint8_t* peer_pub_key) {
  uint32_t pad_len = _store->padLength(peer_pub_key, true);
  if (pad_len == 0) return 0;
  OtpPeerState st;
  loadState(peer_pub_key, st);
  return st.tx_next >= pad_len ? 0 : pad_len - st.tx_next;
}

OtpCodec::RetryEntry* OtpCodec::findRetry(const uint8_t* pub_key, uint32_t timestamp, uint32_t text_hash) {
  for (int i = 0; i < OTP_RETRY_CACHE_SIZE; i++) {
    RetryEntry& e = _retry[i];
    if (e.valid && e.timestamp == timestamp && e.text_hash == text_hash
        && memcmp(e.key, pub_key, OTP_KEY_PREFIX_LEN) == 0) {
      return &e;
    }
  }
  return NULL;
}

void OtpCodec::rememberRetry(const uint8_t* pub_key, uint32_t timestamp, uint32_t text_hash, uint32_t offset) {
  RetryEntry& e = _retry[_next_retry];
  _next_retry = (_next_retry + 1) % OTP_RETRY_CACHE_SIZE;
  e.valid = true;
  memcpy(e.key, pub_key, OTP_KEY_PREFIX_LEN);
  e.timestamp = timestamp;
  e.text_hash = text_hash;
  e.offset = offset;
}

int OtpCodec::encodeOutgoing(const uint8_t* peer_pub_key, uint32_t timestamp, const char* text,
                             char* out, int out_max) {
  last_status = OK;
  uint32_t pad_len = _store->padLength(peer_pub_key, true);
  if (pad_len == 0) {
    last_status = NO_PAD;
    return CODEC_PASS;   // no pad for this peer: normal message
  }

  int len = strlen(text);
  if (len == 0) return CODEC_PASS;
  if (len > OTP_MAX_BODY - OTP_CHECK_LEN) { last_status = TOO_LONG; return CODEC_REJECT; }
  int body_len = len + OTP_CHECK_LEN;   // text + CRC, both consume pad
  for (int i = 0; i < len; i++) {
    if (otp::alphabetIndex(text[i]) < 0) { last_status = BAD_CHAR; return CODEC_REJECT; }
  }

  uint32_t text_hash = otp::fnv1a(text, len);
  uint32_t offset;
  RetryEntry* retry = findRetry(peer_pub_key, timestamp, text_hash);
  if (retry) {
    offset = retry->offset;   // a resend: same pad, same ciphertext, so nothing new is revealed
  } else {
    OtpPeerState st;
    loadState(peer_pub_key, st);
    offset = st.tx_next;
    if ((uint64_t)offset + body_len > pad_len) { last_status = PAD_EXHAUSTED; return CODEC_REJECT; }
    if (3 + otp::offsetDigits(offset) + body_len > out_max - 1) { last_status = TOO_LONG; return CODEC_REJECT; }

    st.tx_next = offset + body_len;
    if (!_store->saveState(peer_pub_key, st)) {   // commit BEFORE use: a crash wastes pad, never reuses it
      last_status = STORE_FAILED;
      return CODEC_REJECT;
    }
    rememberRetry(peer_pub_key, timestamp, text_hash, offset);
  }

  int hdr = otp::writeHeader(offset, out, out_max);
  if (hdr == 0 || hdr + body_len > out_max - 1) { last_status = TOO_LONG; return CODEC_REJECT; }

  char plain[OTP_MAX_BODY];
  memcpy(plain, text, len);
  otp::writeCheck(otp::crc16(out, hdr, text, len), &plain[len]);

  char pad[OTP_MAX_BODY];
  bool ok = _store->readPad(peer_pub_key, true, offset, pad, body_len)
            && otp::encrypt(plain, pad, &out[hdr], body_len);
  memset(pad, 0, sizeof(pad));
  memset(plain, 0, sizeof(plain));
  if (!ok) {
    last_status = STORE_FAILED;
    return CODEC_REJECT;
  }
  out[hdr + body_len] = 0;
  return CODEC_DONE;
}

void OtpCodec::recordRx(OtpPeerState& st, uint32_t start, uint16_t len, uint16_t sig) {
  if (st.rx_count == OTP_RX_HISTORY) {
    // evict the lowest range; everything below its end is now treated as used
    int lo = 0;
    for (int i = 1; i < st.rx_count; i++) {
      if (st.rx[i].start < st.rx[lo].start) lo = i;
    }
    uint32_t end = st.rx[lo].start + st.rx[lo].len;
    if (end > st.rx_floor) st.rx_floor = end;
    st.rx[lo] = st.rx[--st.rx_count];
  }
  OtpRxRange& r = st.rx[st.rx_count++];
  r.start = start;
  r.len = len;
  r.sig = sig;
}

int OtpCodec::withPrefix(const char* prefix, const char* text, int text_len, char* out, int out_max) {
  int plen = strlen(prefix);
  if (plen > out_max - 1) plen = out_max - 1;
  memcpy(out, prefix, plen);
  if (text_len > out_max - 1 - plen) text_len = out_max - 1 - plen;
  memcpy(&out[plen], text, text_len);
  out[plen + text_len] = 0;
  return CODEC_DONE;
}

int OtpCodec::decodeIncoming(const uint8_t* peer_pub_key, uint32_t timestamp, const char* text,
                             char* out, int out_max) {
  otp::Header h;
  // Anything that isn't a well-formed format-B header is most likely an ordinary message
  // that happens to start with '~': deliver it unchanged.
  if (otp::parseHeader(text, h) != otp::PARSE_OK || h.body_len > OTP_MAX_BODY) return CODEC_PASS;

  int raw_len = strlen(text);
  uint32_t pad_len = _store->padLength(peer_pub_key, false);
  if (pad_len == 0) return withPrefix(OTP_PREFIX_NO_PAD, text, raw_len, out, out_max);
  if ((uint64_t)h.offset + h.body_len > pad_len) return withPrefix(OTP_PREFIX_PAD_END, text, raw_len, out, out_max);

  // decrypt and verify the CRC before anything else, so text that merely looks like OTP
  // never touches the replay history
  char pad[OTP_MAX_BODY];
  char plain[OTP_MAX_BODY];
  int text_len = h.body_len - OTP_CHECK_LEN;
  bool ok = _store->readPad(peer_pub_key, false, h.offset, pad, h.body_len)
            && otp::decrypt(h.body, pad, plain, h.body_len)
            && otp::readCheck(&plain[text_len]) == otp::crc16(text, h.header_len, plain, text_len);
  memset(pad, 0, sizeof(pad));
  if (!ok) {
    memset(plain, 0, sizeof(plain));
    return CODEC_PASS;   // not ours (or corrupted): show exactly what arrived
  }

  OtpPeerState st;
  loadState(peer_pub_key, st);
  uint32_t hash = otp::fnv1a(h.body, h.body_len);
  uint16_t sig = (uint16_t)(hash ^ (hash >> 16));
  uint32_t end = h.offset + h.body_len;

  const char* reject = NULL;
  bool duplicate = false;
  if (h.offset < st.rx_floor) {
    reject = OTP_PREFIX_REPLAY;
  } else {
    for (int i = 0; i < st.rx_count && !reject; i++) {
      const OtpRxRange& r = st.rx[i];
      if (h.offset < r.start + r.len && r.start < end) {   // overlaps an accepted message
        if (r.start == h.offset && r.len == h.body_len && r.sig == sig) {
          duplicate = true;   // the same message again (e.g. a retry): harmless
        } else {
          reject = OTP_PREFIX_REUSE;
        }
      }
    }
  }
  if (reject) {
    memset(plain, 0, sizeof(plain));
    return withPrefix(reject, text, raw_len, out, out_max);
  }

  if (!duplicate) {
    recordRx(st, h.offset, (uint16_t)h.body_len, sig);
    _store->saveState(peer_pub_key, st);
  }
  withPrefix(OTP_PREFIX_OK, plain, text_len, out, out_max);
  memset(plain, 0, sizeof(plain));
  return CODEC_DONE;
}
