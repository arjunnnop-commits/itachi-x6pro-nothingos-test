#pragma once
// AuthorGate.h — Honest property-based build attribution check for itachi-x6pro-nothingos
// Checks ro.itachi.author=@yooitachiijod and ro.itachi.project=itachi-x6pro-nothingos.

#include <cstdint>

namespace itachi {

static constexpr const char* kAuthorTag = "@yooitachiijod";
static constexpr const char* kAuthorProp = "ro.itachi.author";
static constexpr const char* kProjectTag = "itachi-x6pro-nothingos";
static constexpr const char* kProjectProp = "ro.itachi.project";

enum class LicenseSlot : uint32_t {
    RESERVED_0 = 0,
    FOD = 1,
    AOD = 2,
    VIBRATOR = 3,
    SENSORS = 4,
    RESERVED_5 = 5,
    RESERVED_6 = 6,
    RESERVED_7 = 7,
    COUNT = 8,
};

bool checkAuthorGate(LicenseSlot slot = LicenseSlot::FOD,
                     const char* licPath = nullptr);

} // namespace itachi
