#pragma once
// One-time-pad glue for the serial chat terminal. Only compiled with -D WITH_OTP.

#include <helpers/otp/OtpCodec.h>
#include <helpers/otp/OtpFsPadStore.h>

#if defined(ESP32) && defined(P_SD_CS)
  #include <SD.h>
  #include <SPI.h>
  // Shares the radio's SPI host (HSPI) and pins. Every user wraps its access in a transaction,
  // so the two can take turns; MeshCore is single-threaded.
  static SPIClass otp_sd_spi(HSPI);
#endif

static OtpFsPadStore* otp_store = NULL;
static OtpCodec* otp_codec = NULL;

static void otpBegin(BaseChatMesh& mesh, FILESYSTEM& internal_fs, const uint8_t* self_pub) {
#if defined(ESP32) && defined(P_SD_CS)
  #ifdef PIN_TFT_CS
  pinMode(PIN_TFT_CS, OUTPUT); digitalWrite(PIN_TFT_CS, HIGH);   // keep the display off the bus
  #endif
  otp_sd_spi.begin(P_LORA_SCLK, P_LORA_MISO, P_LORA_MOSI, P_SD_CS);
  if (SD.begin(P_SD_CS, otp_sd_spi, 4000000)) {
    otp_store = new OtpFsPadStore(SD, self_pub);
    Serial.println("OTP: pads on SD card in /otp");
  } else {
    Serial.println("OTP: no SD card, using internal flash");
  }
#endif
  if (otp_store == NULL) {
    otp_store = new OtpFsPadStore(internal_fs, self_pub);
    Serial.println("OTP: pads in internal flash, load with 'otp load <from8>to<to8> <chars>'");
  }
  otp_store->begin();
  otp_codec = new OtpCodec(*otp_store);
  mesh.setTextCodec(otp_codec);
}

static const char* otpStatusText(OtpCodec::Status s) {
  switch (s) {
    case OtpCodec::BAD_CHAR:      return "OTP: text may only use A-Z a-z 0-9 + /";
    case OtpCodec::PAD_EXHAUSTED: return "OTP: not enough TX pad left";
    case OtpCodec::TOO_LONG:      return "OTP: message too long";
    case OtpCodec::STORE_FAILED:  return "OTP: could not read pad / save state";
    default:                      return NULL;
  }
}

static void otpPrintKey(const char* label, const uint8_t* key) {
  Serial.print(label);
  mesh::Utils::printHex(Serial, key, PUB_KEY_SIZE);
  Serial.println();
}

static void otpPrintPadName(const uint8_t* from, const uint8_t* to) {
  for (int i = 0; i < OTP_NAME_KEY_BYTES; i++) Serial.printf("%02x", from[i]);
  Serial.print("to");
  for (int i = 0; i < OTP_NAME_KEY_BYTES; i++) Serial.printf("%02x", to[i]);
  Serial.print(".txt");
}

// 'args' is the text after "otp"
static void otpCommand(const char* args, const ContactInfo* recipient, const uint8_t* self_pub) {
  while (*args == ' ') args++;
  if (memcmp(args, "new ", 4) == 0) {   // otp new <from8>to<to8>
    const char* name = &args[4];
    if (!otp_store->isValidPadName(name)) {
      Serial.println("   ERROR: name must be <from8>to<to8> (lowercase hex), one side this node");
    } else if (otp_store->createPad(name)) {
      Serial.printf("   %s pad created\n", name);
    } else {
      Serial.println("   ERROR: pad already exists (or write failed); 'otp wipe' it first");
    }
    return;
  }
  if (memcmp(args, "load ", 5) == 0) {   // otp load <from8>to<to8> <chars>
    char name[19];
    const char* data = &args[5];
    int n = 0;
    while (*data && *data != ' ' && n < 18) name[n++] = *data++;
    name[n] = 0;
    while (*data == ' ') data++;
    if (!otp_store->isValidPadName(name)) {
      Serial.println("   ERROR: name must be <from8>to<to8> (lowercase hex), one side this node");
      return;
    }
    int len = strlen(data);
    for (int i = 0; i < len; i++) {
      if (otp::alphabetIndex(data[i]) < 0) { Serial.println("   ERROR: pad may only contain base64 chars"); return; }
    }
    if (len > 0 && otp_store->appendPad(name, data, len)) {
      Serial.printf("   %s pad now loaded +%d\n", name, len);
    } else {
      Serial.println("   ERROR: write failed");
    }
    return;
  }
  if (recipient == NULL) {
    otpPrintKey("   my key:   ", self_pub);
    Serial.println("   select a recipient with 'to' first");
    return;
  }
  const uint8_t* pk = recipient->id.pub_key;

  if (*args == 0) {   // status
    otpPrintKey("   my key:   ", self_pub);
    otpPrintKey("   peer key: ", pk);
    uint32_t tx_len = otp_store->padLength(pk, true), rx_len = otp_store->padLength(pk, false);
    Serial.print("   TX pad ");
    otpPrintPadName(self_pub, pk);
    Serial.printf(": %lu chars, %lu left\n", (unsigned long)tx_len, (unsigned long)otp_codec->txRemaining(pk));
    Serial.print("   RX pad ");
    otpPrintPadName(pk, self_pub);
    Serial.printf(": %lu chars\n", (unsigned long)rx_len);
  } else if (strcmp(args, "wipe") == 0) {
    otp_store->removePeer(pk);
    Serial.println("   pads and state for this peer deleted");
  } else {
    Serial.println("   otp                 status for current recipient");
    Serial.println("   otp new <from8>to<to8>       create an empty pad (fails if it exists)");
    Serial.println("   otp load <from8>to<to8> <s>  append base64 chars to it (internal flash)");
    Serial.println("   otp wipe            delete pads + state for current recipient");
    Serial.println("   (never re-load a pad that was already used)");
  }
}
