#include "OtpFsPadStore.h"
#include <string.h>
#include <stdio.h>

#define OTP_STATE_MAGIC  0x3150544Fu   // "OTP1"

static File openRead(FILESYSTEM* fs, const char* path) {
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  return fs->open(path, FILE_O_READ);
#elif defined(RP2040_PLATFORM)
  return fs->open(path, "r");
#else
  return fs->open(path, "r", false);
#endif
}

static File openWrite(FILESYSTEM* fs, const char* path) {
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  fs->remove(path);
  return fs->open(path, FILE_O_WRITE);
#elif defined(RP2040_PLATFORM)
  return fs->open(path, "w");
#else
  return fs->open(path, "w", true);
#endif
}

void OtpFsPadStore::begin() {
  if (!_fs->exists(_dir)) _fs->mkdir(_dir);
}

void OtpFsPadStore::makePath(char* dest, const uint8_t* pub_key, const char* suffix) {
  int n = sprintf(dest, "%s/", _dir);
  for (int i = 0; i < _key_bytes; i++) n += sprintf(&dest[n], "%02x", pub_key[i]);
  strcpy(&dest[n], suffix);
}

static File openAppend(FILESYSTEM* fs, const char* path) {
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  return fs->open(path, FILE_O_WRITE);   // Adafruit LittleFS: FILE_O_WRITE appends
#elif defined(RP2040_PLATFORM)
  return fs->open(path, "a");
#else
  return fs->open(path, "a", true);
#endif
}

bool OtpFsPadStore::appendPad(const uint8_t* pub_key, bool tx, const char* data, int len) {
  char path[96];
  makePath(path, pub_key, tx ? ".tx.txt" : ".rx.txt");
  File f = openAppend(_fs, path);
  if (!f) return false;
  bool ok = f.write((const uint8_t *)data, len) == (size_t)len;
  f.close();
  return ok;
}

void OtpFsPadStore::removePeer(const uint8_t* pub_key) {
  const char* suffixes[] = { ".tx.txt", ".rx.txt", ".state", ".state.tmp" };
  char path[100];
  for (int i = 0; i < 4; i++) {
    makePath(path, pub_key, suffixes[i]);
    if (_fs->exists(path)) _fs->remove(path);
  }
}

uint32_t OtpFsPadStore::padLength(const uint8_t* pub_key, bool tx) {
  char path[96];
  makePath(path, pub_key, tx ? ".tx.txt" : ".rx.txt");
  if (!_fs->exists(path)) return 0;
  File f = openRead(_fs, path);
  if (!f) return 0;
  uint32_t len = f.size();
  // ignore trailing line endings/whitespace that editors add
  while (len > 0) {
    f.seek(len - 1);
    int c = f.read();
    if (c != '\n' && c != '\r' && c != ' ' && c != '\t') break;
    len--;
  }
  f.close();
  return len;
}

bool OtpFsPadStore::readPad(const uint8_t* pub_key, bool tx, uint32_t offset, char* dest, int len) {
  char path[96];
  makePath(path, pub_key, tx ? ".tx.txt" : ".rx.txt");
  File f = openRead(_fs, path);
  if (!f) return false;
  bool ok = f.seek(offset) && f.read((uint8_t *)dest, len) == len;
  f.close();
  return ok;
}

static bool readState(FILESYSTEM* fs, const char* path, OtpPeerState& st) {
  File f = openRead(fs, path);
  if (!f) return false;
  uint32_t magic = 0;
  bool ok = f.read((uint8_t *)&magic, 4) == 4 && magic == OTP_STATE_MAGIC
            && f.read((uint8_t *)&st, sizeof(st)) == sizeof(st);
  f.close();
  return ok;
}

bool OtpFsPadStore::loadState(const uint8_t* pub_key, OtpPeerState& st) {
  char path[96], tmp_path[100];
  makePath(path, pub_key, ".state");
  sprintf(tmp_path, "%s.tmp", path);

  bool have_main = _fs->exists(path), have_tmp = _fs->exists(tmp_path);
  if (!have_main && !have_tmp) return false;   // never used: start of both pads

  OtpPeerState tmp;
  if ((have_main && readState(_fs, path, tmp)) || (have_tmp && readState(_fs, tmp_path, tmp))) {
    st = tmp;
    return true;
  }
  // State exists but is unreadable. Starting again from offset 0 would REUSE pad, so fail safe:
  // treat both pads as used up until someone deletes the state file deliberately.
  memset(&st, 0, sizeof(st));
  st.tx_next = 0xFFFFFFFF;
  st.rx_floor = 0xFFFFFFFF;
  return true;
}

bool OtpFsPadStore::saveState(const uint8_t* pub_key, const OtpPeerState& st) {
  char path[96], tmp_path[100];
  makePath(path, pub_key, ".state");
  sprintf(tmp_path, "%s.tmp", path);

  // write a complete copy first, then swap it in, so a power cut never leaves only a partial file
  File f = openWrite(_fs, tmp_path);
  if (!f) return false;
  uint32_t magic = OTP_STATE_MAGIC;
  bool ok = f.write((const uint8_t *)&magic, 4) == 4
            && f.write((const uint8_t *)&st, sizeof(st)) == sizeof(st);
  f.flush();
  f.close();
  if (!ok) return false;

  _fs->remove(path);
  return _fs->rename(tmp_path, path);
}
