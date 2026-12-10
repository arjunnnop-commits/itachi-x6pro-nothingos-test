#pragma once
// AuthorGate.h — Ed25519 v2 multi-target author gate for itachi-x6pro-nothingos
// Uses public-domain TweetNaCl for Ed25519 sign/verify
// Author tag: ro.itachi.author=@yooitachiijod, ro.itachi.project=itachi-x6pro-nothingos

#include <cstddef>
#include <cstdint>

namespace itachi {

static constexpr const char* kAuthorTag = "@yooitachiijod";
static constexpr const char* kAuthorProp = "ro.itachi.author";
static constexpr const char* kProjectTag = "itachi-x6pro-nothingos";
static constexpr const char* kProjectProp = "ro.itachi.project";
static constexpr const char* kLicPath = "/vendor/etc/itachi.lic";
static constexpr const char* kSelfExe = "/proc/self/exe";

enum class LicenseSlot : uint32_t {
    RESERVED_0 = 0,  // optional/unused (all-zero)
    FOD = 1,         // /vendor/bin/hw/itachi-fod
    AOD = 2,         // /vendor/bin/hw/itachi-aod
    VIBRATOR = 3,    // /vendor/bin/hw/itachi-vibrator
    SENSORS = 4,     // /system_ext/bin/itachi-sensors
    RESERVED_5 = 5,  // optional/unused (all-zero)
    RESERVED_6 = 6,  // optional/unused (all-zero)
    RESERVED_7 = 7,  // optional/unused (all-zero)
    COUNT = 8,
};

struct __attribute__((packed)) LicenseManifestV2 {
    char magic[4];                                          // "ITL2"
    uint32_t version;                                       // 2
    char author[32];                                        // "@yooitachiijod\0..."
    uint8_t hashes[static_cast<size_t>(LicenseSlot::COUNT)][32];
    uint8_t sig[64];
};
static_assert(sizeof(LicenseManifestV2) == 360, "LicenseManifestV2 must be 360 bytes");
static constexpr size_t kLicPayloadSize = sizeof(LicenseManifestV2) - 64; // 296 bytes

// 32-byte Ed25519 public key matching itachi_signing_key.bin
static constexpr uint8_t kPublicKey[32] = {
    0xb3,0xd2,0x2b,0x81,0x13,0x82,0x75,0x46,
    0xad,0xa0,0xab,0x1f,0x0a,0x17,0x85,0x9d,
    0x74,0xe0,0xc4,0xb9,0xa5,0xde,0x40,0x5e,
    0x65,0xe4,0x64,0x04,0xcc,0x96,0xac,0x3a,
};

bool checkAuthorGate(LicenseSlot slot = LicenseSlot::FOD,
                     const char* licPath = kLicPath);

bool sha256File(const char* path, uint8_t out[32]);
bool sha256ZipCentralDir(const char* zipPath, uint8_t out[32]);

bool ed25519Verify(const uint8_t* msg, size_t mlen,
                   const uint8_t sig[64], const uint8_t pk[32]);

} // namespace itachi
