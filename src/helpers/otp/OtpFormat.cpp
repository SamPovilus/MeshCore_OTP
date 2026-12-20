#include "OtpFormat.h"
#include <string.h>

namespace otp {

const char ALPHABET[OTP_ALPHABET_SIZE + 1] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

int alphabetIndex(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+') return 62;
  if (c == '/') return 63;
  return -1;
}

int offsetDigits(uint32_t offset) {
  int n = 1;
  while (offset >= OTP_ALPHABET_SIZE) {
    offset /= OTP_ALPHABET_SIZE;
    n++;
  }
  return n;
}

int writeHeader(uint32_t offset, char* out, int out_max) {
  int digits = offsetDigits(offset);
  if (digits > OTP_MAX_OFFSET_DIGITS) return 0;
  int len = 3 + digits;
  if (len > out_max) return 0;

  out[0] = OTP_MARKER;
  out[1] = OTP_FMT_B64_CRC16;
  out[2] = ALPHABET[digits];
  for (int i = digits - 1; i >= 0; i--) {
    out[3 + i] = ALPHABET[offset % OTP_ALPHABET_SIZE];
    offset /= OTP_ALPHABET_SIZE;
  }
  return len;
}

ParseResult parseHeader(const char* text, Header& h) {
  if (text[0] != OTP_MARKER) return PARSE_NOT_OTP;
  h.fmt = text[1];
  if (h.fmt == 0) return PARSE_MALFORMED;
  if (h.fmt != OTP_FMT_B64_CRC16) return PARSE_UNKNOWN_FMT;

  int digits = alphabetIndex(text[2]);
  if (digits < 1 || digits > OTP_MAX_OFFSET_DIGITS) return PARSE_MALFORMED;

  uint32_t offset = 0;
  for (int i = 0; i < digits; i++) {
    int v = alphabetIndex(text[3 + i]);   // also stops at NUL (-1)
    if (v < 0) return PARSE_MALFORMED;
    offset = offset * OTP_ALPHABET_SIZE + v;
  }
  h.offset = offset;
  h.header_len = 3 + digits;
  h.body = &text[h.header_len];
  h.body_len = strlen(h.body);
  return h.body_len > OTP_CHECK_LEN ? PARSE_OK : PARSE_MALFORMED;   // at least one char of text
}

static bool combine(const char* in, const char* pad, char* out, int len, int sign) {
  for (int i = 0; i < len; i++) {
    int a = alphabetIndex(in[i]);
    int k = alphabetIndex(pad[i]);
    if (a < 0 || k < 0) return false;
    out[i] = ALPHABET[(a + sign * k + OTP_ALPHABET_SIZE) % OTP_ALPHABET_SIZE];
  }
  return true;
}

bool encrypt(const char* plain, const char* pad, char* out, int len) { return combine(plain, pad, out, len, 1); }
bool decrypt(const char* cipher, const char* pad, char* out, int len) { return combine(cipher, pad, out, len, -1); }

static uint16_t crc16Update(uint16_t crc, const char* data, int len) {
  for (int i = 0; i < len; i++) {
    crc ^= (uint16_t)((uint8_t)data[i]) << 8;
    for (int b = 0; b < 8; b++) {
      crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
    }
  }
  return crc;
}

uint16_t crc16(const char* a, int a_len, const char* b, int b_len) {
  return crc16Update(crc16Update(0xFFFF, a, a_len), b, b_len);
}

void writeCheck(uint16_t crc, char* out) {
  out[0] = ALPHABET[(crc >> 12) & 0x3F];   // top 2 bits of this digit are always 0
  out[1] = ALPHABET[(crc >> 6) & 0x3F];
  out[2] = ALPHABET[crc & 0x3F];
}

int32_t readCheck(const char* in) {
  int d0 = alphabetIndex(in[0]), d1 = alphabetIndex(in[1]), d2 = alphabetIndex(in[2]);
  if (d0 < 0 || d1 < 0 || d2 < 0 || d0 > 0x0F) return -1;
  return (d0 << 12) | (d1 << 6) | d2;
}

uint32_t fnv1a(const char* data, int len) {
  uint32_t h = 2166136261u;
  for (int i = 0; i < len; i++) {
    h ^= (uint8_t)data[i];
    h *= 16777619u;
  }
  return h;
}

}
