// sign_license.cpp — Host signer for itachi.lic v2 multi-target Ed25519 manifest
// Built in build.sh -> build/itachi-sign
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <sys/system_properties.h>

extern "C" {
    int __android_log_print(int, const char*, const char*, ...) { return 0; }
    int __system_property_get(const char*, char* buf) { buf[0] = '\0'; return 0; }
}

#include "../src/itachi-hal/src/AuthorGate.cpp"
extern "C" {
#include "../src/itachi-hal/tweetnacl/tweetnacl.h"
}

int main(int argc, char** argv) {
    if (argc < 10) {
        std::fprintf(stderr,
            "Usage: %s <signing_key.bin> <out_itachi.lic> "
            "<slot0|NONE> <fod> <aod> <vibrator> <sensors> <slot5|NONE> <slot6|NONE> [slot7|NONE]\n",
            argv[0]);
        return 1;
    }
    const char* keyPath = argv[1];
    const char* outPath = argv[2];

    uint8_t sk[64];
    FILE* kf = std::fopen(keyPath, "rb");
    if (!kf || std::fread(sk, 1, 64, kf) != 64) {
        std::fprintf(stderr, "Failed to read 64-byte signing key: %s\n", keyPath);
        if (kf) std::fclose(kf);
        return 2;
    }
    std::fclose(kf);

    if (std::memcmp(sk + 32, itachi::kPublicKey, 32) != 0) {
        std::fprintf(stderr, "Signing key public bytes do not match AuthorGate.h kPublicKey!\n");
        return 3;
    }

    itachi::LicenseManifestV2 lic{};
    std::memcpy(lic.magic, "ITL2", 4);
    lic.version = 2;
    std::strncpy(lic.author, itachi::kAuthorTag, sizeof(lic.author) - 1);

    for (int i = 0; i < 7; ++i) {
        const char* p = argv[3 + i];
        if (!p || p[0] == '\0' || std::strcmp(p, "NONE") == 0) continue;
        if (!itachi::sha256File(p, lic.hashes[i])) {
            std::fprintf(stderr, "Failed to SHA-256 slot %d: %s\n", i, p);
            return 4;
        }
    }
    if (argc >= 11 && argv[10][0] != '\0' && std::strcmp(argv[10], "NONE") != 0) {
        if (!itachi::sha256ZipCentralDir(argv[10], lic.hashes[static_cast<int>(itachi::LicenseSlot::RESERVED_7)])) {
            std::fprintf(stderr, "Failed to SHA-256 slot 7: %s\n", argv[10]);
            return 5;
        }
    }

    uint8_t sm[itachi::kLicPayloadSize + 64];
    unsigned long long smlen = 0;
    crypto_sign(sm, &smlen, reinterpret_cast<const uint8_t*>(&lic), itachi::kLicPayloadSize, sk);
    if (smlen != sizeof(lic)) {
        std::fprintf(stderr, "Unexpected signed size: %llu\n", smlen);
        return 6;
    }
    std::memcpy(lic.sig, sm, 64);

    if (!itachi::ed25519Verify(reinterpret_cast<const uint8_t*>(&lic),
                               itachi::kLicPayloadSize, lic.sig, itachi::kPublicKey)) {
        std::fprintf(stderr, "Self-verify failed!\n");
        return 7;
    }

    FILE* of = std::fopen(outPath, "wb");
    if (!of || std::fwrite(&lic, 1, sizeof(lic), of) != sizeof(lic)) {
        std::fprintf(stderr, "Failed to write %s\n", outPath);
        if (of) std::fclose(of);
        return 8;
    }
    std::fclose(of);
    std::printf("Signed %s (%zu bytes)\n", outPath, sizeof(lic));
    return 0;
}
