#pragma once
// One-time-pad start-up shared by the firmwares that offer OTP (only compiled with -D WITH_OTP).
// Include it from exactly one .cpp per firmware: it defines the store and codec objects.
//
// Pads live on the microSD card when the board has one (P_SD_CS defined and a card inserted),
// otherwise in internal flash. Either way they are in /otp; see helpers/otp/DESIGN.md.

#include <helpers/BaseChatMesh.h>
#include <helpers/otp/OtpCodec.h>
#include <helpers/otp/OtpFsPadStore.h>

#if defined(ESP32) && defined(P_SD_CS)
  #include <SD.h>
  #include <SPI.h>
  // The T-Deck's SD card shares SCK/MISO/MOSI with the radio and the display. Every user wraps its
  // access in an SPI transaction with its own chip select, and MeshCore is single-threaded.
  static SPIClass otp_sd_spi(HSPI);
#endif

static OtpFsPadStore* otp_store = NULL;
static OtpCodec* otp_codec = NULL;

// Picks the pad storage, then hooks the codec into the mesh. log may be NULL (e.g. when the
// USB serial port carries the companion protocol and must not see stray text).
static void otpSetup(BaseChatMesh& mesh, FILESYSTEM& internal_fs, const uint8_t* self_pub, Print* log) {
#if defined(ESP32) && defined(P_SD_CS)
  #ifdef PIN_TFT_CS
  pinMode(PIN_TFT_CS, OUTPUT); digitalWrite(PIN_TFT_CS, HIGH);   // keep the display off the bus
  #endif
  otp_sd_spi.begin(P_LORA_SCLK, P_LORA_MISO, P_LORA_MOSI, P_SD_CS);
  if (SD.begin(P_SD_CS, otp_sd_spi, 4000000)) {
    otp_store = new OtpFsPadStore(SD, self_pub);
    if (log) log->println("OTP: pads on SD card in /otp");
  } else if (log) {
    log->println("OTP: no SD card, using internal flash");
  }
#endif
  if (otp_store == NULL) {
    otp_store = new OtpFsPadStore(internal_fs, self_pub);
    if (log) log->println("OTP: pads in internal flash in /otp");
  }
  otp_store->begin();
  otp_codec = new OtpCodec(*otp_store);
  mesh.setTextCodec(otp_codec);
}
