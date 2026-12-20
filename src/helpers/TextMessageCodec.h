#pragma once

#include <stdint.h>

/**
 * \brief  Optional hook for transforming the text of direct (TXT_TYPE_PLAIN) messages.
 *
 * Register one with BaseChatMesh::setTextCodec(). Encoding happens before the message is
 * packed and encrypted; decoding happens after it has been decrypted, before onMessageRecv().
 * ACKs are always computed over the wire text, so the codec is invisible to the peer's firmware.
 */
class TextMessageCodec {
public:
  enum {
    CODEC_REJECT = -1,  // do not send / drop
    CODEC_PASS   = 0,   // use the text unchanged
    CODEC_DONE   = 1,   // 'out' holds the transformed, NUL-terminated text
  };

  virtual int encodeOutgoing(const uint8_t* peer_pub_key, uint32_t timestamp, const char* text,
                             char* out, int out_max) = 0;
  virtual int decodeIncoming(const uint8_t* peer_pub_key, uint32_t timestamp, const char* text,
                             char* out, int out_max) = 0;
  virtual ~TextMessageCodec() { }
};
