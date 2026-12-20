#include <gtest/gtest.h>

#include <map>
#include <string>
#include <string.h>

#include <helpers/otp/OtpCodec.h>

// In-memory store: pads keyed by (peer key byte 0, direction).
class MemPadStore : public OtpPadStore {
public:
  std::map<std::pair<uint8_t, bool>, std::string> pads;
  std::map<uint8_t, OtpPeerState> states;
  bool fail_save = false;

  uint32_t padLength(const uint8_t* pk, bool tx) override {
    auto it = pads.find({pk[0], tx});
    return it == pads.end() ? 0 : it->second.size();
  }
  bool readPad(const uint8_t* pk, bool tx, uint32_t offset, char* dest, int len) override {
    auto it = pads.find({pk[0], tx});
    if (it == pads.end() || offset + len > it->second.size()) return false;
    memcpy(dest, it->second.data() + offset, len);
    return true;
  }
  bool loadState(const uint8_t* pk, OtpPeerState& st) override {
    auto it = states.find(pk[0]);
    if (it == states.end()) return false;
    st = it->second;
    return true;
  }
  bool saveState(const uint8_t* pk, const OtpPeerState& st) override {
    if (fail_save) return false;
    states[pk[0]] = st;
    return true;
  }
};

static std::string makePad(int len, uint32_t seed) {
  std::string s;
  for (int i = 0; i < len; i++) {
    seed = seed * 1103515245u + 12345u;
    s += otp::ALPHABET[(seed >> 16) & 63];
  }
  return s;
}

struct Pair : public ::testing::Test {
  uint8_t alice_pk[32], bob_pk[32];
  MemPadStore alice_store, bob_store;
  OtpCodec alice{alice_store}, bob{bob_store};
  char wire[161], out[200];

  void SetUp() override {
    memset(alice_pk, 0xA1, sizeof(alice_pk));
    memset(bob_pk, 0xB0, sizeof(bob_pk));
    std::string a_to_b = makePad(400, 1), b_to_a = makePad(400, 2);
    alice_store.pads[{bob_pk[0], true}] = a_to_b;     // Alice's TX pad for Bob
    bob_store.pads[{alice_pk[0], false}] = a_to_b;    // == Bob's RX pad for Alice
    bob_store.pads[{alice_pk[0], true}] = b_to_a;
    alice_store.pads[{bob_pk[0], false}] = b_to_a;
  }

  int send(const char* text, uint32_t ts = 1000) {
    return alice.encodeOutgoing(bob_pk, ts, text, wire, sizeof(wire));
  }
  std::string recv(const char* w) {
    int rc = bob.decodeIncoming(alice_pk, 1000, w, out, sizeof(out));
    return rc == TextMessageCodec::CODEC_DONE ? std::string(out) : std::string("PASS");
  }
};

TEST(OtpFormat, AlphabetIndexRoundTrips) {
  for (int i = 0; i < 64; i++) EXPECT_EQ(i, otp::alphabetIndex(otp::ALPHABET[i]));
  EXPECT_EQ(-1, otp::alphabetIndex('~'));
  EXPECT_EQ(-1, otp::alphabetIndex(' '));
  EXPECT_EQ(-1, otp::alphabetIndex(0));
}

TEST(OtpFormat, HeaderLayout) {
  char buf[16];
  // offset 0 -> "~B" + L='B'(1) + "A"
  ASSERT_EQ(4, otp::writeHeader(0, buf, sizeof(buf)));
  EXPECT_EQ(std::string("~BBA"), std::string(buf, 4));
  // offset 64 -> two digits "BA"
  ASSERT_EQ(5, otp::writeHeader(64, buf, sizeof(buf)));
  EXPECT_EQ(std::string("~BCBA"), std::string(buf, 5));
}

TEST(OtpFormat, HeaderRoundTrips) {
  uint32_t offsets[] = {0, 1, 63, 64, 4095, 4096, 262143, 1u << 29, (1u << 30) - 1};
  for (uint32_t off : offsets) {
    char buf[32];
    int n = otp::writeHeader(off, buf, sizeof(buf));
    ASSERT_GT(n, 0);
    strcpy(&buf[n], "QQQQ");
    otp::Header h;
    ASSERT_EQ(otp::PARSE_OK, otp::parseHeader(buf, h));
    EXPECT_EQ(off, h.offset);
    EXPECT_EQ(OTP_FMT_B64_CRC16, h.fmt);
    EXPECT_EQ(n, h.header_len);
    EXPECT_EQ(4, h.body_len);
  }
  char buf[32];
  EXPECT_EQ(0, otp::writeHeader(1u << 30, buf, sizeof(buf)));   // needs 6 digits: unsupported
}

TEST(OtpFormat, ParseRejects) {
  otp::Header h;
  EXPECT_EQ(otp::PARSE_NOT_OTP, otp::parseHeader("hello", h));
  EXPECT_EQ(otp::PARSE_UNKNOWN_FMT, otp::parseHeader("~hi there", h));
  EXPECT_EQ(otp::PARSE_UNKNOWN_FMT, otp::parseHeader("~ABAxxxx", h));   // format A is retired
  EXPECT_EQ(otp::PARSE_MALFORMED, otp::parseHeader("~", h));
  EXPECT_EQ(otp::PARSE_MALFORMED, otp::parseHeader("~BA", h));      // L = 0
  EXPECT_EQ(otp::PARSE_MALFORMED, otp::parseHeader("~BG", h));      // L = 6
  EXPECT_EQ(otp::PARSE_MALFORMED, otp::parseHeader("~BC", h));      // offset truncated
  EXPECT_EQ(otp::PARSE_MALFORMED, otp::parseHeader("~BBA", h));     // no body
  EXPECT_EQ(otp::PARSE_MALFORMED, otp::parseHeader("~BBAQQQ", h));  // check only, no text
}

TEST(OtpFormat, Crc16KnownValue) {
  // CRC-16/CCITT-FALSE check value
  EXPECT_EQ(0x29B1, otp::crc16("1234", 4, "56789", 5));
  char buf[3];
  otp::writeCheck(0x29B1, buf);
  EXPECT_EQ(0x29B1, otp::readCheck(buf));
  EXPECT_EQ(-1, otp::readCheck("Q//"));   // top digit > 15: can't be a CRC-16
}

TEST_F(Pair, RoundTrip) {
  ASSERT_EQ(TextMessageCodec::CODEC_DONE, send("HelloBob123"));
  EXPECT_EQ(0, strncmp(wire, "~BBA", 4));
  EXPECT_EQ(4u + 11u + OTP_CHECK_LEN, strlen(wire));
  EXPECT_EQ(std::string::npos, std::string(wire).find("HelloBob123"));
  EXPECT_EQ("[otp] HelloBob123", recv(wire));
}

TEST_F(Pair, ConsecutiveMessagesUseNextOffset) {
  ASSERT_EQ(TextMessageCodec::CODEC_DONE, send("abc", 1));
  ASSERT_EQ(TextMessageCodec::CODEC_DONE, send("defg", 2));
  otp::Header h;
  ASSERT_EQ(otp::PARSE_OK, otp::parseHeader(wire, h));
  EXPECT_EQ(3u + OTP_CHECK_LEN, h.offset);
  EXPECT_EQ(400u - 7u - 2 * OTP_CHECK_LEN, alice.txRemaining(bob_pk));
}

TEST_F(Pair, BothDirections) {
  ASSERT_EQ(TextMessageCodec::CODEC_DONE, send("ping"));
  EXPECT_EQ("[otp] ping", recv(wire));
  ASSERT_EQ(TextMessageCodec::CODEC_DONE, bob.encodeOutgoing(alice_pk, 5, "pong", wire, sizeof(wire)));
  ASSERT_EQ(TextMessageCodec::CODEC_DONE, alice.decodeIncoming(bob_pk, 5, wire, out, sizeof(out)));
  EXPECT_STREQ("[otp] pong", out);
}

TEST_F(Pair, NoPadMeansPlainMessage) {
  uint8_t carol_pk[32];
  memset(carol_pk, 0xC0, sizeof(carol_pk));
  EXPECT_EQ(TextMessageCodec::CODEC_PASS, alice.encodeOutgoing(carol_pk, 1, "hi carol", wire, sizeof(wire)));
  EXPECT_EQ(OtpCodec::NO_PAD, alice.lastStatus());
}

TEST_F(Pair, OrdinaryIncomingTextPasses) {
  EXPECT_EQ("PASS", recv("hello there"));
  EXPECT_EQ("PASS", recv("~5 min away"));
  EXPECT_EQ("PASS", recv("~Bob says hi"));
  EXPECT_EQ("PASS", recv("~BBAnana"));   // a valid-looking header, but the CRC fails
}

TEST_F(Pair, RejectsCharsOutsideAlphabet) {
  EXPECT_EQ(TextMessageCodec::CODEC_REJECT, send("hello bob"));   // space
  EXPECT_EQ(OtpCodec::BAD_CHAR, alice.lastStatus());
  EXPECT_EQ(400u, alice.txRemaining(bob_pk));                     // nothing consumed
}

TEST_F(Pair, RejectsWhenPadExhausted) {
  std::string big(150, 'x');
  ASSERT_EQ(TextMessageCodec::CODEC_DONE, send(big.c_str(), 1));
  ASSERT_EQ(TextMessageCodec::CODEC_DONE, send(big.c_str(), 2));
  EXPECT_EQ(TextMessageCodec::CODEC_REJECT, send(big.c_str(), 3));   // 2 x 153 used, 153 > 94 left
  EXPECT_EQ(OtpCodec::PAD_EXHAUSTED, alice.lastStatus());
  EXPECT_EQ(400u - 2 * (150u + OTP_CHECK_LEN), alice.txRemaining(bob_pk));
}

TEST_F(Pair, RejectsWhenStateCannotBeSaved) {
  alice_store.fail_save = true;
  EXPECT_EQ(TextMessageCodec::CODEC_REJECT, send("abc"));
  EXPECT_EQ(OtpCodec::STORE_FAILED, alice.lastStatus());
}

TEST_F(Pair, RetryReusesOffsetAndCiphertext) {
  ASSERT_EQ(TextMessageCodec::CODEC_DONE, send("retryme", 77));
  std::string first(wire);
  ASSERT_EQ(TextMessageCodec::CODEC_DONE, send("retryme", 77));
  EXPECT_EQ(first, std::string(wire));
  EXPECT_EQ(400u - 7u - OTP_CHECK_LEN, alice.txRemaining(bob_pk));
  // same timestamp, different text -> fresh pad
  ASSERT_EQ(TextMessageCodec::CODEC_DONE, send("other", 77));
  EXPECT_NE(first, std::string(wire));
}

TEST_F(Pair, DuplicateDeliveryDecodesAgain) {
  ASSERT_EQ(TextMessageCodec::CODEC_DONE, send("dup"));
  std::string w(wire);
  EXPECT_EQ("[otp] dup", recv(w.c_str()));
  EXPECT_EQ("[otp] dup", recv(w.c_str()));
}

TEST_F(Pair, DetectsPadReuse) {
  ASSERT_EQ(TextMessageCodec::CODEC_DONE, send("first", 1));
  EXPECT_EQ("[otp] first", recv(wire));
  // Alice's state gets rolled back (e.g. an old SD backup) and she reuses offset 0
  alice_store.states.clear();
  ASSERT_EQ(TextMessageCodec::CODEC_DONE, send("second", 2));
  EXPECT_EQ(0, strncmp(wire, "~BBA", 4));
  EXPECT_EQ(0u, recv(wire).find(OTP_PREFIX_REUSE));
}

TEST_F(Pair, TamperedMessageFailsCheckAndShowsRaw) {
  ASSERT_EQ(TextMessageCodec::CODEC_DONE, send("PayBob100", 1));
  std::string good(wire);
  for (size_t i = 4; i < good.size(); i++) {   // change each ciphertext/check char in turn
    std::string bad = good;
    bad[i] = otp::ALPHABET[(otp::alphabetIndex(bad[i]) + 1) % 64];
    EXPECT_EQ("PASS", recv(bad.c_str())) << "position " << i;
  }
  EXPECT_EQ("[otp] PayBob100", recv(good.c_str()));   // the rejects didn't poison the history
}

TEST_F(Pair, RandomLookalikesAlmostNeverDecode) {
  uint32_t seed = 42;
  int decoded = 0;
  for (int n = 0; n < 20000; n++) {
    std::string fake = "~BBA";
    for (int i = 0; i < 12; i++) {
      seed = seed * 1103515245u + 12345u;
      fake += otp::ALPHABET[(seed >> 16) & 63];
    }
    if (recv(fake.c_str()) != "PASS") decoded++;
  }
  EXPECT_LE(decoded, 2);   // expected rate is 1 in 2^18
}

TEST_F(Pair, OutOfOrderAccepted) {
  ASSERT_EQ(TextMessageCodec::CODEC_DONE, send("one", 1));
  std::string m1(wire);
  ASSERT_EQ(TextMessageCodec::CODEC_DONE, send("two", 2));
  EXPECT_EQ("[otp] two", recv(wire));
  EXPECT_EQ("[otp] one", recv(m1.c_str()));
}

TEST_F(Pair, OldOffsetsRejectedAfterEviction) {
  ASSERT_EQ(TextMessageCodec::CODEC_DONE, send("a", 0));
  std::string oldest(wire);
  EXPECT_EQ("[otp] a", recv(oldest.c_str()));
  for (int i = 1; i <= OTP_RX_HISTORY; i++) {
    ASSERT_EQ(TextMessageCodec::CODEC_DONE, send("b", i));
    EXPECT_EQ("[otp] b", recv(wire));
  }
  EXPECT_EQ(0u, recv(oldest.c_str()).find(OTP_PREFIX_REPLAY));
}

TEST_F(Pair, MissingRxPadAndPastEnd) {
  bob_store.pads.erase({alice_pk[0], false});
  ASSERT_EQ(TextMessageCodec::CODEC_DONE, send("abc"));
  EXPECT_EQ(0u, recv(wire).find(OTP_PREFIX_NO_PAD));

  bob_store.pads[{alice_pk[0], false}] = makePad(400, 1).substr(0, 2);
  EXPECT_EQ(0u, recv(wire).find(OTP_PREFIX_PAD_END));
}

TEST_F(Pair, MalformedHeaderPasses) {
  EXPECT_EQ("PASS", recv("~BZ!!"));
  EXPECT_EQ("PASS", recv("~BBA"));
}

TEST_F(Pair, LongestMessageFitsInMeshTextLimit) {
  // 160-char MeshCore limit, offset needs 2 digits -> 5-char header + 3 check chars, 152 chars of text
  std::string pad = makePad(5000, 3);
  alice_store.pads[{bob_pk[0], true}] = pad;
  bob_store.pads[{alice_pk[0], false}] = pad;
  ASSERT_EQ(TextMessageCodec::CODEC_DONE, send("x", 1));   // move offset to 1
  std::string msg(152, 'M');
  // force offset >= 64 so the header is 5 chars
  for (int i = 0; i < 70; i++) ASSERT_EQ(TextMessageCodec::CODEC_DONE, send("y", 100 + i));
  ASSERT_EQ(TextMessageCodec::CODEC_DONE, send(msg.c_str(), 999));
  EXPECT_EQ(160u, strlen(wire));
  EXPECT_EQ(TextMessageCodec::CODEC_REJECT, send((msg + "M").c_str(), 1000));
  EXPECT_EQ(OtpCodec::TOO_LONG, alice.lastStatus());
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
