#pragma once

#include <stddef.h>
#include <stdint.h>

/*
 * Wire format of an OTP message (carried as the text of a normal direct message):
 *
 *   '~'  FMT  L  OFFSET[L]  CIPHERTEXT
 *
 *   '~'        marker (not in the base64 alphabet)
 *   FMT        header format identifier, one char:
 *                'A'  reserved (first prototype: no check; no longer sent or accepted)
 *                'B'  base64 alphabet + CRC. Header holds only the offset.
 *   L          one base64 digit: number of chars in the rest of the header (1..OTP_MAX_OFFSET_DIGITS)
 *   OFFSET     big-endian base64 digits: position of CIPHERTEXT[0] in the sender's TX pad
 *   CIPHERTEXT encrypt(PLAINTEXT + CHECK), c[i] = ALPHABET[(idx(p[i]) + idx(pad[offset+i])) % 64]
 *   CHECK      (format B) CRC-16/CCITT-FALSE over the header chars + PLAINTEXT, as 3 big-endian
 *              base64 digits (18 bits, top 2 always zero). A message that fails the check is
 *              treated as ordinary text, so plain messages starting with "~B" are never mangled.
 */

#define OTP_MARKER              '~'
#define OTP_FMT_B64_NOCHECK     'A'    // reserved, not accepted
#define OTP_FMT_B64_CRC16       'B'
#define OTP_CHECK_LEN           3      // base64 digits carrying the CRC-16
#define OTP_MAX_OFFSET_DIGITS   5      // 64^5 = 2^30 pad chars, fits in uint32_t
#define OTP_MAX_HEADER_LEN      (3 + OTP_MAX_OFFSET_DIGITS)
#define OTP_ALPHABET_SIZE       64

namespace otp {

extern const char ALPHABET[OTP_ALPHABET_SIZE + 1];

// index of c in ALPHABET, or -1
int alphabetIndex(char c);

// number of base64 digits needed to write 'offset' (at least 1)
int offsetDigits(uint32_t offset);

// Writes a format-B header for 'offset' into 'out' (no NUL). Returns header length, or 0 if 'out_max' is too small.
int writeHeader(uint32_t offset, char* out, int out_max);

struct Header {
  char fmt;
  uint32_t offset;
  int header_len;
  const char* body;   // ciphertext (includes the encrypted CHECK)
  int body_len;
};

enum ParseResult {
  PARSE_NOT_OTP = 0,   // no marker: an ordinary message
  PARSE_OK,
  PARSE_MALFORMED,
  PARSE_UNKNOWN_FMT,
};

ParseResult parseHeader(const char* text, Header& h);

// out[i] = ALPHABET[(idx(in[i]) +/- idx(pad[i])) % 64]. Returns false if any char of 'in' or 'pad'
// is outside the alphabet. 'out' is not NUL-terminated.
bool encrypt(const char* plain, const char* pad, char* out, int len);
bool decrypt(const char* cipher, const char* pad, char* out, int len);

// CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF), chained over two buffers
uint16_t crc16(const char* a, int a_len, const char* b, int b_len);

// writes 'crc' as OTP_CHECK_LEN base64 digits (no NUL)
void writeCheck(uint16_t crc, char* out);
// reads OTP_CHECK_LEN digits; returns -1 if invalid (bad char, or top bits set)
int32_t readCheck(const char* in);

// small non-cryptographic hash, used to recognise duplicates
uint32_t fnv1a(const char* data, int len);

}
