// test_author_gate.cpp — Ed25519 author gate unit tests (PC build, no Android headers)
// Build cmd (see run_tests.py step 4):
//   g++ -std=c++17 -DITACHI_DEV -I$BASE/tests/pc_stubs -I$BASE/include -I$BASE \
//       -o test_author_gate test_author_gate.cpp $BASE/src/AuthorGate.cpp tweetnacl.o
// -I$BASE/tests/pc_stubs: provides stub android/log.h and sys/system_properties.h
// -DITACHI_DEV: activates compile-time gate bypass (A6-FIX)

#include <cassert>
#include <iostream>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <sys/system_properties.h>

// Provide real implementations of the stub-declared functions so the linker is happy.
// These override the declarations in pc_stubs/android/log.h and pc_stubs/sys/system_properties.h.

// prop override — test-controllable
static const char* gAuthorProp = nullptr;

// Forward declared before impl so test_getprop is visible
static int test_getprop(const char* key, char* buf);

// These are defined as extern "C" to match the stub declarations
extern "C" {
    int __android_log_print(int /*prio*/, const char* /*tag*/, const char* /*fmt*/, ...) {
        return 0;
    }
    int __system_property_get(const char* key, char* buf) {
        return test_getprop(key, buf);
    }
}

static int test_getprop(const char* key, char* buf) {
    if (strcmp(key, "ro.itachi.author") == 0 && gAuthorProp) {
        strncpy(buf, gAuthorProp, PROP_VALUE_MAX - 1);
        buf[PROP_VALUE_MAX - 1] = '\0';
        return (int)strlen(buf);
    }
    // A6: persist.itachi.dev no longer checked at runtime — not injected here.
    buf[0] = '\0';
    return 0;
}

// Now include AuthorGate.cpp directly (test pattern)
// It will find android/log.h and sys/system_properties.h from pc_stubs/ via -I
#include "../src/AuthorGate.cpp"

// TweetNaCl for key gen/sign
extern "C" {
#include "../tweetnacl/tweetnacl.h"
}

// --- tests ---

static void test_sha256_basic() {
    // SHA-256("") = e3b0c44298fc1c149afbf4c8996fb924...
    uint8_t out[32];
    FILE* f = fopen("/tmp/itachi_sha256_test", "wb");
    assert(f != nullptr); fclose(f);
    bool ok = itachi::sha256File("/tmp/itachi_sha256_test", out);
    assert(ok);
    static const uint8_t expected[32] = {
        0xe3,0xb0,0xc4,0x42,0x98,0xfc,0x1c,0x14,
        0x9a,0xfb,0xf4,0xc8,0x99,0x6f,0xb9,0x24,
        0x27,0xae,0x41,0xe4,0x64,0x9b,0x93,0x4c,
        0xa4,0x95,0x99,0x1b,0x78,0x52,0xb8,0x55
    };
    assert(memcmp(out, expected, 32) == 0);
    std::cout << "PASS: test_sha256_basic\n";
}

static void test_ed25519_sign_verify() {
    uint8_t pk[32], sk[64];
    crypto_sign_keypair(pk, sk);
    uint8_t msg[32] = {1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,
                       17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32};
    uint8_t sm[64 + 32];
    unsigned long long smlen = 0;
    crypto_sign(sm, &smlen, msg, 32, sk);
    assert(smlen == 96);
    bool ok = itachi::ed25519Verify(msg, 32, sm, pk);
    assert(ok);
    std::cout << "PASS: test_ed25519_sign_verify\n";
}

static void test_ed25519_bad_sig() {
    uint8_t pk[32], sk[64];
    crypto_sign_keypair(pk, sk);
    uint8_t msg[32] = {};
    uint8_t sm[96];
    unsigned long long smlen = 0;
    crypto_sign(sm, &smlen, msg, 32, sk);
    sm[0] ^= 0xff;
    bool ok = itachi::ed25519Verify(msg, 32, sm, pk);
    assert(!ok);
    std::cout << "PASS: test_ed25519_bad_sig\n";
}

static void test_author_wrong_prop() {
    // With -DITACHI_DEV, compile-time bypass is active before prop check.
    gAuthorProp = "@wrong_author";
    bool ok = itachi::checkAuthorGate();
    assert(ok);
    std::cout << "PASS: test_author_wrong_prop (ITACHI_DEV compile-time bypass)\n";
}

static void test_dev_mode_bypass() {
    // A6-FIX: bypass is compile-time #ifdef ITACHI_DEV only.
    gAuthorProp = "@yooitachiijod";
    bool ok = itachi::checkAuthorGate();
    assert(ok);
    std::cout << "PASS: test_dev_mode_bypass (ITACHI_DEV compile flag active)\n";
}

static void test_license_manifest_v2_sign_verify() {
    uint8_t pk[32], sk[64];
    crypto_sign_keypair(pk, sk);
    itachi::LicenseManifestV2 lic{};
    memcpy(lic.magic, "ITL2", 4);
    lic.version = 2;
    strncpy(lic.author, itachi::kAuthorTag, sizeof(lic.author) - 1);
    memset(lic.hashes, 0x42, sizeof(lic.hashes));

    uint8_t sm[itachi::kLicPayloadSize + 64];
    unsigned long long smlen = 0;
    crypto_sign(sm, &smlen, reinterpret_cast<const uint8_t*>(&lic),
                itachi::kLicPayloadSize, sk);
    assert(smlen == sizeof(lic));
    memcpy(lic.sig, sm, 64);

    assert(itachi::ed25519Verify(reinterpret_cast<const uint8_t*>(&lic),
                                 itachi::kLicPayloadSize, lic.sig, pk));
    lic.hashes[0][0] ^= 0x01;
    assert(!itachi::ed25519Verify(reinterpret_cast<const uint8_t*>(&lic),
                                  itachi::kLicPayloadSize, lic.sig, pk));
    std::cout << "PASS: test_license_manifest_v2_sign_verify\n";
}

int main() {
    std::cout << "=== itachi-hal AuthorGate unit tests ===\n";
    test_sha256_basic();
    test_ed25519_sign_verify();
    test_ed25519_bad_sig();
    test_author_wrong_prop();
    test_dev_mode_bypass();
    test_license_manifest_v2_sign_verify();
    std::cout << "=== ALL TESTS PASSED ===\n";
    return 0;
}
