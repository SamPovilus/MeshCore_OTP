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

OtpFsPadStore::OtpFsPadStore(FILESYSTEM& fs, const uint8_t* self_pub_key, const char* dir)
  : _fs(&fs), _dir(dir) {
  memcpy(_self_key, self_pub_key, OTP_NAME_KEY_BYTES);
}

static int putKey(char* dest, const uint8_t* key) {
  int n = 0;
  for (int i = 0; i < OTP_NAME_KEY_BYTES; i++) n += sprintf(&dest[n], "%02x", key[i]);
  return n;
}

void OtpFsPadStore::makePadPath(char* dest, const uint8_t* from_key, const uint8_t* to_key) {
  int n = sprintf(dest, "%s/", _dir);
  n += putKey(&dest[n], from_key);
  n += sprintf(&dest[n], "to");
  n += putKey(&dest[n], to_key);
  strcpy(&dest[n], ".txt");
}

void OtpFsPadStore::padPath(char* dest, const uint8_t* peer_key, bool tx) {
  if (tx) makePadPath(dest, _self_key, peer_key);
  else    makePadPath(dest, peer_key, _self_key);
}

void OtpFsPadStore::makeStatePath(char* dest, const uint8_t* peer_key, const char* suffix) {
  int n = sprintf(dest, "%s/", _dir);
  n += putKey(&dest[n], _self_key);
  dest[n++] = '_';
  n += putKey(&dest[n], peer_key);
  strcpy(&dest[n], suffix);
}

bool OtpFsPadStore::isValidPadName(const char* name) const {
  // "<8 hex>to<8 hex>", with this node on one side
  if (strlen(name) != 18 || name[8] != 't' || name[9] != 'o') return false;
  for (int i = 0; i < 18; i++) {
    if (i == 8 || i == 9) continue;
    char c = name[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  }
  char self_hex[9];
  putKey(self_hex, _self_key);
  bool from_self = memcmp(name, self_hex, 8) == 0, to_self = memcmp(&name[10], self_hex, 8) == 0;
  return from_self != to_self;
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

bool OtpFsPadStore::createPad(const char* name) {
  if (!isValidPadName(name)) return false;
  char path[64];
  sprintf(path, "%s/%s.txt", _dir, name);
  // an existing pad is never touched, unless it is still empty (no pad material, so no reuse risk;
  // lets a loader retry 'otp new' after its reply was lost)
  if (_fs->exists(path)) return trimmedLength(path) == 0;
  File f = openWrite(_fs, path);
  if (!f) return false;
  f.close();
  return true;
}

bool OtpFsPadStore::appendPad(const char* name, const char* data, int len) {
  if (!isValidPadName(name)) return false;
  char path[64];
  sprintf(path, "%s/%s.txt", _dir, name);
  File f = openAppend(_fs, path);
  if (!f) return false;
  bool ok = f.write((const uint8_t *)data, len) == (size_t)len;
  f.close();
  return ok;
}

void OtpFsPadStore::removePeer(const uint8_t* peer_key) {
  char path[64];
  padPath(path, peer_key, true);  if (_fs->exists(path)) _fs->remove(path);
  padPath(path, peer_key, false); if (_fs->exists(path)) _fs->remove(path);
  makeStatePath(path, peer_key, ".st");     if (_fs->exists(path)) _fs->remove(path);
  makeStatePath(path, peer_key, ".st.tmp"); if (_fs->exists(path)) _fs->remove(path);
}

uint32_t OtpFsPadStore::padLengthByName(const char* name) {
  if (!isValidPadName(name)) return 0;
  char path[64];
  sprintf(path, "%s/%s.txt", _dir, name);
  return trimmedLength(path);
}

uint32_t OtpFsPadStore::padLength(const uint8_t* pub_key, bool tx) {
  char path[64];
  padPath(path, pub_key, tx);
  return trimmedLength(path);
}

uint32_t OtpFsPadStore::trimmedLength(const char* path) {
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
  char path[64];
  padPath(path, pub_key, tx);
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
  char path[64], tmp_path[64];
  makeStatePath(path, pub_key, ".st");
  makeStatePath(tmp_path, pub_key, ".st.tmp");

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
  char path[64], tmp_path[64];
  makeStatePath(path, pub_key, ".st");
  makeStatePath(tmp_path, pub_key, ".st.tmp");

  // write a complete copy first, then swap it in, so a power cut never leaves only a partial file
  File f = openWrite(_fs, tmp_path);
  if (!f) return false;
  uint32_t magic = OTP_STATE_MAGIC;
  bool ok = f.write((const uint8_t *)&magic, 4) == 4
            && f.write((const uint8_t *)&st, sizeof(st)) == sizeof(st);
  f.flush();
  f.close();
  if (!ok) return false;

  if (_fs->exists(path)) _fs->remove(path);   // (ESP32 logs an error if asked to remove a missing file)
  return _fs->rename(tmp_path, path);
}
