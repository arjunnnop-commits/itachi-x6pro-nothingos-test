// test_author_gate.cpp — Attribution property gate unit tests (PC build, no Android headers)
#include <cassert>
#include <cstring>
#include <iostream>
#include <sys/system_properties.h>

static const char* gAuthorProp = nullptr;
static const char* gProjectProp = nullptr;

extern "C" {
    int __android_log_print(int /*prio*/, const char* /*tag*/, const char* /*fmt*/, ...) {
        return 0;
    }
    int __system_property_get(const char* key, char* buf) {
        const char* val = nullptr;
        if (std::strcmp(key, "ro.itachi.author") == 0) {
            val = gAuthorProp;
        } else if (std::strcmp(key, "ro.itachi.project") == 0) {
            val = gProjectProp;
        }
        if (!val) {
            buf[0] = '\0';
            return 0;
        }
        std::strncpy(buf, val, PROP_VALUE_MAX - 1);
        buf[PROP_VALUE_MAX - 1] = '\0';
        return static_cast<int>(std::strlen(buf));
    }
}

#include "../src/AuthorGate.cpp"

static void test_valid_props() {
    gAuthorProp = itachi::kAuthorTag;
    gProjectProp = itachi::kProjectTag;
    assert(itachi::checkAuthorGate(itachi::LicenseSlot::FOD));
    assert(itachi::checkAuthorGate(itachi::LicenseSlot::SENSORS));
    std::cout << "PASS: test_valid_props\n";
}

static void test_missing_or_wrong_author() {
    gAuthorProp = nullptr;
    gProjectProp = itachi::kProjectTag;
    assert(!itachi::checkAuthorGate(itachi::LicenseSlot::FOD));

    gAuthorProp = "@wrong_author";
    assert(!itachi::checkAuthorGate(itachi::LicenseSlot::AOD));
    std::cout << "PASS: test_missing_or_wrong_author\n";
}

static void test_missing_or_wrong_project() {
    gAuthorProp = itachi::kAuthorTag;
    gProjectProp = nullptr;
    assert(!itachi::checkAuthorGate(itachi::LicenseSlot::VIBRATOR));

    gProjectProp = "wrong-project";
    assert(!itachi::checkAuthorGate(itachi::LicenseSlot::SENSORS));
    std::cout << "PASS: test_missing_or_wrong_project\n";
}

int main() {
    std::cout << "=== itachi-hal AuthorGate unit tests ===\n";
    test_valid_props();
    test_missing_or_wrong_author();
    test_missing_or_wrong_project();
    std::cout << "=== ALL TESTS PASSED ===\n";
    return 0;
}
