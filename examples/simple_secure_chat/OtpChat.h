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

static void otpBegin(BaseChatMesh& mesh, FILESYSTEM& internal_fs) {
#if defined(ESP32) && defined(P_SD_CS)
  #ifdef PIN_TFT_CS
  pinMode(PIN_TFT_CS, OUTPUT); digitalWrite(PIN_TFT_CS, HIGH);   // keep the display off the bus
  #endif
  otp_sd_spi.begin(P_LORA_SCLK, P_LORA_MISO, P_LORA_MOSI, P_SD_CS);
  if (SD.begin(P_SD_CS, otp_sd_spi, 4000000)) {
    otp_store = new OtpFsPadStore(SD, "/otp", 32);   // FAT: full-key filenames, copy pads from a PC
    Serial.println("OTP: pads on SD card, /otp/<peer-pubkey-hex>.{tx,rx}.txt");
  } else {
    Serial.println("OTP: no SD card, using internal flash");
  }
#endif
  if (otp_store == NULL) {
    otp_store = new OtpFsPadStore(internal_fs, "/otp", 6);
    Serial.println("OTP: pads in internal flash, load with 'otp load tx|rx <chars>'");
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

// 'args' is the text after "otp"
static void otpCommand(const char* args, const ContactInfo* recipient, const uint8_t* self_pub) {
  while (*args == ' ') args++;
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
    Serial.printf("   TX pad: %lu chars, %lu left\n", (unsigned long)tx_len, (unsigned long)otp_codec->txRemaining(pk));
    Serial.printf("   RX pad: %lu chars\n", (unsigned long)rx_len);
  } else if (memcmp(args, "load tx ", 8) == 0 || memcmp(args, "load rx ", 8) == 0) {
    bool tx = args[5] == 't';
    const char* data = &args[8];
    int len = strlen(data);
    for (int i = 0; i < len; i++) {
      if (otp::alphabetIndex(data[i]) < 0) { Serial.println("   ERROR: pad may only contain base64 chars"); return; }
    }
    if (otp_store->appendPad(pk, tx, data, len)) {
      Serial.printf("   %s pad now %lu chars\n", tx ? "TX" : "RX", (unsigned long)otp_store->padLength(pk, tx));
    } else {
      Serial.println("   ERROR: write failed");
    }
  } else if (strcmp(args, "wipe") == 0) {
    otp_store->removePeer(pk);
    Serial.println("   pads and state for this peer deleted");
  } else {
    Serial.println("   otp                 status for current recipient");
    Serial.println("   otp load tx|rx <s>  append base64 chars to a pad (internal flash)");
    Serial.println("   otp wipe            delete pads + state for current recipient");
    Serial.println("   (never re-load a pad that was already used)");
  }
}
